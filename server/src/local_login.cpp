// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-008 (#585): the local-login owner (local_login.hpp). Every owner member and every stage
// completion runs on the Qt owner; stage bodies run where the host runs them and touch the
// registry only under its lock. The private worker thread runs verify_password and
// propose_password_upgrade; its PasswordLoginSource asks the owner for one stage at a time
// through a bridge cell and waits with a bounded wake (LA §3, §6; Q5).
#include "local_login.hpp"

#include <QMetaObject>
#include <QObject>
#include <QTimer>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace subathon::server::local_login {
namespace {
using auth::StageKind;
using Lock = std::lock_guard<std::recursive_mutex>;
using Elapsed = auth::AuthResult<std::uint64_t>;
constexpr std::uint64_t ns_per_ms = 1000000;
// What a stage does; the refusal stage is posted with kind accept_verified (Q1).
enum class Tag : std::uint8_t { initial = 1, accept, refusal, read, check, save };
constexpr std::array<StageKind, 6> kinds{
    StageKind::initial_read,         StageKind::accept_verified,     StageKind::upgrade_read,
    StageKind::upgrade_check_before, StageKind::upgrade_check_after, StageKind::save_upgrade};

// Payload: tag, slot and generation; it names a registry entry, never authority.
std::vector<std::byte> encode(Tag t, std::size_t slot, std::uint64_t generation) {
    std::vector<std::byte> b(17);
    b[0] = std::byte(t);
    for (int i = 0; i < 8; ++i) {
        b[1 + i] = std::byte((std::uint64_t(slot) >> (8 * i)) & 0xff);
        b[9 + i] = std::byte((generation >> (8 * i)) & 0xff);
    }
    return b;
}
struct Decoded {
    Tag tag;
    std::size_t slot;
    std::uint64_t generation;
};
std::optional<Decoded> decode(std::span<const std::byte> b) {
    if (b.size() != 17)
        return std::nullopt;
    std::uint64_t slot = 0, generation = 0;
    for (int i = 0; i < 8; ++i) {
        slot |= std::uint64_t(b[1 + i]) << (8 * i);
        generation |= std::uint64_t(b[9 + i]) << (8 * i);
    }
    return Decoded{Tag(b[0]), std::size_t(slot), generation};
}
// Full-source equality of two complete reads: credential, account and installation facts with
// their revisions. The snapshot reference is per read and is not a fact.
bool same(const CompleteLocalCredentialFacts &a, const CompleteLocalCredentialFacts &b) {
    const auto &x = a.local.credential, &y = b.local.credential;
    const auto &p = a.account.current, &q = b.account.current;
    return a.local.installation_ref == b.local.installation_ref && x.account_ref == y.account_ref &&
           x.revision_ref == y.revision_ref && x.encoded_verifier == y.encoded_verifier &&
           p.installation_ref == q.installation_ref && p.account_ref == q.account_ref &&
           p.session_epoch_ref == q.session_epoch_ref &&
           p.application_access_enabled == q.application_access_enabled &&
           a.account.revision_ref == b.account.revision_ref &&
           a.installation.current.installation_ref == b.installation.current.installation_ref &&
           a.installation.current.session_epoch_ref == b.installation.current.session_epoch_ref &&
           a.installation.revision_ref == b.installation.revision_ref;
}
// LA l.417-423, LC l.351-355: with now >= accepted already checked, the exact ordered full-domain
// UTC age (INT64_MIN through INT64_MAX fits U64). Over the inclusive limit is stale.
bool too_old(std::int64_t now, std::int64_t accepted, std::int64_t limit) {
    return limit < 0 || static_cast<std::uint64_t>(now) - static_cast<std::uint64_t>(accepted) >
                            static_cast<std::uint64_t>(limit);
}
// A fresh nonsecret reference: 32 random bytes as lowercase hex.
std::optional<std::string> fresh_ref() {
    if (sodium_init() < 0)
        return std::nullopt;
    std::array<unsigned char, 32> b{};
    randombytes_buf(b.data(), b.size());
    static constexpr char hex[] = "0123456789abcdef";
    std::string s(64, '0');
    for (std::size_t i = 0; i < b.size(); ++i) {
        s[2 * i] = hex[b[i] >> 4];
        s[2 * i + 1] = hex[b[i] & 15];
    }
    return s;
}
Category category_of(PasswordHashingError e) {
    if (e == PasswordHashingError::invalid_record || e == PasswordHashingError::unsupported_record)
        return Category::invalid_source;
    if (e == PasswordHashingError::resource_limit)
        return Category::resource_refusal;
    return Category::unavailable;
}
// An ended Q by its cause: a cancel (no cause), disconnect or host stop is cancelled; any
// other cause (a failed comparison, a gate) is unavailable.
Category ended_as(const std::optional<auth::AuthFailure> &cause) {
    return !cause || *cause == auth::AuthFailure::disconnected ||
                   *cause == auth::AuthFailure::stopping
               ? Category::cancelled
               : Category::unavailable;
}
std::optional<std::int64_t> utc_now(auth::AuthExecution &e) {
    const auto clock = e.clock();
    if (!clock)
        return std::nullopt;
    const auto s = clock->sample_current();
    const auto *v = std::get_if<SessionClockSample>(&s);
    return v ? std::optional(v->now_utc_ms) : std::nullopt;
}
std::optional<std::uint64_t> sample(const std::optional<auth::AuthElapsed> &e) {
    if (!e)
        return std::nullopt;
    const Elapsed r = e->read();
    const auto *v = std::get_if<std::uint64_t>(&r);
    return v ? std::optional(*v) : std::nullopt;
}

// The bridge cell between the worker and the owner: one question at a time (LA §3).
struct Bridge {
    std::mutex mutex;
    std::condition_variable cv;
    bool answered = false, abandoned = false, native_hold = false;
    std::atomic<bool> native_held{false};
    PasswordCredentialRead read;
    PasswordLoginCheck check = PasswordLoginCheck::unavailable;
    PasswordCredential proof; // owned copies of the verified proof (LA l.485-488)
    std::string proof_attempt;
    template <class F> void answer(F f) {
        {
            std::lock_guard lock(mutex);
            if (abandoned)
                return;
            f(*this);
            answered = true;
        }
        cv.notify_all();
    }
    void abandon() {
        {
            std::lock_guard lock(mutex);
            abandoned = true;
        }
        cv.notify_all();
    }
    void release_native() {
        {
            std::lock_guard lock(mutex);
            native_hold = false;
        }
        cv.notify_all();
    }
    // Worker: waits for the answer, waking every `wake`; false when the cell was abandoned.
    bool wait(std::chrono::milliseconds wake) {
        std::unique_lock lock(mutex);
        while (!answered && !abandoned)
            cv.wait_for(lock, wake);
        const bool ok = answered && !abandoned;
        answered = false;
        return ok;
    }
    // Worker: the test-only pause before the first native call. Only release() or shutdown()
    // ends it: a cancelled request does not end a native call early (LA26).
    void native_point(std::chrono::milliseconds wake) {
        std::unique_lock lock(mutex);
        while (native_hold) {
            native_held = true;
            cv.wait_for(lock, wake);
        }
        native_held = false;
    }
};
struct JobBox {
    auth::AuthJob job;
};
// One worker thread; tasks run in order.
class Worker {
  public:
    Worker() : thread_([this] { run(); }) {}
    ~Worker() {
        {
            std::lock_guard lock(mutex_);
            quit_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }
    void post(std::function<void()> f) {
        {
            std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(f));
        }
        cv_.notify_all();
    }

  private:
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock, [&] { return quit_ || !tasks_.empty(); });
                if (tasks_.empty())
                    return;
                f = std::move(tasks_.front());
                tasks_.pop_front();
            }
            f();
        }
    }
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    bool quit_ = false;
    std::thread thread_;
};
// LA §6: the job's source. Each read or check is one fresh stage on the owner's queue.
class Source final : public PasswordLoginSource {
  public:
    using Ask = std::function<void(Tag, StageKind)>;
    Source(std::shared_ptr<Bridge> b, Ask ask, std::string account, std::chrono::milliseconds wake)
        : bridge_(std::move(b)), ask_(std::move(ask)), account_(std::move(account)), wake_(wake) {}
    PasswordCredentialRead read_current(std::string_view account) override {
        if (account != account_) // never a substituted account (LA l.470-473)
            return {};
        ask_(Tag::read, StageKind::upgrade_read);
        if (!bridge_->wait(wake_))
            return {};
        std::lock_guard lock(bridge_->mutex);
        return bridge_->read;
    }
    PasswordLoginCheck check_current_successful_login(const PasswordVerifiedSource &v) override {
        if (!v.belongs_to(*this))
            return PasswordLoginCheck::denied;
        {
            std::lock_guard lock(bridge_->mutex);
            bridge_->proof = v.credential();
            bridge_->proof_attempt = std::string(v.login_attempt_ref());
        }
        ask_(Tag::check,
             checks_++ == 0 ? StageKind::upgrade_check_before : StageKind::upgrade_check_after);
        if (!bridge_->wait(wake_))
            return PasswordLoginCheck::unavailable;
        std::lock_guard lock(bridge_->mutex);
        return bridge_->check;
    }

  private:
    std::shared_ptr<Bridge> bridge_;
    Ask ask_;
    std::string account_;
    std::chrono::milliseconds wake_;
    unsigned checks_ = 0;
};
} // namespace

struct AcceptedLogin::Binding {
    std::weak_ptr<void> owner;
    std::size_t slot = 0;
    std::uint64_t generation = 0;
    // SESSION-002: the AcceptedLogin object that holds Q now (it moves; null once dropped), so
    // the owner can see Q's termination after the handoff (LA l.427-428). Qt owner only.
    mutable AcceptedLogin *login = nullptr;
};

struct LocalLoginOwner::Impl : std::enable_shared_from_this<Impl> {
    struct Frame {
        std::size_t slot = 0;
        std::uint64_t generation = 0;
        std::optional<auth::AuthRequestHandle> q;
        std::shared_ptr<JobBox> job;
        std::optional<auth::AuthElapsed> elapsed; // the Qt reader's facade
        std::uint64_t admitted_ns = 0, accepted_ns = 0;
        std::shared_ptr<Bridge> bridge = std::make_shared<Bridge>();
        AttemptView view;
        std::optional<CompleteLocalCredentialFacts> original, lineage, candidate;
        std::optional<std::uint64_t> work; // the reserved mint's work identity
        // SESSION-002: the handed-off login's binding; Q's termination invalidates the entry.
        std::weak_ptr<const AcceptedLogin::Binding> handed;
        bool handed_off = false;
        std::optional<PasswordReplacement> proposal;
        std::optional<std::uint64_t> stage;
        Tag tag{};
        bool completed = false, over = false, busy = false;
        // the current stage body's outputs
        std::optional<Category> decision;
        std::optional<std::int64_t> utc;
        PasswordCredentialRead read;
    };
    struct Out {
        std::optional<std::int64_t> utc;
        PasswordCredentialRead read;
        std::optional<CompleteLocalCredentialFacts> facts;
    };
    struct Held {
        std::size_t slot;
        std::uint64_t generation;
        Tag tag;
        StageKind kind;
    };
    explicit Impl(LoginOptions o) : options(std::move(o)), frames(options.slot_count) {
        timer.setInterval(options.wake);
        QObject::connect(&timer, &QTimer::timeout, &context, [this] { tick(); });
    }
    LoginOptions options;
    mutable std::recursive_mutex mutex;
    std::vector<std::shared_ptr<Frame>> frames;
    std::uint64_t generations = 0;
    std::shared_ptr<AcceptedHandoff> handoff;
    Pause pause;
    std::vector<Held> held;
    bool stopped = false;
    QObject context;
    QTimer timer;
    Worker worker; // declared last: joined first, while the context still exists

    std::shared_ptr<Frame> find(std::size_t slot, std::uint64_t generation) const {
        if (slot >= frames.size() || !frames[slot] || frames[slot]->generation != generation)
            return nullptr;
        return frames[slot];
    }
    std::shared_ptr<Frame> by_stage(std::uint64_t stage) const {
        for (const auto &f : frames)
            if (f && f->stage == stage)
                return f;
        return nullptr;
    }
    // Runs `f` on the Qt owner for frame (slot, generation) if it still exists.
    void later(std::size_t slot, std::uint64_t generation, std::function<void(Frame &)> f) {
        QMetaObject::invokeMethod(
            &context,
            [weak = weak_from_this(), slot, generation, f = std::move(f)] {
                const auto self = weak.lock();
                if (!self)
                    return;
                Lock lock(self->mutex);
                if (const auto frame = self->find(slot, generation))
                    f(*frame);
            },
            Qt::QueuedConnection);
    }
    static bool live(const Frame &f) {
        return f.q && f.q->status().state == auth::RequestState::live;
    }
    static bool accepted_live(const Frame &f) {
        return f.view.accepted && f.view.accepted->validity == Validity::live;
    }
    // LA l.201-203, l.417, l.423 (R585-1): a done, accepted entry with no mint reserved and no
    // work is expired once its host-elapsed age from acceptance at `now` reaches retention
    // (equality expires). A time before acceptance expires nothing.
    bool expired(const Frame &f, std::optional<std::uint64_t> now) const {
        return now && f.view.done && f.view.accepted && f.view.accepted->mint != Mint::reserved &&
               !f.work && *now >= f.accepted_ns &&
               *now - f.accepted_ns >= options.retention_ms * ns_per_ms;
    }
    static void invalidate(Frame &f) {
        if (accepted_live(f))
            f.view.accepted->validity = Validity::invalidated;
    }
    // LA l.427-428: Q of a handed-off login is still live (its login object holds a live Q).
    static bool handed_live(const Frame &f) {
        const auto b = f.handed.lock();
        return b && b->login && b->login->request_ &&
               b->login->request_->status().state == auth::RequestState::live;
    }
    // Request termination invalidates a retained entry, also after the handoff.
    void refresh() {
        for (const auto &f : frames)
            if (f && f->handed_off && !handed_live(*f))
                invalidate(*f);
    }
    // The pipeline is done once it ended and the worker returned: the job is released here.
    static void maybe_done(Frame &f) {
        if (!f.over || f.busy)
            return;
        f.job.reset();
        f.elapsed.reset();
        f.view.done = true;
    }
    // Ends the pipeline. With `cancel`, Q ends with no reply (publicly `unavailable`); the
    // category stays internal (LA §8).
    void end(Frame &f, std::optional<Category> c, bool cancel = true) {
        if (f.over)
            return;
        if (c)
            f.view.categories.push_back(*c);
        f.over = true;
        f.bridge->abandon();
        std::erase_if(held, [&](const Held &h) { return h.slot == f.slot; });
        if (f.q) {
            f.q->end_password_work();
            if (cancel)
                f.q->cancel();
        }
        invalidate(f);
        maybe_done(f);
    }
    // RC13, Q2: the one refusal member, from the completion of a comparing stage. A refusal
    // the host does not accept ends Q with no reply.
    void refuse(auth::AuthCompletion &c, Frame &f, std::optional<Category> cat) {
        if (cat)
            f.view.categories.push_back(*cat);
        const auto *b = reinterpret_cast<const std::byte *>(refusal_bytes.data());
        const auto r = c.finish_auth(auth::ReplyKind::refusal,
                                     api_host::OwnedReply{{b, b + refusal_bytes.size()}});
        const bool finished = std::holds_alternative<api_host::Admitted>(r);
        if (finished)
            ++f.view.refusals;
        end(f, std::nullopt, !finished);
    }
    void post(Frame &f, Tag tag, StageKind kind, bool hold = true) {
        if (f.over || !f.q)
            return;
        if (hold && pause.hold_post && pause.hold_post(kind)) {
            held.push_back({f.slot, f.generation, tag, kind});
            return;
        }
        f.tag = tag;
        f.completed = false;
        f.decision.reset();
        const auto r = f.q->try_stage(kind, encode(tag, f.slot, f.generation));
        if (const auto *id = std::get_if<std::uint64_t>(&r)) {
            f.stage = *id;
            f.view.stages.push_back(kind);
            if (pause.posted)
                pause.posted(kind);
            return;
        }
        const auto *e = std::get_if<auth::AuthFailure>(&r);
        const bool gone =
            e && (*e == auth::AuthFailure::disconnected || *e == auth::AuthFailure::stopping);
        end(f, gone ? Category::cancelled : Category::unavailable);
    }
    std::optional<Category> start(auth::AuthRequestHandle q) {
        Lock lock(mutex);
        if (stopped) {
            q.cancel();
            return Category::unavailable;
        }
        auto job = q.job();
        auto *j = std::get_if<auth::AuthJob>(&job);
        std::optional<auth::AuthElapsed> elapsed;
        if (j) {
            auto e = j->elapsed();
            if (auto *x = std::get_if<auth::AuthElapsed>(&e))
                elapsed.emplace(*x);
        }
        const auto now = sample(elapsed);
        refresh(); // ended requests of handed-off logins free their entries first
        // Bounded slot inspection: a free slot, or one whose entry expired by this Q's elapsed
        // sample. A failed sample retires nothing.
        const auto free = std::find_if(frames.begin(), frames.end(), [&](const auto &f) {
            return !f || (f->view.done && !accepted_live(*f)) || expired(*f, now);
        });
        if (free == frames.end()) {
            q.cancel(); // LA24: no eviction; nothing was posted
            return Category::resource_refusal;
        }
        if (!j || !now) {
            q.cancel();
            return Category::unavailable;
        }
        if (*free)
            invalidate(**free); // retirement invalidates first; its handle fails find()
        auto f = std::make_shared<Frame>();
        f->slot = std::size_t(free - frames.begin());
        f->generation = ++generations;
        f->view.slot = f->slot;
        f->view.generation = f->generation;
        f->admitted_ns = *now;
        f->job = std::make_shared<JobBox>(JobBox{std::move(*j)});
        f->elapsed = std::move(elapsed);
        f->q.emplace(std::move(q));
        *free = f;
        if (!timer.isActive())
            timer.start();
        post(*f, Tag::initial, StageKind::initial_read);
        return std::nullopt;
    }
    // The owner's bounded status check (Q5): an ended Q or the own deadline ends the pipeline.
    void tick() {
        Lock lock(mutex);
        bool any = false;
        for (const auto &f : frames) {
            if (!f || f->over)
                continue;
            const auto now = sample(f->elapsed);
            if (!live(*f))
                end(*f, f->q ? ended_as(f->q->status().cause) : Category::cancelled);
            else if (!now || *now < f->admitted_ns ||
                     *now - f->admitted_ns >= options.deadline_ms * ns_per_ms)
                end(*f, Category::unavailable); // LA l.293, LA31
            any = any || !f->over;
        }
        if (!any)
            timer.stop();
    }
    void verify(Frame &f) {
        f.busy = true;
        f.bridge->native_hold = pause.hold_native;
        worker.post([this, b = f.bridge, job = f.job,
                     verifier = f.original->local.credential.encoded_verifier, slot = f.slot,
                     gen = f.generation]() mutable {
            b->native_point(options.wake);
            std::optional<PasswordVerification> v;
            std::optional<Category> c;
            try {
                v = verify_password(job->job.password(), verifier, options.hashing);
            } catch (const PasswordHashingFailure &e) {
                c = category_of(e.code());
            } catch (...) {
                c = Category::unavailable;
            }
            job.reset(); // the owner's reference is the last one
            later(slot, gen, [this, v, c](Frame &x) { verified(x, v, c); });
        });
    }
    void verified(Frame &f, std::optional<PasswordVerification> v, std::optional<Category> c) {
        f.busy = false;
        if (f.over)
            return maybe_done(f);
        if (c)
            return end(f, c);
        if (v == PasswordVerification::verified) {
            f.view.verified = true;
            return post(f, Tag::accept, StageKind::accept_verified);
        }
        f.view.categories.push_back(Category::denied); // LA03: the refusal stage (Q1)
        post(f, Tag::refusal, StageKind::accept_verified);
    }
    // LA §4 step 4: the acceptance entry, from the accept stage's normal completion; then the
    // upgrade runs on the worker while the job password is available (LA §7).
    void accept(Frame &f) {
        const auto attempt = fresh_ref(), revision = fresh_ref();
        const auto now = sample(f.elapsed);
        if (!attempt || !revision || !now || !f.utc || !f.candidate)
            return end(f, Category::unavailable);
        f.lineage = f.candidate;
        f.accepted_ns = *now;
        const auto &c = f.lineage->local.credential;
        f.view.accepted =
            AcceptanceView{*attempt, *revision,      c.revision_ref, c.encoded_verifier,
                           *f.utc,   Validity::live, Mint::available};
        f.busy = true;
        auto ask = [this, slot = f.slot, gen = f.generation](Tag t, StageKind k) {
            later(slot, gen, [this, t, k](Frame &x) { post(x, t, k); });
        };
        worker.post([this, b = f.bridge, job = f.job, account = c.account_ref, ask, slot = f.slot,
                     gen = f.generation]() mutable {
            std::optional<PasswordUpgradeData> d;
            {
                Source source(b, ask, account, options.wake);
                try {
                    d = propose_password_upgrade(job->job.password(), account, source,
                                                 options.hashing)
                            .data();
                } catch (...) { // no upgrade success; the acceptance stays eligible (LA21)
                }
            }
            job.reset();
            later(slot, gen, [this, d](Frame &x) { upgraded(x, d); });
        });
    }
    void upgraded(Frame &f, const std::optional<PasswordUpgradeData> &d) {
        f.busy = false;
        if (d)
            f.view.upgrade = d->outcome;
        if (f.over)
            return maybe_done(f);
        using O = PasswordUpgradeOutcome;
        if (d && d->outcome == O::replacement_ready && d->replacement && accepted_live(f)) {
            f.proposal = d->replacement;
            return post(f, Tag::save, StageKind::save_upgrade);
        }
        const bool loss =
            d &&
            (d->outcome == O::credential_missing || d->outcome == O::verification_not_successful ||
             d->outcome == O::login_not_accepted || d->outcome == O::stale_source);
        if (loss || !accepted_live(f)) {
            if (accepted_live(f))
                f.view.categories.push_back(Category::stale);
            invalidate(f); // LA §7: a lost source is stale, never a wrong password
            return post(f, Tag::refusal, StageKind::accept_verified);
        }
        handoff_now(f); // not needed, or no upgrade: the acceptance stays eligible (LA21)
    }
    // LA §7 last step, Q3: password work ends, then the private success handoff.
    void handoff_now(Frame &f) {
        if (!handoff || !accepted_live(f) || !live(f))
            return end(f, Category::unavailable);
        f.q->end_password_work();
        auto login = LocalLoginOwner::make_login(std::move(*f.q), weak_from_this(), f.slot,
                                                 f.generation, f.view.accepted->attempt_ref);
        f.q.reset();
        f.handed = login.binding_;
        f.handed_off = true;
        f.over = true;
        f.bridge->abandon();
        maybe_done(f);
        handoff->take(std::move(login));
    }

    // Stage bodies, where the host runs them. Every stage re-resolves the original selection
    // and reads the bound credential (LA §4, §6, §7).
    std::optional<api_host::OwnedReply> execute(auth::AuthExecution &e, auth::StageView v) {
        const auto d = decode(v.payload);
        if (!d)
            return std::nullopt;
        std::shared_ptr<Frame> f;
        std::optional<CompleteLocalCredentialFacts> original, lineage;
        std::optional<PasswordReplacement> proposal;
        std::string attempt;
        std::int64_t accepted_utc = 0;
        bool acceptance = false;
        {
            Lock lock(mutex);
            f = find(d->slot, d->generation);
            if (!f || f->over || f->tag != d->tag)
                return std::nullopt;
            f->stage = v.stage;
            original = f->original;
            lineage = f->lineage;
            proposal = f->proposal;
            acceptance = accepted_live(*f);
            if (f->view.accepted) {
                attempt = f->view.accepted->attempt_ref;
                accepted_utc = f->view.accepted->accepted_utc_ms;
            }
        }
        Out out;
        const auto finish = [&](std::optional<Category> c) {
            Lock lock(mutex);
            if (f->stage == v.stage) {
                f->decision = c;
                f->utc = out.utc;
                f->read = out.read;
                if (out.facts)
                    f->candidate = out.facts;
                if (d->tag == Tag::initial && !c)
                    f->original = out.facts;
            }
            return std::optional{api_host::OwnedReply{{std::byte{1}}}};
        };
        const auto r = e.directory().resolve_original_username();
        const auto *answer = std::get_if<auth::DirectoryAnswer>(&r);
        if (!answer)
            return finish(Category::unavailable); // the host's refusal or failed comparison
        if (const auto *miss = std::get_if<AccountSessionReadFailure>(answer))
            return finish(*miss == AccountSessionReadFailure::missing ? Category::denied
                                                                      : Category::unavailable);
        const auto b = e.credentials().read_bound_local_credential();
        const auto *bound = std::get_if<auth::BoundRead>(&b);
        if (!bound)
            return finish(Category::unavailable);
        const auto *facts = std::get_if<CompleteLocalCredentialFacts>(bound);
        if (!facts) {
            if (std::get<AccountSessionReadFailure>(*bound) != AccountSessionReadFailure::missing)
                return finish(Category::unavailable);
            if (d->tag == Tag::read) {
                out.read = {PasswordCredentialState::missing, std::nullopt, {}};
                return finish(std::nullopt);
            }
            return finish(d->tag == Tag::initial || d->tag == Tag::refusal ? Category::denied
                                                                           : Category::stale);
        }
        const auto fresh = [&]() -> std::optional<Category> { // LA27 inside the stage
            const auto now = utc_now(e);
            if (!now || *now < accepted_utc)
                return Category::unavailable;
            if (too_old(*now, accepted_utc, options.freshness_ms))
                return Category::stale;
            return std::nullopt;
        };
        switch (d->tag) {
        case Tag::initial: // LA02: the original facts; disabled access is denied
            out.facts = *facts;
            return finish(facts->account.current.application_access_enabled
                              ? std::nullopt
                              : std::optional(Category::denied));
        case Tag::refusal:
            return finish(std::nullopt);
        case Tag::accept: // LA05, LA06, LA08: the full source unchanged, access, real clock
            if (!original || !same(*original, *facts) ||
                !facts->account.current.application_access_enabled)
                return finish(Category::stale);
            out.utc = utc_now(e);
            if (!out.utc)
                return finish(Category::unavailable);
            out.facts = *facts;
            return finish(std::nullopt);
        case Tag::read: // LA §6 read_current: the exact current credential and this attempt
            if (!acceptance)
                return finish(Category::unavailable);
            out.read = {PasswordCredentialState::present, facts->local.credential, attempt};
            return finish(std::nullopt);
        case Tag::check: { // LA §6: proof == lineage == fresh stored bytes, fences, freshness
            if (!acceptance || !lineage)
                return finish(Category::stale);
            PasswordCredential proof;
            std::string proof_attempt;
            {
                std::lock_guard lock(f->bridge->mutex);
                proof = f->bridge->proof;
                proof_attempt = f->bridge->proof_attempt;
            }
            if (proof_attempt != attempt)
                return finish(Category::denied);
            const auto &l = lineage->local.credential;
            if (proof.account_ref != l.account_ref || proof.revision_ref != l.revision_ref ||
                proof.encoded_verifier != l.encoded_verifier || !same(*lineage, *facts))
                return finish(Category::stale);
            return finish(fresh());
        }
        case Tag::save: { // LA §7: this job's proposal against the retained lineage
            if (!acceptance || !lineage || !proposal)
                return finish(Category::unavailable);
            const auto &l = lineage->local.credential;
            if (proposal->account_ref != l.account_ref || proposal->login_attempt_ref != attempt ||
                proposal->expected_revision_ref != l.revision_ref ||
                proposal->expected_encoded_verifier != l.encoded_verifier)
                return finish(Category::unavailable);
            if (!same(*lineage, *facts))
                return finish(Category::stale);
            if (const auto c = fresh())
                return finish(c);
            const auto revision = fresh_ref();
            if (!revision)
                return finish(Category::unavailable);
            const auto w =
                e.credentials().replace_bound_password_upgrade(*proposal, *revision, *lineage);
            const auto *result = std::get_if<LifecycleWriteResult>(&w);
            if (result && *result == LifecycleWriteResult::stale)
                return finish(Category::stale);
            if (!result || *result != LifecycleWriteResult::staged)
                return finish(Category::unavailable);
            out.facts = *lineage;
            out.facts->local.credential.revision_ref = *revision;
            out.facts->local.credential.encoded_verifier = proposal->replacement_encoded_verifier;
            return finish(std::nullopt);
        }
        }
        return finish(Category::unavailable);
    }
    void settle(const auth::AuthSettlementView &v) {
        Lock lock(mutex);
        const auto f = by_stage(v.stage);
        if (!f)
            return;
        if (v.transaction == TransactionOutcome::outcome_unknown && f->view.accepted)
            f->view.accepted->validity = Validity::poisoned; // LA20: never retried
        const bool normal = v.transaction == TransactionOutcome::committed &&
                            v.error == WorkError::none && v.envelope == auth::Envelope::normal;
        if (!normal) // no completion follows; a rolled-back save keeps the old lineage (LA18)
            return end(*f, Category::unavailable);
        // The host may still refuse the completion (failed comparison, gates): then none runs.
        later(f->slot, f->generation, [this, stage = v.stage](Frame &x) {
            if (x.stage == stage && !x.completed)
                end(x, Category::unavailable);
        });
    }
    void complete(auth::AuthCompletion &c, const auth::StageResultView &v) {
        Lock lock(mutex);
        const auto f = by_stage(v.stage);
        if (!f || f->over)
            return;
        f->completed = true;
        auto d = v.stale ? std::optional(Category::stale) : f->decision;
        switch (f->tag) {
        case Tag::initial:
            if (!d)
                return verify(*f);
            break;
        case Tag::accept:
            if (!d)
                return accept(*f);
            break;
        case Tag::refusal:
            if (!d)
                return refuse(c, *f, std::nullopt);
            break;
        case Tag::read:
            f->bridge->answer([&](Bridge &b) { b.read = d ? PasswordCredentialRead{} : f->read; });
            return;
        case Tag::check:
            if (!d) { // the owner's elapsed checks: retention, then the own deadline
                const auto now = sample(f->elapsed);
                if (!now || *now < f->accepted_ns)
                    d = Category::unavailable;
                else if (*now - f->accepted_ns >= options.retention_ms * ns_per_ms)
                    d = Category::stale;
            }
            if (d)
                f->view.categories.push_back(*d);
            if (d == Category::stale)
                invalidate(*f);
            f->bridge->answer([d](Bridge &b) {
                b.check = !d                       ? PasswordLoginCheck::accepted
                          : *d == Category::stale  ? PasswordLoginCheck::stale
                          : *d == Category::denied ? PasswordLoginCheck::denied
                                                   : PasswordLoginCheck::unavailable;
            });
            return;
        case Tag::save:
            if (!d) { // LA19: only this acceptance's lineage advances
                f->lineage = f->candidate;
                f->view.accepted->credential_revision = f->lineage->local.credential.revision_ref;
                f->view.accepted->verifier = f->lineage->local.credential.encoded_verifier;
                return handoff_now(*f);
            }
            break;
        }
        if (*d == Category::denied || *d == Category::stale) {
            invalidate(*f);
            return refuse(c, *f, *d); // the host decides whether this stage may finish
        }
        end(*f, *d);
    }
    void shutdown() {
        Lock lock(mutex);
        stopped = true;
        held.clear();
        for (const auto &f : frames) {
            if (!f)
                continue;
            f->bridge->release_native();
            invalidate(*f);
            end(*f, Category::cancelled);
            if (handed_live(*f)) // #1877: its session work, waiting or queued, then runs nothing
                f->handed.lock()->login->request_->cancel();
        }
        timer.stop();
    }
    void release() {
        Lock lock(mutex);
        pause = {};
        for (const auto &f : frames)
            if (f)
                f->bridge->release_native();
        const auto pending = std::exchange(held, {});
        for (const auto &h : pending)
            if (const auto f = find(h.slot, h.generation))
                post(*f, h.tag, h.kind, false);
    }
};

// The binding names the object that holds Q now, through moves, until it is dropped.
AcceptedLogin::AcceptedLogin(auth::AuthRequestHandle q, std::shared_ptr<const Binding> b,
                             std::string attempt)
    : request_(std::move(q)), binding_(std::move(b)), attempt_(std::move(attempt)) {
    if (binding_)
        binding_->login = this;
}
AcceptedLogin::AcceptedLogin(AcceptedLogin &&o) noexcept
    : request_(std::move(o.request_)), binding_(std::move(o.binding_)),
      attempt_(std::move(o.attempt_)) {
    if (binding_)
        binding_->login = this;
}
AcceptedLogin &AcceptedLogin::operator=(AcceptedLogin &&o) noexcept {
    if (this == &o)
        return *this;
    if (binding_ && binding_->login == this)
        binding_->login = nullptr;
    request_ = std::move(o.request_);
    binding_ = std::move(o.binding_);
    attempt_ = std::move(o.attempt_);
    if (binding_)
        binding_->login = this;
    return *this;
}
AcceptedLogin::~AcceptedLogin() {
    if (binding_ && binding_->login == this)
        binding_->login = nullptr;
}
auth::AuthRequestHandle &AcceptedLogin::request() noexcept { return *request_; }
std::string_view AcceptedLogin::attempt_ref() const noexcept { return attempt_; }

LocalLoginOwner::LocalLoginOwner(LoginOptions o) : impl_(std::make_shared<Impl>(std::move(o))) {}
LocalLoginOwner::~LocalLoginOwner() { impl_->shutdown(); }
AcceptedLogin LocalLoginOwner::make_login(auth::AuthRequestHandle q, std::weak_ptr<void> owner,
                                          std::size_t slot, std::uint64_t generation,
                                          std::string attempt) {
    auto b = std::make_shared<AcceptedLogin::Binding>();
    b->owner = std::move(owner);
    b->slot = slot;
    b->generation = generation;
    return AcceptedLogin(std::move(q), std::move(b), std::move(attempt));
}
std::optional<Category> LocalLoginOwner::start(auth::AuthRequestHandle q) {
    return impl_->start(std::move(q));
}
void LocalLoginOwner::set_handoff(std::shared_ptr<AcceptedHandoff> h) {
    Lock lock(impl_->mutex);
    impl_->handoff = std::move(h);
}
void LocalLoginOwner::shutdown() { impl_->shutdown(); }

std::variant<MintReservation, Category>
LocalLoginOwner::with_accepted(AcceptedLogin &login, std::uint64_t work, std::string_view attempt,
                               const CompleteLocalCredentialFacts &current,
                               std::optional<std::int64_t> utc_ms,
                               std::optional<std::uint64_t> elapsed_ns) {
    auto &i = *impl_;
    Lock lock(i.mutex);
    const auto *b = login.binding_.get();
    const auto f =
        b && b->owner.lock().get() == impl_.get() ? i.find(b->slot, b->generation) : nullptr;
    if (!f || !f->view.accepted || !f->lineage || !login.request_)
        return Category::unavailable; // LA14: no member
    auto &a = *f->view.accepted;
    if (login.request_->status().state != auth::RequestState::live) {
        Impl::invalidate(*f); // request termination invalidates the entry
        return Category::unavailable;
    }
    if (a.validity != Validity::live)
        return a.validity == Validity::poisoned ? Category::unavailable : Category::stale;
    if (attempt != a.attempt_ref || login.attempt_ref() != a.attempt_ref)
        return Category::denied;
    if (a.mint != Mint::available)
        return Category::unavailable; // at most one work per available attempt (LA10)
    if (!same(*f->lineage, current) || !current.account.current.application_access_enabled)
        return Category::stale;
    if (!utc_ms || *utc_ms < a.accepted_utc_ms)
        return Category::unavailable; // LA27: now before the accepted time
    if (too_old(*utc_ms, a.accepted_utc_ms, i.options.freshness_ms))
        return Category::stale;
    if (!elapsed_ns || *elapsed_ns < f->accepted_ns)
        return Category::unavailable;
    if (*elapsed_ns - f->accepted_ns >= i.options.retention_ms * ns_per_ms)
        return Category::stale; // retention expiry includes equality
    a.mint = Mint::reserved;
    f->work = work;
    return MintReservation{f->slot, f->generation, work};
}
void LocalLoginOwner::settle_mint(const MintReservation &r, const SqliteWorkResult &w) {
    auto &i = *impl_;
    Lock lock(i.mutex);
    const auto f = i.find(r.slot, r.generation);
    if (!f || !f->view.accepted || f->view.accepted->mint != Mint::reserved || f->work != r.work)
        return; // a stale or foreign reservation settles nothing
    auto &a = *f->view.accepted;
    f->work.reset();
    if (w.transaction == TransactionOutcome::committed) {
        a.mint = Mint::consumed; // never another mint; the login itself stays valid
        if (w.error != WorkError::none || !w.value)
            Impl::invalidate(*f);
    } else if (w.transaction == TransactionOutcome::outcome_unknown) {
        a.validity = Validity::poisoned;
    } else {
        // LA l.453-455: known noncommit releases only while the entry stays live and, for a
        // handed-off login, its original Q is still live; otherwise it is invalidated. The
        // next reservation re-proves freshness with its own sample (no automatic retry).
        a.mint = Mint::available;
        if (a.validity != Validity::live || (f->handed_off && !Impl::handed_live(*f)))
            Impl::invalidate(*f);
    }
}
std::optional<api_host::OwnedReply> LocalLoginOwner::execute(auth::AuthExecution &e,
                                                             auth::StageView v) {
    return impl_->execute(e, v);
}
void LocalLoginOwner::settle(const auth::AuthSettlementView &v) noexcept {
    try {
        impl_->settle(v);
    } catch (...) { // must not throw (H:169); the pipeline then ends at the status check
    }
}
void LocalLoginOwner::complete(auth::AuthCompletion &c, const auth::StageResultView &v) {
    impl_->complete(c, v);
}
std::span<const auth::StageKind> LocalLoginOwner::stage_kinds() const noexcept { return kinds; }
std::vector<AttemptView> LocalLoginOwner::observe() const {
    Lock lock(impl_->mutex);
    impl_->refresh(); // a handed-off entry whose Q ended is invalid (LA l.427-428)
    std::vector<AttemptView> out;
    for (const auto &f : impl_->frames)
        if (f) {
            out.push_back(f->view);
            out.back().native_held = f->bridge->native_held.load();
        }
    return out;
}
void LocalLoginOwner::pause(Pause p) {
    Lock lock(impl_->mutex);
    impl_->pause = std::move(p);
}
void LocalLoginOwner::release() { impl_->release(); }

// SESSION-002 (#262): the lifecycle mint of one handed-off acceptance (LA l.405-463, Q1).
namespace {
// Project the reservation within both owners' limits (LA l.413-415, LC §3 source budget).
bool fits(const CurrentAcceptanceFacts &f, const SessionLifecycleLimits &l) {
    const auto &a = f.accepted;
    const std::array<std::string_view, 17> refs{a.installation_ref,
                                                a.account_ref,
                                                a.attempt_ref,
                                                a.installation_epoch_ref,
                                                a.account_epoch_ref,
                                                a.account_revision_ref,
                                                a.authenticator_revision_ref,
                                                a.acceptance_revision_ref,
                                                f.account.installation_ref,
                                                f.account.account_ref,
                                                f.account.session_epoch_ref,
                                                f.installation.installation_ref,
                                                f.installation.session_epoch_ref,
                                                f.account_revision_ref,
                                                f.authenticator_revision_ref,
                                                f.acceptance_revision_ref,
                                                f.snapshot_ref};
    std::uint64_t total = 1 + 1 + 8 + 1; // variant tag, method, accepted UTC, access flag
    for (const auto r : refs) {
        if (r.size() > l.reference_bytes || total > l.source_bytes ||
            r.size() > l.source_bytes - total)
            return false;
        total += r.size();
    }
    return total <= l.source_bytes;
}
} // namespace
// Membership, request, attempt and full lineage first; then the work on Q's own elapsed read
// (which checks that `work` is Q's active lifecycle work before sampling), then UTC.
std::variant<ReservedLogin, Category>
LocalLoginOwner::reserve_mint(AcceptedLogin &login, std::uint64_t work, std::string_view attempt,
                              const CompleteLocalCredentialFacts &current,
                              CurrentSessionClock &clock, const SessionLifecycleLimits &limits) {
    auto &i = *impl_;
    Lock lock(i.mutex);
    const auto *b = login.binding_.get();
    const auto f =
        b && b->owner.lock().get() == impl_.get() ? i.find(b->slot, b->generation) : nullptr;
    if (!f || !f->view.accepted || !f->lineage || !login.request_)
        return Category::unavailable; // LA14: no member
    auto &a = *f->view.accepted;
    if (login.request_->status().state != auth::RequestState::live) {
        Impl::invalidate(*f); // request termination invalidates the entry
        return Category::unavailable;
    }
    if (a.validity != Validity::live)
        return a.validity == Validity::poisoned ? Category::unavailable : Category::stale;
    if (attempt != a.attempt_ref || login.attempt_ref() != a.attempt_ref)
        return Category::denied;
    if (a.mint != Mint::available)
        return Category::unavailable; // at most one work per available attempt (LA10)
    if (!same(*f->lineage, current) || !current.account.current.application_access_enabled)
        return Category::stale;
    const auto elapsed = login.request_->lifecycle_elapsed(work);
    const auto *ns = std::get_if<std::uint64_t>(&elapsed);
    if (!ns || *ns < f->accepted_ns)
        return Category::unavailable; // not Q's active work, or no checked elapsed time
    if (*ns - f->accepted_ns >= i.options.retention_ms * ns_per_ms)
        return Category::stale; // retention expiry includes equality
    SessionClockResolution sampled = SessionSourceUnavailable{};
    try {
        sampled = clock.sample_current();
    } catch (...) {
    }
    const auto *now = std::get_if<SessionClockSample>(&sampled);
    if (!now || now->now_utc_ms < a.accepted_utc_ms)
        return Category::unavailable; // LA27: now before the accepted time
    if (too_old(now->now_utc_ms, a.accepted_utc_ms, i.options.freshness_ms))
        return Category::stale;
    // The original tuple with only the legitimate rehash lineage advances (LA §7), current
    // facts and the read snapshot. The verifier stays here.
    const auto &l = *f->lineage;
    CurrentAcceptanceFacts facts{
        {l.installation.current.installation_ref, l.account.current.account_ref, a.attempt_ref,
         l.installation.current.session_epoch_ref, l.account.current.session_epoch_ref,
         l.account.revision_ref, l.local.credential.revision_ref, a.acceptance_revision_ref,
         AcceptedSignInMethod::local_password, a.accepted_utc_ms},
        current.account.current,
        current.installation.current,
        current.account.revision_ref,
        current.local.credential.revision_ref,
        a.acceptance_revision_ref,
        current.snapshot_ref};
    if (!fits(facts, limits))
        return Category::resource_refusal;
    a.mint = Mint::reserved;
    f->work = work;
    return ReservedLogin{{f->slot, f->generation, work}, std::move(facts), *now};
}
// LA l.443-446: the same reservation, fresh full facts, the work's fixed execution UTC and a
// checked current elapsed read; no second reservation and no refreshed acceptance.
std::optional<Category>
LocalLoginOwner::revalidate_mint(AcceptedLogin &login, const ReservedLogin &held,
                                 const CompleteLocalCredentialFacts &current) {
    auto &i = *impl_;
    Lock lock(i.mutex);
    const auto &r = held.reservation;
    const auto *b = login.binding_.get();
    const auto f = b && b->owner.lock().get() == impl_.get() && b->slot == r.slot &&
                           b->generation == r.generation
                       ? i.find(r.slot, r.generation)
                       : nullptr;
    if (!f || !f->view.accepted || !f->lineage || !login.request_ ||
        f->view.accepted->mint != Mint::reserved || f->work != r.work)
        return Category::unavailable;
    const auto &a = *f->view.accepted;
    if (login.request_->status().state != auth::RequestState::live || a.validity != Validity::live)
        return Category::unavailable;
    if (login.attempt_ref() != a.attempt_ref || held.facts.accepted.attempt_ref != a.attempt_ref)
        return Category::denied;
    if (!same(*f->lineage, current) || !current.account.current.application_access_enabled)
        return Category::stale;
    const auto elapsed = login.request_->lifecycle_elapsed(r.work);
    const auto *ns = std::get_if<std::uint64_t>(&elapsed);
    if (!ns || *ns < f->accepted_ns)
        return Category::unavailable;
    if (*ns - f->accepted_ns >= i.options.retention_ms * ns_per_ms)
        return Category::stale;
    const auto utc = held.execution.now_utc_ms;
    if (utc < a.accepted_utc_ms)
        return Category::unavailable;
    if (too_old(utc, a.accepted_utc_ms, i.options.freshness_ms))
        return Category::stale;
    return std::nullopt;
}
} // namespace subathon::server::local_login
