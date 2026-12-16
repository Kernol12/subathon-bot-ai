// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): one row per example of docs/contracts/identity-enrollment-v1.md §9 (IE),
// revision 0 (advisor 245.2). Expected values come from IE, the specification (agreed
// initial-owner setup, AUTH-08) and guarded-enrollment-recovery-v1.md (GE), never from the
// code; F01's digest was computed independently (Python hashlib.blake2b, digest_size=32).
// Evidence level: the F rows are real; every C and E row runs the real API-014 host, the real
// issuer, pipeline and console adapter over FAKE GE §2 producers (`Facts` below), and the E
// rows also over #1266's real M1 input path (TK test grammar, the host's reservation port;
// revised baseline 245.3), the simulated P15 producer and the testing seams of IE §5/E5:
// "simulated" (GE G2, Z2). The testing policy checks nothing; the §5 rules (owner decision DM,
// revision 1, advisor 245.5) are covered by the real rows E07a-c, E11a-b and D02 and by E11c,
// which binds the production policy.
#include "../api_014/fixture.hpp"
#include "identity_console.hpp"
#include "identity_enrollment.hpp"

#include <subathon/core/enrollment_policy.hpp>

#include <subathon/server/testing/session_clock_host.hpp>

#include <QLocalSocket>
#include <QTemporaryDir>
#include <future>
#include <set>
#include <sodium.h>
#include <sstream>
#include <thread>
#include <unistd.h>

using namespace api014;
namespace id = subathon::server::identity;
namespace en = subathon::core::enrollment;

namespace {
// IE §4: the alphabet A, typed from the contract (not taken from the code).
constexpr std::string_view alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
bool symbols_of_a(std::string_view s, std::size_t length) {
    return s.size() == length && std::all_of(s.begin(), s.end(), [](char c) {
               return alphabet.find(c) != alphabet.npos;
           });
}
// Two synthetic, patterned codes (no random-looking literal).
const std::string code_c1 = "ABCDEFGHJKMNPQRSTVWXYZ0123";
const std::string code_c2 = "0123ABCDEFGHJKMNPQRSTVWXYZ";
// IE V2, computed here with libsodium directly, independent of identity::code_digest.
id::Digest blake(std::string_view s) {
    require(sodium_init() >= 0, "libsodium");
    id::Digest d{};
    crypto_generichash(d.data(), d.size(), reinterpret_cast<const unsigned char *>(s.data()),
                       s.size(), nullptr, 0);
    return d;
}
std::string hex(const id::Digest &d) {
    static const char *x = "0123456789abcdef";
    std::string out;
    for (const auto b : d) {
        out += x[b >> 4];
        out += x[b & 0xF];
    }
    return out;
}
// The trusted UTC behind the stage-body clock (GE G8), as api-014's E02_utc.
struct UtcSource final : CurrentSessionClock {
    std::atomic<std::int64_t> now{1000};
    SessionClockResolution sample_current() override { return SessionClockSample{now.load()}; }
};
using HostClockAccess = subathon::server::session_clock::testing::HostClockAccess;

// FAKE GE §2 producers for issue_setup and initial_owner (port behaviour only, GE Z2): the
// current T2 and owner facts, applied when a P9 transition stages, and every write recorded.
struct Facts final : auth::GuardedProducers {
    std::mutex mutex;
    std::map<char, unsigned> calls;
    id::ControlFacts control;
    bool set_present = false;
    LW binding_result = LW::staged, control_result = LW::staged;
    std::vector<auth::EnrollmentControl> expected; // P9's `expected` images
    std::vector<auth::ControlTransition> transitions;
    std::vector<auth::BindingFacts> bindings;
    std::vector<auth::InitialAccess> accesses;
    std::vector<auth::RecoveryTransition> sets;
    std::vector<auth::AuditEvent> audits;
    std::function<void()> during_audit;        // writer thread, once (C06)
    std::function<void()> during_control_read; // writer thread, once (C11)
    unsigned count(char port) {
        std::lock_guard lock(mutex);
        return calls[port];
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_binding(const std::optional<auth::BindingFacts> &,
                             const auth::BindingFacts &r) override {
        std::lock_guard lock(mutex);
        ++calls['D'];
        bindings.push_back(r);
        return auth::PortWrite{binding_result, {}};
    }
    auth::PortRead<auth::EnrollmentControl> read_enrollment_control(std::string_view i,
                                                                    std::string_view) override {
        if (auto f = std::exchange(during_control_read, {}))
            f();
        std::lock_guard lock(mutex);
        ++calls['e'];
        return auth::EnrollmentControl{std::string(i), "c-rev-1", id::encode(control)};
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_enrollment_control(const auth::EnrollmentControl &e,
                                        const auth::ControlTransition &t) override {
        std::lock_guard lock(mutex);
        ++calls['E'];
        expected.push_back(e);
        transitions.push_back(t);
        if (control_result == LW::staged) {
            if (const auto c = id::decode_change(t.detail)) {
                if (const auto *issue = std::get_if<id::IssueCode>(&*c))
                    control.code = issue->code;
                else
                    control = {true, true, std::nullopt}; // consumed and closed (IE T2, O1)
            }
        }
        return auth::PortWrite{control_result, {}};
    }
    auth::PortRead<auth::AccessFacts> read_access(std::string_view i, std::string_view t,
                                                  std::string_view) override {
        std::lock_guard lock(mutex);
        ++calls['p'];
        return auth::AccessFacts{std::string(i),
                                 std::string(t),
                                 "p-rev-1",
                                 {},
                                 auth::AccessAbsence{std::string(i), std::string(t), "p-rev-1"}};
    }
    auth::PortRead<auth::PortWrite> install_access(const auth::AccessAbsence &,
                                                   const auth::InitialAccess &a) override {
        std::lock_guard lock(mutex);
        ++calls['P'];
        accesses.push_back(a);
        return auth::PortWrite{LW::staged, {}};
    }
    auth::PortRead<auth::RecoveryControl> read_recovery_control(std::string_view i,
                                                                std::string_view) override {
        std::lock_guard lock(mutex);
        ++calls['r'];
        return auth::RecoveryControl{std::string(i), "", "r-rev-1",
                                     id::encode(id::RecoveryFacts{set_present})};
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_recovery_control(const auth::RecoveryControl &,
                                      const auth::RecoveryTransition &t) override {
        std::lock_guard lock(mutex);
        ++calls['R'];
        sets.push_back(t);
        return auth::PortWrite{LW::staged, {}};
    }
    auth::PortRead<auth::PortWrite> append_audit(const auth::AuditEvent &e) override {
        if (auto f = std::exchange(during_audit, {}))
            f();
        std::lock_guard lock(mutex);
        ++calls['L'];
        audits.push_back(e);
        return auth::PortWrite{LW::staged, {}};
    }
};

// IE §5 testing policy: checks nothing (no grammar, no minimum; DM).
struct AnyPolicy final : id::EnrollmentPolicy {
    std::optional<bool> accepts_password(std::span<const std::byte>) override { return true; }
};
// IE E5 testing output port (simulated): records each delivery.
struct TestOutput final : id::SecretOutput {
    unsigned reserved = 0, released = 0;
    std::vector<std::string> delivered;
    bool reserve() override { return ++reserved, true; }
    void deliver(std::span<const char> codes) override {
        delivered.emplace_back(codes.data(), codes.size());
    }
    void release() override { ++released; }
};
// GE L1/L9: the production primitive, counted; call `fail_at` (1-based) fails instead.
struct CountingWork final : id::PasswordWork {
    std::shared_ptr<id::PasswordWork> real = id::argon2id_work();
    std::atomic<unsigned> calls{0};
    unsigned fail_at = 0;
    std::optional<std::string> create(std::span<const std::byte> secret) override {
        if (++calls == fail_at)
            return std::nullopt;
        return real->create(secret);
    }
};

// One rig for both purposes: the real host with the real issuer, pipeline and adapter.
struct Enrollment {
    std::shared_ptr<UtcSource> utc = std::make_shared<UtcSource>();
    GuardedRig r;
    std::unique_ptr<subathon::server::session_clock::HostClock> clock =
        HostClockAccess::create(*r.instance, utc);
    std::shared_ptr<Facts> facts = std::make_shared<Facts>();
    std::shared_ptr<id::SetupIssuer> issuer = std::make_shared<id::SetupIssuer>();
    std::shared_ptr<AnyPolicy> policy = std::make_shared<AnyPolicy>();
    std::shared_ptr<id::EnrollmentPolicy> bound_policy = policy; // E11c binds the production one
    std::shared_ptr<TestOutput> output = std::make_shared<TestOutput>();
    std::shared_ptr<CountingWork> work = std::make_shared<CountingWork>();
    std::shared_ptr<id::SecretOutput> bound_output = output; // E13 binds the production one
    std::shared_ptr<id::InitialOwner> owner;
    std::shared_ptr<auth::GuardedStageDispatcher> console_dispatcher = issuer; // C10 replaces it
    std::unique_ptr<id::ConsoleAdapter> adapter;
    QTemporaryDir dir;
    uid_t uid = geteuid();
    QString path() const { return dir.filePath("console.sock"); }
    // `console`: also start the console adapter (C rows and E12).
    void start(bool console = true) {
        owner = std::make_shared<id::InitialOwner>(
            id::InitialOwner::Seams{bound_policy, bound_output, work});
        r.input.username = "newuser";
        r.input.token = code_c1;
        r.real_input = true; // 245.3: the code/token reaches the job only on the real path
        r.compose = [this](auth::GuardedPorts &gp) {
            gp.dispatchers[GuardedPurpose::issue_setup] = console_dispatcher;
            gp.dispatchers[GuardedPurpose::initial_owner] = owner;
            gp.producers[GuardedPurpose::issue_setup] = facts;
            gp.producers[GuardedPurpose::initial_owner] = facts;
        };
        r.start_guarded();
        if (!console)
            return;
        adapter = std::make_unique<id::ConsoleAdapter>(*r.auth_host, *issuer,
                                                       id::ConsoleOptions{path(), uid});
        require(adapter->listen(), "C1: the console adapter listens");
    }
    // A console client on this thread: sends `line`, returns everything read until the server
    // closes the connection.
    std::string ask(std::string_view line = id::request_line) {
        QLocalSocket s;
        s.connectToServer(path());
        r.wait([&] { return s.state() == QLocalSocket::ConnectedState; }, "Client connected");
        s.write(line.data(), static_cast<qint64>(line.size()));
        s.flush();
        QByteArray got;
        r.wait(
            [&] {
                got += s.readAll();
                return s.state() == QLocalSocket::UnconnectedState;
            },
            "The adapter answered and closed");
        got += s.readAll();
        return got.toStdString();
    }
    // An M1 original admitted over the real input path (245.3), handed to the pipeline and run
    // to its end.
    void enroll(std::int64_t now) {
        utc->now = now;
        auto p = r.peer();
        auto q = r.admit(p, purpose("initial_owner"));
        require(owner->start(std::move(q)), "The pipeline takes the admitted original");
        require(QTest::qWaitFor([&] { return !owner->running(); }, 120000),
                "The pipeline drove the original to its end");
    }
};
// IE C7: the two lines of a setup code, parsed whole: the code and the expiry text.
std::pair<std::string, std::string> code_reply(const std::string &reply) {
    const std::string head = "setup code: ", mid = "\nexpires: ";
    require(reply.rfind(head, 0) == 0 && reply.size() > head.size() + 26 + mid.size() &&
                reply.compare(head.size() + 26, mid.size(), mid) == 0 && reply.back() == '\n',
            "C7: `setup code: <26 symbols>` then `expires: <ISO-8601 UTC>`");
    const auto code = reply.substr(head.size(), 26);
    const auto expires = reply.substr(head.size() + 26 + mid.size());
    return {code, expires.substr(0, expires.size() - 1)};
}
id::ControlFacts live(const std::string &code, std::int64_t issued) {
    return {false, false, id::CurrentCode{blake(code), issued, issued + 900000}};
}
// No change by an M1 refusal before native work (IE E1): no native call, no write port,
// nothing delivered, accounts and credentials as seeded.
void refused_before_native(Enrollment &x, const char *where) {
    require(x.work->calls.load() == 0, where);
    for (const char port : std::string_view("DEPRL"))
        require(x.facts->count(port) == 0, where);
    require(x.output->delivered.empty(), where);
    require(x.r.accounts() == seeded_accounts && x.r.credentials() == seeded_credentials, where);
}
// IE §5 rows: `n` copies of `s`, and U3 on the bytes of `p`.
std::string times(std::size_t n, std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < n; ++i)
        out += s;
    return out;
}
bool password_ok(const std::string &p) {
    return en::password_acceptable(std::as_bytes(std::span(p.data(), p.size())));
}
std::optional<std::string> key(std::string_view s) { return en::username_key(s); }
} // namespace

class Access001Tests : public QObject {
    Q_OBJECT

  private slots:
    // F01 (IE V2, V5): lower-case input folds to upper case; its digest is unkeyed
    // BLAKE2b-256 of the upper-case bytes.
    void F01_fold_and_digest() {
        scenario([] {
            const auto folded = en::fold_code("abcdefghjkmnpqrstvwxyz0123");
            require(folded.has_value(), "Lower case is folded and accepted");
            require(std::string(folded->data(), folded->size()) == code_c1, "Folded to upper case");
            require(hex(id::code_digest(*folded)) ==
                        "a382975d87cd74931e1120c1cac897aa98ced1b65747bc616a6642fbe1305638",
                    "V2: BLAKE2b-256 of the 26 upper-case bytes");
        });
    }
    // F02 (IE V5): wrong length or a symbol outside A refuses; the valid twin is accepted.
    void F02_refused_data() {
        QTest::addColumn<QString>("input");
        QTest::newRow("len25") << QString::fromStdString(code_c1.substr(0, 25));
        QTest::newRow("len27") << QString::fromStdString(code_c1 + "4");
        for (const char *s : {"I", "L", "O", "U", "-", " "})
            QTest::newRow(s[0] == '-'   ? "hyphen"
                          : s[0] == ' ' ? "space"
                                        : s)
                << QString::fromStdString(code_c1.substr(0, 25) + s);
    }
    void F02_refused() {
        QFETCH(QString, input);
        scenario([input] {
            require(en::fold_code(code_c1).has_value(), "The valid twin is accepted");
            require(!en::fold_code(input.toStdString()).has_value(), "V5: refused");
        });
    }
    // F03 (IE V3): selector = first 6 symbols, secret = last 20.
    void F03_recovery_split() {
        scenario([] {
            const auto c = en::fold_code(code_c2);
            require(c.has_value(), "A valid recovery code");
            require(en::selector_of(*c) == "0123AB", "Selector: the first 6 symbols");
            require(en::secret_of(*c) == "CDEFGHJKMNPQRSTVWXYZ", "Secret: the last 20 symbols");
        });
    }
    // E07a (IE U1, U4): a username has 3-32 bytes; empty refuses. Real.
    void E07a_username_length() {
        scenario([] {
            require(!key("ab").has_value(), "2 bytes: refused");
            require(key("abc") == std::optional<std::string>("abc"), "3 bytes: accepted, key abc");
            require(key(times(32, "a")) == std::optional(times(32, "a")),
                    "32 bytes: accepted, key unchanged");
            require(!key(times(33, "a")).has_value(), "33 bytes: refused");
            require(!key("").has_value(), "Empty: refused");
        });
    }
    // E07b (IE U1): the first byte is a letter or digit; '.', '_' and '-' only after it. Real.
    void E07b_username_first_byte() {
        scenario([] {
            for (const char *s : {".abc", "_abc", "-abc"})
                require(!key(s).has_value(), "A leading '.', '_' or '-': refused");
            for (const char *s : {"1abc", "a.b_c-d", "abc-"})
                require(key(s) == std::optional<std::string>(s), "Accepted, key equal to input");
        });
    }
    // E07c (IE U1): a byte outside U1 refuses the whole input; nothing is trimmed or mapped,
    // and a non-ASCII capital does not fold. Real.
    void E07c_username_other_bytes() {
        scenario([] {
            for (const std::string s : {"ab c", "ab@c", "abc/", "abc\n",
                                        "str\xc3\xa9"
                                        "amer",
                                        "\xc3\x84"
                                        "bc"})
                require(!key(s).has_value(), "A byte outside U1: refused");
            require(key("abc").has_value(), "The valid twin is accepted");
        });
    }
    // E11a (IE U3, U4): ASCII passwords, at least 8 characters and at most 1024 bytes. Real.
    void E11a_password_length() {
        scenario([] {
            require(!password_ok(times(7, "a")), "7 characters: refused");
            require(password_ok(times(8, "a")), "8 characters: accepted");
            require(password_ok(times(1024, "a")), "1024 bytes: accepted");
            require(!password_ok(times(1025, "a")), "1025 bytes: refused");
            require(!password_ok(""), "Empty: refused");
        });
    }
    // E11b (IE U3): characters are the bytes outside 0x80-0xBF, counted as received with no
    // normalization; `é` = C3 A9, `e` + U+0301 = 65 CC 81. Real.
    void E11b_password_multibyte() {
        scenario([] {
            const std::string e_acute = "\xc3\xa9", e_comb = "e\xcc\x81";
            require(!password_ok(times(7, e_acute)),
                    "7 x e-acute (7 characters, 14 bytes): refused");
            require(password_ok(times(8, e_acute)),
                    "8 x e-acute (8 characters, 16 bytes): accepted");
            require(!password_ok(times(4, e_acute)),
                    "4 x e-acute (4 characters, 8 bytes): refused");
            require(password_ok(times(512, e_acute)), "512 x e-acute (1024 bytes): accepted");
            require(!password_ok(times(512, e_acute) + "a"), "1025 bytes: refused");
            require(password_ok(times(4, e_comb)),
                    "4 x (e + U+0301) (8 characters, 12 bytes): accepted");
            require(!password_ok(times(2, e_comb) + "ab"), "6 characters, 8 bytes: refused");
            require(!password_ok(std::string(8, '\x80')), "8 bytes 0x80 (0 characters): refused");
        });
    }
    // D02 (IE U2): only ASCII capitals fold; inputs that fold equal give one key. Real.
    void D02_username_folding() {
        scenario([] {
            for (const char *s : {"Streamer", "STREAMER", "streamer"})
                require(key(s) == std::optional<std::string>("streamer"), "One key `streamer`");
            require(key("ABC") == std::optional<std::string>("abc"), "ABC: key abc");
            require(key(times(32, "A")) == std::optional(times(32, "a")),
                    "32 capitals: 32 lower-case bytes, length unchanged");
            require(key("A.B_C-D") == std::optional<std::string>("a.b_c-d"), "A.B_C-D: a.b_c-d");
        });
    }

    // C01 (IE I1-I4, C7; spec: 15 minutes): no owner, no code, issuance at UTC 1000. Simulated.
    void C01_issue() {
        scenario([] {
            Enrollment x;
            x.start();
            const auto [code, expires] = code_reply(x.ask());
            require(symbols_of_a(code, 26), "V1: 26 symbols of A");
            require(expires == "1970-01-01T00:15:01.000Z", "Expiry 901000 ms");
            require(x.facts->transitions.size() == 1, "One P9 transition");
            require(
                id::decode_change(x.facts->transitions[0].detail) ==
                    std::optional<id::ControlChange>(id::IssueCode{{blake(code), 1000, 901000}}),
                "P9 issue {BLAKE2b(code), 1000, 901000}");
            require(x.facts->audits.size() == 1 && x.facts->audits[0].detail == "setup_code_issued",
                    "One P14 setup_code_issued");
            require(x.facts->count('p') == 0 && x.r.storage_calls("read_account") == 0 &&
                        x.r.storage_calls("read_local_credential") == 0 &&
                        x.r.directory->calls == 0,
                    "No P1, P2, P6 or P10 call");
            require(!x.issuer->holds_code(), "The code was handed to the sink and wiped");
        });
    }
    // C02 (ER05a; IE I1, O2): owner exists (head present, T2 open). Simulated.
    void C02_owner_exists() {
        scenario([] {
            Enrollment x;
            x.facts->control.owner_exists = true;
            x.start();
            require(x.ask() == "owner exists\n", "C7: `owner exists`");
            require(x.facts->count('e') >= 1 && x.facts->count('E') == 0 &&
                        x.facts->count('L') == 0,
                    "No P9 or P14 call");
            require(!x.issuer->holds_code(), "No candidate kept");
        });
    }
    // C03 (spec: replacement invalidates; IE I3): current c1 (expiry 901000), issuance at
    // UTC 5000. Simulated.
    void C03_replace() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 1000);
            x.utc->now = 5000;
            x.start();
            const auto [code, expires] = code_reply(x.ask());
            require(code != code_c1 && expires == "1970-01-01T00:15:05.000Z", "c2, expiry 905000");
            require(x.facts->transitions.size() == 1 &&
                        id::decode_change(x.facts->transitions[0].detail) ==
                            std::optional<id::ControlChange>(
                                id::IssueCode{{blake(code), 5000, 905000}}),
                    "P9 issue {digest(c2), 5000, 905000}");
            require(id::decode_control(x.facts->expected[0].detail) ==
                        std::optional(live(code_c1, 1000)),
                    "Against the image holding c1");
        });
    }
    // C04 (IE C2): the peer's uid differs from the server's. Simulated.
    void C04_other_uid() {
        scenario([] {
            Enrollment x;
            x.uid = geteuid() + 1;
            x.start();
            require(x.ask() == "unavailable\n", "C7: `unavailable`");
            require(x.facts->count('e') == 0 && x.r.inspect_auth().requests == 0,
                    "No invocation, scope or original");
        });
    }
    // C05 (IE C3, GE ER26): any other request. Simulated.
    void C05_request_data() {
        QTest::addColumn<QString>("line");
        QTest::newRow("extra_field") << "issue-setup-code extra\n";
        QTest::newRow("password") << "issue-setup-code\npassword=synthetic\n";
        QTest::newRow("trusted") << "issue-setup-code trusted=true\n";
    }
    void C05_request() {
        QFETCH(QString, line);
        scenario([line] {
            Enrollment x;
            x.start();
            require(x.ask(line.toStdString()) == "unavailable\n", "C7: `unavailable`");
            require(x.facts->count('e') == 0 && x.r.inspect_auth().requests == 0, "No scope");
        });
    }
    // C06 (IE I5, GE T4): the final stage commits; the client disconnects before the write.
    // Simulated.
    void C06_lost_output() {
        scenario([] {
            Enrollment x;
            std::promise<void> gone;
            auto released = gone.get_future().share();
            std::atomic<bool> in_audit{false};
            x.facts->during_audit = [&, released] {
                in_audit = true;
                released.wait_for(std::chrono::seconds(30));
            };
            x.start();
            QLocalSocket s;
            s.connectToServer(x.path());
            x.r.wait([&] { return s.state() == QLocalSocket::ConnectedState; }, "Connected");
            s.write(id::request_line.data(), static_cast<qint64>(id::request_line.size()));
            s.flush();
            x.r.wait([&] { return in_audit.load(); }, "The final stage reached P14");
            s.abort();
            x.r.wait([&] { return !x.adapter->invocation_live(); }, "The adapter saw the loss");
            gone.set_value();
            x.r.wait([&] { return x.r.inspect_auth().requests == 0; }, "The original ended");
            require(x.facts->count('E') == 1 && x.facts->count('L') == 1,
                    "The commit stands: the new code replaced the old one");
            require(x.facts->control.code.has_value(), "The new code is current");
            require(!x.issuer->holds_code(), "Output wiped, never re-emitted");
        });
    }
    // C07 (GE W2, ER16): the permit is held by a login. Simulated.
    void C07_busy() {
        scenario([] {
            Enrollment x;
            x.start();
            auto p = x.r.peer();
            auto login = x.r.AuthRig::admit(p, false);
            require(x.ask() == "busy\n", "C7: `busy`");
            require(x.facts->count('e') == 0 && x.facts->count('E') == 0, "No P8 or P9 call");
        });
    }
    // C08 (IE V1, L6): two issuances. Simulated.
    void C08_two_codes() {
        scenario([] {
            Enrollment x;
            x.start();
            const auto first = code_reply(x.ask()).first;
            const auto second = code_reply(x.ask()).first;
            require(symbols_of_a(first, 26) && symbols_of_a(second, 26), "26 symbols of A");
            require(first != second, "The two codes differ");
        });
    }
    // C09 (GE T2): the final stage rolls back (injected P9 CAS loss). Simulated.
    void C09_rollback() {
        scenario([] {
            Enrollment x;
            x.facts->control_result = LW::stale;
            x.start();
            require(x.ask().empty(), "Nothing printed");
            require(x.facts->count('E') == 1, "No second P9");
            require(!x.issuer->holds_code() && !x.adapter->invocation_live(), "Arena wiped");
        });
    }
    // C10 (IE C6, GE T3; E26 with the adapter present): finish_auth on the adapter's console
    // original publishes nothing. Simulated.
    void C10_finish_auth_unpublished() {
        scenario([] {
            Enrollment x;
            const auto &m = purpose("issue_setup");
            std::optional<auth::AuthResult<host::Admitted>> finished;
            x.r.guarded->done = [&](auth::GuardedCompletion &c, const auth::GuardedResultView &v) {
                if (v.stage == m.select)
                    (void)c.try_stage(m.final, payload("f"));
                else
                    finished = c.finish_auth(ReplyKind::success, reply("setup-code"));
            };
            x.console_dispatcher = x.r.guarded;
            x.start();
            require(x.ask().empty(), "Sink empty");
            require(finished.has_value() && !std::holds_alternative<host::Admitted>(*finished) &&
                        !std::holds_alternative<host::NotImplemented>(*finished),
                    "finish_auth publishes nothing");
            require(x.r.transport->handoffs == 0, "No transport handoff");
        });
    }
    // C11 (IE C4): a second connection while one invocation is live. Simulated.
    void C11_second_busy() {
        scenario([] {
            Enrollment x;
            std::promise<void> go;
            auto release = go.get_future().share();
            std::atomic<bool> held{false};
            x.facts->during_control_read = [&, release] {
                held = true;
                release.wait_for(std::chrono::seconds(30));
            };
            x.start();
            QLocalSocket first;
            first.connectToServer(x.path());
            x.r.wait([&] { return first.state() == QLocalSocket::ConnectedState; }, "Connected");
            first.write(id::request_line.data(), static_cast<qint64>(id::request_line.size()));
            first.flush();
            x.r.wait([&] { return held.load(); }, "The first invocation is live");
            require(x.ask() == "busy\n", "C7: `busy`");
            go.set_value();
            QByteArray got;
            x.r.wait(
                [&] {
                    got += first.readAll();
                    return first.state() == QLocalSocket::UnconnectedState;
                },
                "The first is answered");
            got += first.readAll();
            (void)code_reply(got.toStdString());
        });
    }
    // C12 (IE C8): the CLI client mode against a live listener. Simulated.
    void C12_cli_data() {
        QTest::addColumn<bool>("owner");
        QTest::newRow("code") << false;
        QTest::newRow("refusal") << true;
    }
    void C12_cli() {
        QFETCH(bool, owner);
        scenario([owner] {
            Enrollment x;
            x.facts->control.owner_exists = owner;
            x.start();
            std::ostringstream out;
            std::atomic<int> status{-1};
            std::thread client([&] { status = id::run_console_client(x.path(), out); });
            x.r.wait([&] { return status.load() != -1; }, "The client returned");
            client.join();
            if (owner) {
                require(out.str() == "owner exists\n" && status.load() == 1,
                        "One refusal line, nonzero");
                return;
            }
            const auto [code, expires] = code_reply(out.str());
            require(symbols_of_a(code, 26) && expires == "1970-01-01T00:15:01.000Z" &&
                        status.load() == 0,
                    "The two lines, exit 0");
        });
    }

    // E01 (spec: local credentials and recovery codes; GE ER01, L1; IE E1-E5): no owner, c1
    // expiry 900000, now 899999. Simulated.
    void E01_enroll() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start(false);
            const auto sessions = x.r.store.sessions();
            x.enroll(899999);
            const auto accounts = x.r.accounts();
            const auto credentials = x.r.credentials();
            require(accounts.size() == 2 && accounts[1][0] == "49" && accounts[1][1] == "4E",
                    "I: account N");
            require(credentials.size() == 2 && credentials[1][1] == "4E", "C: credential of N");
            for (const char port : std::string_view("DEPRL"))
                require(x.facts->count(port) == 1, "D, E, P, R and L once each");
            require(id::decode_change(x.facts->transitions[0].detail) ==
                        std::optional<id::ControlChange>(id::ConsumeAndClose{blake(code_c1)}),
                    "E consume_and_close {digest(c1)}");
            require(x.facts->accesses[0].detail == "protected_owner" &&
                        x.facts->audits[0].detail == "initial_owner_enrolled",
                    "P protected owner, L initial_owner_enrolled");
            require(x.work->calls.load() == 9, "Exactly 9 password primitives");
            require(x.output->delivered.size() == 1 && symbols_of_a(x.output->delivered[0], 8 * 26),
                    "8 codes delivered once");
            require(x.r.transport->takes == 1, "One nonsecret result");
            require(x.r.store.sessions() == sessions, "No session");
        });
    }
    // E02 (spec: 15 minutes; GE F3, D5): as E01 at now 900000. Simulated.
    void E02_expired() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start(false);
            x.enroll(900000);
            refused_before_native(x, "Expired: zero native calls, no change");
        });
    }
    // E03 (GE S2, ER29): the presented code's digest differs. Simulated.
    void E03_wrong_digest() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start(false);
            x.r.input.token = "ABCDEFGHJKMNPQRSTVWXYZ0124"; // a code never issued
            x.enroll(1000);
            refused_before_native(x, "Refused before native; zero candidates");
        });
    }
    // E04 (spec: replacement invalidates; 245.1 Q8): c1 replaced by c2, then c1. Simulated.
    void E04_replaced() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c2, 0);
            x.start(false);
            x.enroll(1000);
            refused_before_native(x, "Refused before native");
        });
    }
    // E05 (spec: only while no owner exists; GE ER03): owner exists. Simulated.
    void E05_owner_exists() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.facts->control.owner_exists = true;
            x.start(false);
            x.enroll(1000);
            refused_before_native(x, "Refused; no second owner");
        });
    }
    // E06 (spec: single-use, completion disables registration): replay of c1 after E01.
    // Simulated.
    void E06_replay() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start(false);
            x.enroll(1000);
            require(x.facts->count('E') == 1 && x.work->calls.load() == 9, "E01 committed");
            x.enroll(2000);
            require(x.facts->count('E') == 1 && x.work->calls.load() == 9 &&
                        x.output->delivered.size() == 1,
                    "The replay is refused before native work");
        });
    }
    // E08 (GE P7, ER37): the key is bound at the final P7 CAS (injected). Simulated.
    void E08_key_bound() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.facts->binding_result = LW::stale;
            x.start(false);
            x.enroll(1000);
            require(x.facts->count('D') == 1, "P7 was reached");
            require(x.r.accounts() == seeded_accounts && x.r.credentials() == seeded_credentials,
                    "Everything staged rolled back; no account adopted");
            require(x.output->delivered.empty(), "Nothing delivered");
        });
    }
    // E09 (GE L9, L10): native failure on recovery code 4 (call 5 after the password).
    // Simulated.
    void E09_native_failure() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.work->fail_at = 5;
            x.start(false);
            x.enroll(1000);
            require(x.work->calls.load() == 5, "No native call after the failure");
            require(x.facts->count('D') == 0 && x.facts->count('E') == 0 &&
                        x.facts->count('L') == 0,
                    "No commit");
            require(x.r.accounts() == seeded_accounts && x.output->delivered.empty() &&
                        x.facts->control == live(code_c1, 0),
                    "c1 still current; nothing delivered");
        });
    }
    // E10 (GE L0): after E01, no raw code in any port call, each verifier at most 127 bytes,
    // 8 distinct selectors. Simulated.
    void E10_stored_forms() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start(false);
            x.enroll(1000);
            require(x.output->delivered.size() == 1 && x.facts->sets.size() == 1, "E01 ran");
            const auto set = id::decode_set(x.facts->sets[0].detail);
            require(set.has_value() && set->codes.size() == 8, "Eight stored codes");
            const auto &raw = x.output->delivered[0];
            std::set<std::string> selectors;
            for (std::size_t i = 0; i < 8; ++i) {
                const auto code = raw.substr(i * 26, 26);
                const auto &stored = set->codes[i];
                require(stored.selector == code.substr(0, 6), "Selector: first 6 symbols");
                require(stored.verifier.size() <= 127 &&
                            stored.verifier.rfind("$argon2id$", 0) == 0,
                        "Argon2id verifier of at most 127 bytes");
                selectors.insert(stored.selector);
                for (const auto &t : x.facts->transitions)
                    require(t.detail.find(code) == std::string::npos, "No raw code in P9");
                require(x.facts->sets[0].detail.find(code) == std::string::npos &&
                            x.facts->audits[0].detail.find(code) == std::string::npos &&
                            x.facts->accesses[0].detail.find(code) == std::string::npos &&
                            x.facts->bindings[0].detail.find(code) == std::string::npos,
                        "No raw code in P7, P11, P13 or P14");
            }
            require(selectors.size() == 8, "8 distinct selectors");
        });
    }
    // E11c (IE U3, U5, U6; GE L0, ER15): as E01 with the production EnrollmentPolicy binding.
    // 7 bytes: refused after the selection; 8 bytes: as E01; 1025 bytes: refused by the host
    // before the seam. Simulated.
    void E11c_policy_data() {
        QTest::addColumn<int>("length");
        QTest::newRow("7") << 7;
        QTest::newRow("8") << 8;
        QTest::newRow("1025") << 1025;
    }
    void E11c_policy() {
        QFETCH(int, length);
        scenario([length] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.bound_policy = id::owner_policy();
            x.r.input.password = std::string(static_cast<std::size_t>(length), 'p');
            x.start(false);
            if (length == 1025) {
                auto p = x.r.peer();
                require(std::holds_alternative<auth::AuthFailure>(
                            x.r.begin_guarded(p, purpose("initial_owner").id)),
                        "1025 bytes: the host refuses before the seam");
                return refused_before_native(x, "1025 bytes: zero native calls, no change");
            }
            x.enroll(1000);
            require(x.facts->count('e') >= 1, "The selection ran");
            if (length == 7) {
                require(x.output->reserved == 0, "7 bytes: E5 not reserved");
                return refused_before_native(x, "7 bytes: refused, zero native calls, no change");
            }
            require(x.work->calls.load() == 9, "8 bytes: exactly 9 password primitives");
            for (const char port : std::string_view("DEPRL"))
                require(x.facts->count(port) == 1, "8 bytes: D, E, P, R and L once each");
            require(x.output->delivered.size() == 1, "8 bytes: 8 codes delivered once");
        });
    }
    // E12 (spec: completion disables registration): after E01 the console issues. Simulated.
    void E12_console_after() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.start();
            x.enroll(1000);
            require(x.facts->count('E') == 1, "E01 committed");
            require(x.ask() == "owner exists\n", "C7: `owner exists`");
            require(x.facts->count('E') == 1, "No P9 issue");
        });
    }
    // E13 (IE E2, E5; 245.1 Q3): the secret output port in its production binding.
    // Simulated.
    void E13_output_unavailable() {
        scenario([] {
            Enrollment x;
            x.facts->control = live(code_c1, 0);
            x.bound_output = id::unavailable_output();
            x.start(false);
            x.enroll(1000);
            require(x.facts->count('e') >= 1, "The selection ran");
            refused_before_native(x, "Refused at E2; zero native calls, no change");
        });
    }
};
QTEST_GUILESS_MAIN(Access001Tests)
#include "enrollment_tests.moc"
