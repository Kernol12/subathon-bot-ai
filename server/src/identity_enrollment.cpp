// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): identity-enrollment-v1.md (IE) §3-§7 over the API-014 guarded host.
#include "identity_enrollment.hpp"

#include <subathon/core/enrollment_policy.hpp>
#include <subathon/server/password_hashing.hpp>

#include <QObject>
#include <QTimer>
#include <atomic>
#include <charconv>
#include <cstring>
#include <limits>
#include <mutex>
#include <sodium.h>
#include <stdexcept>
#include <thread>

namespace subathon::server::identity {
namespace {
using auth::GuardedStage;
using LW = LifecycleWriteResult;
constexpr std::int64_t code_lifetime_ms = 900000; // spec: a setup code expires after 15 minutes
constexpr std::size_t recovery_codes = 8;         // IE T4
constexpr std::size_t code_length = core::enrollment::code_length;

void need_sodium() {
    if (sodium_init() < 0)
        throw std::runtime_error("libsodium unavailable");
}
std::string hex(std::span<const std::uint8_t> bytes) {
    static constexpr char x[] = "0123456789abcdef";
    std::string out;
    for (const auto b : bytes) {
        out += x[b >> 4];
        out += x[b & 0xF];
    }
    return out;
}
std::optional<Digest> unhex(std::string_view s) {
    Digest d{};
    if (s.size() != 2 * d.size())
        return std::nullopt;
    const auto nibble = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    for (std::size_t i = 0; i < d.size(); ++i) {
        const int hi = nibble(s[2 * i]), lo = nibble(s[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return std::nullopt;
        d[i] = static_cast<std::uint8_t>(hi << 4 | lo);
    }
    return d;
}
std::optional<std::int64_t> number(std::string_view s) {
    std::int64_t v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || ec != std::errc{} || end != s.data() + s.size())
        return std::nullopt;
    return v;
}
std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    for (std::size_t from = 0;;) {
        const auto at = s.find(sep, from);
        out.push_back(s.substr(from, at == s.npos ? s.npos : at - from));
        if (at == s.npos)
            return out;
        from = at + 1;
    }
}
// "<hex digest>,<issued>,<expires>"
std::string encode_code(const CurrentCode &c) {
    return hex(c.digest) + ',' + std::to_string(c.issued_utc_ms) + ',' +
           std::to_string(c.expires_utc_ms);
}
std::optional<CurrentCode> decode_code(std::string_view s) {
    const auto parts = split(s, ',');
    if (parts.size() != 3)
        return std::nullopt;
    const auto d = unhex(parts[0]);
    const auto issued = number(parts[1]), expires = number(parts[2]);
    if (!d || !issued || !expires)
        return std::nullopt;
    return CurrentCode{*d, *issued, *expires};
}
// "<key>=0" or "<key>=1"
std::optional<bool> flag(std::string_view s, std::string_view key) {
    if (s.size() != key.size() + 2 || s.substr(0, key.size()) != key || s[key.size()] != '=' ||
        (s.back() != '0' && s.back() != '1'))
        return std::nullopt;
    return s.back() == '1';
}

std::span<const std::byte> bytes_of(std::string_view s) {
    return std::as_bytes(std::span<const char>(s.data(), s.size()));
}
std::string_view text_of(std::span<const std::byte> s) {
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
api_host::OwnedReply reply(std::string_view s) {
    const auto b = bytes_of(s);
    return {std::vector<std::byte>(b.begin(), b.end())};
}
// The value of a port read, or null for a failure or an absence.
template <class T, class R> const T *value(const R &r) {
    const auto *read = std::get_if<0>(&r);
    return read ? std::get_if<T>(read) : nullptr;
}
// Whether a port read answered `missing`: the absence E1 requires.
template <class R> bool absent(const R &r) {
    const auto *read = std::get_if<0>(&r);
    const auto *f = read ? std::get_if<AccountSessionReadFailure>(read) : nullptr;
    return f && *f == AccountSessionReadFailure::missing;
}
// A write that staged. Anything else has already failed the stage (GE F4): it rolls back.
bool staged(const auth::AuthResult<auth::PortWrite> &w) {
    const auto *v = std::get_if<auth::PortWrite>(&w);
    return v && v->result == LW::staged;
}
bool staged(const auth::AuthResult<LW> &w) {
    const auto *v = std::get_if<LW>(&w);
    return v && *v == LW::staged;
}
// GE G8: the stage UTC of this body, or nullopt when the source is unavailable.
std::optional<std::int64_t> stage_utc(auth::EnrollmentExecution &e) {
    const auto clock = e.clock();
    if (!clock)
        return std::nullopt;
    const auto r = clock->sample_current();
    if (const auto *s = std::get_if<SessionClockSample>(&r))
        return s->now_utc_ms;
    return std::nullopt;
}
Digest digest_of(std::span<const std::byte> payload) {
    Digest d{};
    std::memcpy(d.data(), payload.data(), d.size());
    return d;
}
// GE §5 output arena: one guarded, locked allocation, wiped whole before it is freed.
class Arena {
  public:
    explicit Arena(std::size_t n) : n_(n) {}
    ~Arena() { wipe(); }
    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;
    char *take() {
        wipe();
        need_sodium();
        p_ = static_cast<char *>(sodium_malloc(n_));
        return p_;
    }
    char *data() const noexcept { return p_; }
    bool held() const noexcept { return p_ != nullptr; }
    void wipe() noexcept {
        if (!p_)
            return;
        sodium_memzero(p_, n_);
        sodium_free(p_);
        p_ = nullptr;
    }

  private:
    std::size_t n_;
    char *p_ = nullptr;
};
void wipe(std::string &s) noexcept {
    if (!s.empty())
        sodium_memzero(s.data(), s.size());
    s.clear();
}
// A fresh opaque reference (revision and epoch values of the new account and credential).
std::string random_ref() {
    std::array<std::uint8_t, 16> b{};
    randombytes_buf(b.data(), b.size());
    return hex(b);
}
} // namespace

Digest code_digest(const Code &code) {
    need_sodium();
    Digest d{};
    crypto_generichash(d.data(), d.size(), reinterpret_cast<const unsigned char *>(code.data()),
                       code.size(), nullptr, 0);
    return d;
}
Code random_code() {
    need_sodium();
    std::array<std::uint8_t, code_length> b{};
    randombytes_buf(b.data(), b.size());
    const auto code = core::enrollment::code_from_random(b);
    sodium_memzero(b.data(), b.size());
    return code;
}
// GE P15 (#1401): each draw is 32 fresh bytes of the system random source as 64 lowercase hex
// characters (IS D7). No storage access; P3/P7 refuse a colliding candidate.
std::shared_ptr<auth::CandidateKeyPort> random_candidate_keys() {
    struct Keys final : auth::CandidateKeyPort {
        auth::AuthResult<auth::PortRead<auth::CandidateAccountKey>>
        next_candidate_account_key() override {
            need_sodium();
            std::array<std::uint8_t, 32> b{};
            randombytes_buf(b.data(), b.size());
            return auth::PortRead<auth::CandidateAccountKey>{auth::CandidateAccountKey{hex(b)}};
        }
    };
    return std::make_shared<Keys>();
}

// O3: "owner=<0|1>;closed=<0|1>;code=<code or ->".
std::string encode(const ControlFacts &f) {
    return std::string("owner=") + (f.owner_exists ? '1' : '0') +
           ";closed=" + (f.closed ? '1' : '0') + ";code=" + (f.code ? encode_code(*f.code) : "-");
}
std::optional<ControlFacts> decode_control(std::string_view s) {
    const auto parts = split(s, ';');
    if (parts.size() != 3 || parts[2].substr(0, 5) != "code=")
        return std::nullopt;
    const auto owner = flag(parts[0], "owner"), closed = flag(parts[1], "closed");
    if (!owner || !closed)
        return std::nullopt;
    ControlFacts f{*owner, *closed, std::nullopt};
    const auto code = parts[2].substr(5);
    if (code != "-" && !(f.code = decode_code(code)))
        return std::nullopt;
    return f;
}
// O4: "issue=<code>" or "consume=<hex digest>".
std::string encode(const ControlChange &c) {
    if (const auto *issue = std::get_if<IssueCode>(&c))
        return "issue=" + encode_code(issue->code);
    return "consume=" + hex(std::get<ConsumeAndClose>(c).digest);
}
std::optional<ControlChange> decode_change(std::string_view s) {
    if (s.substr(0, 6) == "issue=") {
        if (const auto c = decode_code(s.substr(6)))
            return IssueCode{*c};
    } else if (s.substr(0, 8) == "consume=") {
        if (const auto d = unhex(s.substr(8)))
            return ConsumeAndClose{*d};
    }
    return std::nullopt;
}
// O5: "set=<0|1>".
std::string encode(const RecoveryFacts &f) { return f.set_present ? "set=1" : "set=0"; }
std::optional<RecoveryFacts> decode_recovery(std::string_view s) {
    if (const auto v = flag(s, "set"))
        return RecoveryFacts{*v};
    return std::nullopt;
}
// T4: one "<selector> <verifier>\n" line per code, in delivery order.
std::string encode(const InitialSet &set) {
    std::string out;
    for (const auto &c : set.codes)
        out += c.selector + ' ' + c.verifier + '\n';
    return out;
}
std::optional<InitialSet> decode_set(std::string_view s) {
    if (s.empty() || s.back() != '\n')
        return std::nullopt;
    InitialSet set;
    for (const auto line : split(s.substr(0, s.size() - 1), '\n')) {
        const auto at = line.find(' ');
        if (at != core::enrollment::selector_length || at + 1 == line.size() ||
            line.find(' ', at + 1) != line.npos)
            return std::nullopt;
        set.codes.push_back({std::string(line.substr(0, at)), std::string(line.substr(at + 1))});
    }
    return set;
}

namespace {
struct OwnerRules final : EnrollmentPolicy {
    std::optional<bool> accepts_password(std::span<const std::byte> password) override {
        return core::enrollment::password_acceptable(password);
    }
};
struct Refusing final : SecretOutput {
    bool reserve() override { return false; }
    void deliver(std::span<const char>) override {}
    void release() override {}
};
struct Argon2id final : PasswordWork {
    std::optional<std::string> create(std::span<const std::byte> secret) override {
        try {
            return create_password_hash(secret);
        } catch (const PasswordHashingFailure &) {
            return std::nullopt;
        }
    }
};
} // namespace
std::shared_ptr<EnrollmentPolicy> owner_policy() { return std::make_shared<OwnerRules>(); }
std::shared_ptr<SecretOutput> unavailable_output() { return std::make_shared<Refusing>(); }
std::shared_ptr<PasswordWork> argon2id_work() { return std::make_shared<Argon2id>(); }

// ---- M4: SetupIssuer (IE §6) ----------------------------------------------------------------
// Envelopes: "owner" (O2), "fail" (ends the original unavailable), "ok:<T2 revision>" after
// the selection, "code" after the issuance.
struct SetupIssuer::Impl {
    mutable std::mutex mutex;
    Arena code{code_length};  // the generated code until the sink takes it
    std::int64_t expires = 0; // written by commit_issue's body, read by its completion
};
SetupIssuer::SetupIssuer() : impl_(std::make_unique<Impl>()) {}
SetupIssuer::~SetupIssuer() = default;

std::optional<api_host::OwnedReply> SetupIssuer::execute(auth::EnrollmentExecution &e,
                                                         auth::GuardedStageView v) {
    const auto read = e.read_enrollment_control(); // I1: P8 only
    const auto *control = value<auth::EnrollmentControl>(read);
    const auto facts = control ? decode_control(control->detail) : std::nullopt;
    if (!facts)
        return reply("fail");
    if (facts->owner_exists || facts->closed)
        return reply("owner");
    if (v.stage == GuardedStage::select_issue)
        return reply("ok:" + control->revision_ref);
    // I3: the payload is the digest, then the expected T2 revision (I2).
    if (v.payload.size() < sizeof(Digest) ||
        text_of(v.payload.subspan(sizeof(Digest))) != control->revision_ref)
        return reply("fail");
    const auto issued = stage_utc(e);
    if (!issued || *issued > std::numeric_limits<std::int64_t>::max() - code_lifetime_ms)
        return reply("fail"); // GE D5: checked
    const CurrentCode next{digest_of(v.payload), *issued, *issued + code_lifetime_ms};
    // M4 (GE G9): the installation from P8, no target and no actor.
    if (!staged(e.compare_exchange_enrollment_control(
            *control, {control->installation_ref, "", "", encode(IssueCode{next})})) ||
        !staged(e.append_security_audit(
            {control->installation_ref, "", "", "", "", "", std::string(setup_code_issued)})))
        return std::nullopt;
    std::lock_guard lock(impl_->mutex);
    impl_->expires = next.expires_utc_ms;
    return reply("code");
}
void SetupIssuer::settle(const auth::GuardedSettlementView &v) {
    // I4: a rollback or an unknown outcome wipes the arena.
    if (v.transaction != TransactionOutcome::committed || v.error != WorkError::none ||
        v.envelope != auth::Envelope::normal)
        discard();
}
void SetupIssuer::complete(auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
    const auto envelope = text_of(v.envelope);
    if (envelope == "owner") {
        discard();
        (void)c.finish_console({auth::ConsoleOutput::Kind::owner_exists, {}, 0});
        return;
    }
    if (v.stage == GuardedStage::select_issue && envelope.substr(0, 3) == "ok:") {
        // I2: one code into the guarded arena; its digest and the revision go onward.
        std::string payload(sizeof(Digest), '\0');
        {
            std::lock_guard lock(impl_->mutex);
            char *out = impl_->code.take();
            if (out) {
                auto code = random_code();
                std::memcpy(out, code.data(), code.size());
                const auto d = code_digest(code);
                sodium_memzero(code.data(), code.size());
                std::memcpy(payload.data(), d.data(), d.size());
            }
        }
        payload += envelope.substr(3);
        if (holds_code() && std::holds_alternative<std::uint64_t>(
                                c.try_stage(GuardedStage::commit_issue, bytes_of(payload))))
            return;
        discard();
        (void)c.finish_auth(auth::ReplyKind::refusal, {});
        return;
    }
    if (v.stage == GuardedStage::commit_issue && envelope == "code") {
        // I4: written once to the sink through C6, then wiped.
        std::unique_lock lock(impl_->mutex);
        const char *code = impl_->code.data();
        const auto expires = impl_->expires;
        lock.unlock();
        if (code)
            (void)c.finish_console(
                {auth::ConsoleOutput::Kind::setup_code, {code, code_length}, expires});
        discard();
        if (code)
            return;
    }
    discard();
    (void)c.finish_auth(auth::ReplyKind::refusal, {}); // ends a console original unavailable
}
void SetupIssuer::discard() noexcept {
    std::lock_guard lock(impl_->mutex);
    impl_->code.wipe();
}
bool SetupIssuer::holds_code() const noexcept {
    std::lock_guard lock(impl_->mutex);
    return impl_->code.held();
}

// ---- M1: InitialOwner (IE §7) ---------------------------------------------------------------
// Envelopes: "ok" (selection passed), "done" (committed), "no" (refused).
struct InitialOwner::Impl {
    Seams seams;
    QObject context; // queued calls back to the Qt thread
    QTimer poll;     // ends the drive once the original is no longer live
    std::optional<auth::AuthRequestHandle> handle;
    std::optional<auth::AuthJob> job; // borrowed until the worker returned
    bool reserved = false;
    std::thread worker;
    // Shared with the final stage body; written before its post (happens-before).
    std::mutex mutex;
    Digest digest{};
    std::string verifier;
    InitialSet set;
    Arena arena{recovery_codes * code_length};

    explicit Impl(Seams s) : seams(std::move(s)) {
        poll.setInterval(20);
        QObject::connect(&poll, &QTimer::timeout, &context, [this] {
            if (handle && handle->status().state != auth::RequestState::live && !worker.joinable())
                finish();
        });
    }
    ~Impl() {
        if (worker.joinable())
            worker.join(); // X2
        wipe_all();
    }
    void wipe_all() {
        std::lock_guard lock(mutex);
        arena.wipe();
        identity::wipe(verifier);
        for (auto &c : set.codes)
            identity::wipe(c.verifier);
        set.codes.clear();
        digest.fill(0);
    }
    void cancel_later() {
        QMetaObject::invokeMethod(
            &context,
            [this] {
                if (handle)
                    handle->cancel();
            },
            Qt::QueuedConnection);
    }
    // Ends the drive: wipes everything, releases the output port and drops the handle.
    void finish() {
        poll.stop();
        job.reset();
        wipe_all();
        if (reserved)
            seams.output->release();
        reserved = false;
        if (handle && handle->status().state == auth::RequestState::live)
            handle->cancel();
        handle.reset();
    }
    // E3, worker thread: 1 password create, then 8 codes into the arena with one create each.
    bool work() {
        auto password = seams.work->create(job->password());
        if (!password)
            return false;
        InitialSet out;
        for (std::size_t i = 0; i < recovery_codes; ++i) {
            auto code = random_code();
            std::memcpy(arena.data() + i * code_length, code.data(), code_length);
            auto v = seams.work->create(std::as_bytes(std::span<const char>(code)));
            const std::string selector(core::enrollment::selector_of(code));
            sodium_memzero(code.data(), code.size());
            if (!v) {
                wipe(*password);
                return false;
            }
            out.codes.push_back({selector, std::move(*v)});
        }
        std::lock_guard lock(mutex);
        verifier = std::move(*password);
        set = std::move(out);
        return true;
    }
    // Qt: the worker returned; post the final stage or end.
    void worked(bool ok) {
        worker.join();
        job.reset();
        if (!handle)
            return;
        handle->end_password_work();
        if (!ok || !std::holds_alternative<std::uint64_t>(handle->try_guarded_stage(
                       GuardedStage::commit_enrollment, std::as_bytes(std::span(digest)))))
            finish();
    }
};
InitialOwner::InitialOwner(Seams s) : impl_(std::make_unique<Impl>(std::move(s))) {}
InitialOwner::~InitialOwner() = default;

bool InitialOwner::start(auth::AuthRequestHandle q) {
    auto &m = *impl_;
    if (m.handle) {
        q.cancel();
        return false;
    }
    m.handle.emplace(std::move(q));
    m.poll.start();
    auto borrowed = m.handle->job();
    std::optional<Code> code;
    if (auto *job = std::get_if<auth::AuthJob>(&borrowed)) {
        m.job.emplace(std::move(*job));
        code = core::enrollment::fold_code(text_of(m.job->token())); // V5
    }
    if (!code) {
        m.cancel_later();
        return true;
    }
    m.digest = code_digest(*code); // V2, computed once (GE S6)
    sodium_memzero(code->data(), code->size());
    if (!std::holds_alternative<std::uint64_t>(m.handle->try_guarded_stage(
            GuardedStage::select_enrollment, std::as_bytes(std::span(m.digest)))))
        m.cancel_later();
    return true;
}
bool InitialOwner::running() const noexcept { return impl_->handle.has_value(); }

std::optional<api_host::OwnedReply> InitialOwner::execute(auth::EnrollmentExecution &e,
                                                          auth::GuardedStageView v) {
    if (v.payload.size() != sizeof(Digest))
        return reply("no");
    const auto presented = digest_of(v.payload);
    // E1/E4: reads a, c, d, e, p, r.
    const auto a = e.read_bound_account();
    const auto c = e.read_bound_local_credential();
    const auto d = e.read_original_binding();
    const auto ec = e.read_enrollment_control();
    const auto p = e.read_bound_access();
    const auto r = e.read_recovery_control();
    const auto *control = value<auth::EnrollmentControl>(ec);
    const auto facts = control ? decode_control(control->detail) : std::nullopt;
    const auto *access = value<auth::AccessFacts>(p);
    const auto *recovery = value<auth::RecoveryControl>(r);
    const auto set = recovery ? decode_recovery(recovery->detail) : std::nullopt;
    const auto now = stage_utc(e);
    if (!facts || facts->owner_exists || facts->closed || !facts->code ||
        sodium_memcmp(facts->code->digest.data(), presented.data(), presented.size()) != 0 ||
        !now || *now >= facts->code->expires_utc_ms || !absent(a) || !absent(c) || !absent(d) ||
        !access || !access->absence || !set || set->set_present)
        return reply("no");
    if (v.stage == GuardedStage::select_enrollment)
        return reply("ok");
    // E4: commit_enrollment stages I, C, D, E, P, R and L; any loss rolls everything back.
    std::unique_lock lock(impl_->mutex);
    if (sodium_memcmp(impl_->digest.data(), presented.data(), presented.size()) != 0 ||
        impl_->set.codes.size() != recovery_codes)
        return reply("no"); // GE S8: the same digest
    const StoredAccountFacts account{{"", "", random_ref(), true}, random_ref()};
    const StoredLocalCredential credential{"", {"", random_ref(), impl_->verifier}};
    const auto stored_set = encode(impl_->set);
    lock.unlock();
    if (!staged(e.insert_bound_account(account)) ||
        !staged(e.replace_bound_local_credential(std::nullopt, credential, account)) ||
        !staged(e.compare_exchange_original_binding(std::nullopt, {})) ||
        !staged(e.compare_exchange_enrollment_control(
            *control, {"", "", "", encode(ConsumeAndClose{presented})})) ||
        !staged(e.install_enrollment_access(*access->absence,
                                            {"", "", std::string(protected_owner)})) ||
        !staged(e.compare_exchange_recovery_control(*recovery, {"", "", "", stored_set})) ||
        !staged(
            e.append_security_audit({"", "", "", "", "", "", std::string(initial_owner_enrolled)})))
        return std::nullopt;
    return reply("done");
}
void InitialOwner::settle(const auth::GuardedSettlementView &) {
    // A failed stage ends the original (GE G7); the poll then ends the drive.
}
void InitialOwner::complete(auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
    auto &m = *impl_;
    const auto envelope = text_of(v.envelope);
    if (v.stage == GuardedStage::select_enrollment && envelope == "ok" && m.job) {
        // E1 policy seam (DM), then E2: reserve the output port before any candidate.
        if (m.seams.policy->accepts_password(m.job->password()).value_or(false) &&
            m.seams.output->reserve()) {
            m.reserved = true;
            if (m.arena.take()) {
                m.worker = std::thread([&m] {
                    const bool ok = m.work();
                    QMetaObject::invokeMethod(
                        &m.context, [&m, ok] { m.worked(ok); }, Qt::QueuedConnection);
                });
                return;
            }
        }
        m.cancel_later();
        return;
    }
    if (v.stage == GuardedStage::commit_enrollment && envelope == "done") {
        // E5: deliver the eight codes once, wipe, then the nonsecret result (GE T3).
        m.seams.output->deliver({m.arena.data(), recovery_codes * code_length});
        m.wipe_all();
        m.seams.output->release();
        m.reserved = false;
        (void)c.finish_auth(auth::ReplyKind::success, reply("enrolled"));
        return;
    }
    if (v.stage == GuardedStage::commit_enrollment)
        (void)c.finish_auth(auth::ReplyKind::refusal, reply("refused"));
    else
        m.cancel_later();
}
} // namespace subathon::server::identity
