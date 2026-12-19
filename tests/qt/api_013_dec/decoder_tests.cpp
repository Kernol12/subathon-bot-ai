// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the login and owner-setup body decoders, rows DA01-DA20 and DS01-DS07 of
// the #1280 case-table draft (part A, with errata E1). Expected values come from
// http-api-login-v1 (LG), http-api-owner-setup-v1 (OS), reference-http-v1 (RH) and host-auth
// rebase part 2 (RB2), never from the decoder. Pure: byte strings in, causes, lengths and bytes
// out. Bodies are built at run time from member names and values (owner item ED).
#include "login_body_decoder.hpp"
#include "owner_setup_body_decoder.hpp"

#include <QByteArray>
#include <QtTest/QtTest>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// DA18: a test-local count of every allocation made while `g_counting` is set.
namespace {
std::atomic<bool> g_counting{false};
std::atomic<std::size_t> g_allocations{0};

void *counted_alloc(std::size_t n) noexcept {
    if (g_counting.load(std::memory_order_relaxed))
        g_allocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(n == 0 ? 1 : n);
}
void *counted_aligned(std::size_t n, std::align_val_t a) noexcept {
    if (g_counting.load(std::memory_order_relaxed))
        g_allocations.fetch_add(1, std::memory_order_relaxed);
    const auto align = static_cast<std::size_t>(a);
    const auto size = ((n == 0 ? 1 : n) + align - 1) / align * align;
    return std::aligned_alloc(align, size);
}
} // namespace

void *operator new(std::size_t n) {
    if (void *p = counted_alloc(n))
        return p;
    throw std::bad_alloc();
}
void *operator new[](std::size_t n) {
    if (void *p = counted_alloc(n))
        return p;
    throw std::bad_alloc();
}
void *operator new(std::size_t n, const std::nothrow_t &) noexcept { return counted_alloc(n); }
void *operator new[](std::size_t n, const std::nothrow_t &) noexcept { return counted_alloc(n); }
void *operator new(std::size_t n, std::align_val_t a) {
    if (void *p = counted_aligned(n, a))
        return p;
    throw std::bad_alloc();
}
void *operator new[](std::size_t n, std::align_val_t a) {
    if (void *p = counted_aligned(n, a))
        return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete(void *p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void *p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void *p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t, std::align_val_t) noexcept { std::free(p); }

namespace {
namespace dec = subathon::server::auth_body;

constexpr auto kSentinel = std::byte{0xEE};
constexpr std::size_t kGuard = 16;
const std::string kUnchanged = "unchanged selection";

// --- body builders: every body is assembled at run time ---------------------------------------
using Member = std::pair<QByteArray, QByteArray>; // raw member name (may hold escapes), raw value

QByteArray str(const QByteArray &content) { return '"' + content + '"'; }
QByteArray obj(std::initializer_list<Member> members) {
    QByteArray out("{");
    bool first = true;
    for (const auto &[name, value] : members) {
        if (!first)
            out += ',';
        first = false;
        out += str(name) + ':' + value;
    }
    return out + '}';
}
QByteArray user() { return QByteArrayLiteral("streamer"); }
QByteArray pw8() { return QByteArray(8, 'a'); }
// The OS F01 example code: ten digits, then the first 16 lower-case Crockford letters.
QByteArray code26() {
    return QByteArrayLiteral("0123456789") + QByteArrayLiteral("abcdefghjkmnpqrstvwxyz").left(16);
}
QByteArray e_acute() { return QByteArrayLiteral("\xC3\xA9"); }
QByteArray esc(const char *escape, int n) { return QByteArray(escape).repeated(n); }
QByteArray login(const QByteArray &username, const QByteArray &password) {
    return obj({{"username", str(username)}, {"password", str(password)}});
}
QByteArray setup(const QByteArray &code, const QByteArray &username, const QByteArray &password) {
    return obj(
        {{"setup_code", str(code)}, {"username", str(username)}, {"password", str(password)}});
}
// Inserts spaces after the opening brace until the body has `total` bytes.
QByteArray pad_to(const QByteArray &body, int total) {
    return body.left(1) + QByteArray(total - static_cast<int>(body.size()), ' ') + body.mid(1);
}

std::span<const std::byte> view(const QByteArray &b) {
    return {reinterpret_cast<const std::byte *>(b.constData()), static_cast<std::size_t>(b.size())};
}

// A caller-provided secret buffer: `n` bytes for the decoder, then kGuard guard bytes. Every
// byte starts as kSentinel, so a write past the span or on refusal is visible.
class Buffer {
  public:
    explicit Buffer(std::size_t n) : bytes_(n + kGuard, kSentinel), n_(n) {}
    std::span<std::byte> span() { return {bytes_.data(), n_}; }
    QByteArray written() const {
        return QByteArray(reinterpret_cast<const char *>(bytes_.data()), static_cast<int>(n_));
    }
    bool guard_intact() const {
        for (std::size_t i = n_; i < bytes_.size(); ++i)
            if (bytes_[i] != kSentinel)
                return false;
        return true;
    }
    bool untouched() const {
        for (const auto b : bytes_)
            if (b != kSentinel)
                return false;
        return true;
    }

  private:
    std::vector<std::byte> bytes_;
    std::size_t n_;
};

// --- whole-value descriptions, so one QCOMPARE checks the exact cause or the whole struct ----
QByteArray cause_name(dec::BodyCause c) {
    switch (c) {
    case dec::BodyCause::invalid_encoding:
        return "invalid_encoding";
    case dec::BodyCause::invalid_json:
        return "invalid_json";
    case dec::BodyCause::invalid_primitive:
        return "invalid_primitive";
    case dec::BodyCause::resource_limit:
        return "resource_limit";
    }
    return "unknown cause " + QByteArray::number(static_cast<int>(c));
}
QByteArray login_ok(qsizetype password, bool remember) {
    return "accepted password=" + QByteArray::number(password) +
           " remember=" + (remember ? "true" : "false");
}
QByteArray setup_ok(qsizetype password, qsizetype code) {
    return "accepted password=" + QByteArray::number(password) +
           " setup_code=" + QByteArray::number(code);
}
QByteArray describe(const std::variant<dec::BodyCause, dec::LoginLengths> &r) {
    if (const auto *c = std::get_if<dec::BodyCause>(&r))
        return cause_name(*c);
    const auto &l = std::get<dec::LoginLengths>(r);
    return login_ok(static_cast<qsizetype>(l.password_bytes), l.remember);
}
QByteArray describe(const std::variant<dec::BodyCause, dec::OwnerSetupLengths> &r) {
    if (const auto *c = std::get_if<dec::BodyCause>(&r))
        return cause_name(*c);
    const auto &l = std::get<dec::OwnerSetupLengths>(r);
    return setup_ok(static_cast<qsizetype>(l.password_bytes),
                    static_cast<qsizetype>(l.setup_code_bytes));
}
QByteArray describe(const std::optional<dec::BodyCause> &r) {
    return r ? cause_name(*r) : QByteArray("accepted");
}

// --- shared checks (callers return when QTest::currentTestFailed()) --------------------------
// Pass 1 accepts with exactly these lengths; pass 2 writes exactly `password` into a span of
// that size, nothing past it, and yields exactly `username`.
void login_accepted(const QByteArray &body, const QByteArray &password, bool remember,
                    const QByteArray &username) {
    QCOMPARE(describe(dec::measure_login_body(view(body))), login_ok(password.size(), remember));
    Buffer out(static_cast<std::size_t>(password.size()));
    std::string selection = kUnchanged;
    QVERIFY(dec::decode_login_body(view(body), out.span(), selection));
    QCOMPARE(out.written(), password);
    QVERIFY(out.guard_intact());
    QCOMPARE(QByteArray::fromStdString(selection), username);
}
// Pass 1 refuses with exactly `cause`; pass 2 with spans of the valid body's sizes refuses and
// writes nothing at all.
void login_refused(const QByteArray &body, const QByteArray &cause, qsizetype password) {
    QCOMPARE(describe(dec::measure_login_body(view(body))), cause);
    Buffer out(static_cast<std::size_t>(password));
    std::string selection = kUnchanged;
    QVERIFY(!dec::decode_login_body(view(body), out.span(), selection));
    QVERIFY(out.untouched());
    QCOMPARE(selection, kUnchanged);
}
void setup_accepted(const QByteArray &body, const QByteArray &code, const QByteArray &username,
                    const QByteArray &password) {
    QCOMPARE(describe(dec::measure_owner_setup_body(view(body))),
             setup_ok(password.size(), code.size()));
    Buffer pw(static_cast<std::size_t>(password.size()));
    Buffer cd(static_cast<std::size_t>(code.size()));
    std::string name = kUnchanged;
    QVERIFY(dec::decode_owner_setup_body(view(body), pw.span(), cd.span(), name));
    QCOMPARE(pw.written(), password);
    QVERIFY(pw.guard_intact());
    QCOMPARE(cd.written(), code);
    QVERIFY(cd.guard_intact());
    QCOMPARE(QByteArray::fromStdString(name), username);
}
void setup_refused(const QByteArray &body, const QByteArray &cause, qsizetype password,
                   qsizetype code) {
    QCOMPARE(describe(dec::measure_owner_setup_body(view(body))), cause);
    Buffer pw(static_cast<std::size_t>(password));
    Buffer cd(static_cast<std::size_t>(code));
    std::string name = kUnchanged;
    QVERIFY(!dec::decode_owner_setup_body(view(body), pw.span(), cd.span(), name));
    QVERIFY(pw.untouched());
    QVERIFY(cd.untouched());
    QCOMPARE(name, kUnchanged);
}

// Columns of a login refusal sweep row: the body with one invalid property, the exact cause,
// and the otherwise identical valid body with its decoded password and username.
void login_sweep_columns() {
    QTest::addColumn<QByteArray>("bad");
    QTest::addColumn<QByteArray>("cause");
    QTest::addColumn<QByteArray>("good");
    QTest::addColumn<QByteArray>("good_password");
    QTest::addColumn<QByteArray>("good_username");
}
void login_sweep_row(const char *tag, const QByteArray &bad, const char *cause,
                     const QByteArray &good, const QByteArray &password,
                     const QByteArray &username) {
    QTest::newRow(tag) << bad << QByteArray(cause) << good << password << username;
}
void run_login_sweep() {
    QFETCH(QByteArray, bad);
    QFETCH(QByteArray, cause);
    QFETCH(QByteArray, good);
    QFETCH(QByteArray, good_password);
    QFETCH(QByteArray, good_username);
    login_refused(bad, cause, good_password.size());
    if (QTest::currentTestFailed())
        return;
    login_accepted(good, good_password, false, good_username);
}
void setup_sweep_columns() {
    QTest::addColumn<QByteArray>("bad");
    QTest::addColumn<QByteArray>("cause");
    QTest::addColumn<QByteArray>("good");
    QTest::addColumn<QByteArray>("good_code");
    QTest::addColumn<QByteArray>("good_username");
    QTest::addColumn<QByteArray>("good_password");
}
void setup_sweep_row(const char *tag, const QByteArray &bad, const char *cause,
                     const QByteArray &good, const QByteArray &code, const QByteArray &username,
                     const QByteArray &password) {
    QTest::newRow(tag) << bad << QByteArray(cause) << good << code << username << password;
}
void run_setup_sweep() {
    QFETCH(QByteArray, bad);
    QFETCH(QByteArray, cause);
    QFETCH(QByteArray, good);
    QFETCH(QByteArray, good_code);
    QFETCH(QByteArray, good_username);
    QFETCH(QByteArray, good_password);
    setup_refused(bad, cause, good_password.size(), good_code.size());
    if (QTest::currentTestFailed())
        return;
    setup_accepted(good, good_code, good_username, good_password);
}
} // namespace

class AuthBodyDecoderTests : public QObject {
    Q_OBJECT

  private slots:
    // DA01 (LG l.51-54, L01): the minimal login body.
    void da01_minimal_login() { login_accepted(login(user(), pw8()), pw8(), false, user()); }

    // DA02 (LG l.55): `remember: false` in every member order gives DA01's result.
    void da02_remember_false_any_order_data() {
        QTest::addColumn<QByteArray>("body");
        const Member u{"username", str(user())}, p{"password", str(pw8())}, r{"remember", "false"};
        QTest::newRow("u,p,r") << obj({u, p, r});
        QTest::newRow("u,r,p") << obj({u, r, p});
        QTest::newRow("p,u,r") << obj({p, u, r});
        QTest::newRow("p,r,u") << obj({p, r, u});
        QTest::newRow("r,u,p") << obj({r, u, p});
        QTest::newRow("r,p,u") << obj({r, p, u});
    }
    void da02_remember_false_any_order() {
        QFETCH(QByteArray, body);
        login_accepted(body, pw8(), false, user());
    }

    // DA03 (LG l.55, L10): `remember: true` passes the decoder and is reported to the route.
    void da03_remember_true() {
        const auto body =
            obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", "true"}});
        login_accepted(body, pw8(), true, user());
    }

    // DA04 (LG l.140, L08): a missing required member.
    void da04_missing_member_data() {
        login_sweep_columns();
        const auto good = login(user(), pw8());
        login_sweep_row("missing password", obj({{"username", str(user())}}), "invalid_primitive",
                        good, pw8(), user());
        login_sweep_row("missing username", obj({{"password", str(pw8())}}), "invalid_primitive",
                        good, pw8(), user());
    }
    void da04_missing_member() { run_login_sweep(); }

    // DA05 (LG l.140, L09): an extra member.
    void da05_extra_member_data() {
        login_sweep_columns();
        login_sweep_row(
            "extra trusted",
            obj({{"username", str(user())}, {"password", str(pw8())}, {"trusted", "true"}}),
            "invalid_primitive", login(user(), pw8()), pw8(), user());
    }
    void da05_extra_member() { run_login_sweep(); }

    // DA06 (LG l.140, L12): a wrong body type or a wrong member type.
    void da06_wrong_type_data() {
        login_sweep_columns();
        const auto good = login(user(), pw8());
        login_sweep_row("numeric username", obj({{"username", "1"}, {"password", str(pw8())}}),
                        "invalid_primitive", good, pw8(), user());
        login_sweep_row("null password", obj({{"username", str(user())}, {"password", "null"}}),
                        "invalid_primitive", good, pw8(), user());
        login_sweep_row("object password", obj({{"username", str(user())}, {"password", "{}"}}),
                        "invalid_primitive", good, pw8(), user());
        login_sweep_row(
            "string remember",
            obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", str("false")}}),
            "invalid_primitive",
            obj({{"username", str(user())}, {"password", str(pw8())}, {"remember", "false"}}),
            pw8(), user());
        login_sweep_row("array body", '[' + str(user()) + ',' + str(pw8()) + ']',
                        "invalid_primitive", good, pw8(), user());
        login_sweep_row("empty array body", "[]", "invalid_primitive", good, pw8(), user());
        login_sweep_row("string body", str("x"), "invalid_primitive", good, pw8(), user());
    }
    void da06_wrong_type() { run_login_sweep(); }

    // DA07 (LG l.139, L11): a duplicate decoded key, plain or through an escape.
    void da07_duplicate_key_data() {
        login_sweep_columns();
        const auto good = login(user(), pw8());
        login_sweep_row(
            "duplicate password",
            obj({{"username", str(user())}, {"password", str(pw8())}, {"password", str(pw8())}}),
            "invalid_json", good, pw8(), user());
        login_sweep_row("escaped duplicate password",
                        obj({{"username", str(user())},
                             {"password", str(pw8())},
                             {R"(p\u0061ssword)", str(pw8())}}),
                        "invalid_json", good, pw8(), user());
        login_sweep_row("escaped duplicate username",
                        obj({{"username", str(user())},
                             {R"(\u0075sername)", str(user())},
                             {"password", str(pw8())}}),
                        "invalid_json", good, pw8(), user());
    }
    void da07_duplicate_key() { run_login_sweep(); }

    // DA08 (LG l.139): a trailing value or a truncated object.
    void da08_trailing_or_truncated_data() {
        login_sweep_columns();
        const auto good = login(user(), pw8());
        login_sweep_row("trailing object", good + "{}", "invalid_json", good, pw8(), user());
        login_sweep_row("trailing number", good + " 1", "invalid_json", good, pw8(), user());
        login_sweep_row("missing closing brace", good.left(good.size() - 1), "invalid_json", good,
                        pw8(), user());
        login_sweep_row("cut inside the password", good.left(good.size() - 4), "invalid_json", good,
                        pw8(), user());
    }
    void da08_trailing_or_truncated() { run_login_sweep(); }

    // DA09 (LG l.138, L17): invalid UTF-8, a BOM, or a lone surrogate escape.
    void da09_invalid_encoding_data() {
        login_sweep_columns();
        const auto good = login(user(), pw8());
        login_sweep_row("raw 0xFF in password",
                        login(user(), QByteArray("aaaa") + '\xFF' + QByteArray("aaa")),
                        "invalid_encoding", good, pw8(), user());
        login_sweep_row("overlong C0 AF in password",
                        login(user(), QByteArray("aaa") + "\xC0\xAF" + QByteArray("aaa")),
                        "invalid_encoding", good, pw8(), user());
        login_sweep_row("raw UTF-8 surrogate ED A0 80",
                        login(user(), QByteArray("aaaaa") + "\xED\xA0\x80"), "invalid_encoding",
                        good, pw8(), user());
        login_sweep_row("cut UTF-8 sequence", login(user(), QByteArray("aaaaaaa") + '\xC3'),
                        "invalid_encoding", good, pw8(), user());
        login_sweep_row("BOM prefix", QByteArray("\xEF\xBB\xBF") + good, "invalid_encoding", good,
                        pw8(), user());
        login_sweep_row("lone high surrogate escape", login(user(), R"(aaaaaaa\ud800)"),
                        "invalid_encoding", good, pw8(), user());
        login_sweep_row("lone low surrogate escape", login(user(), R"(aaaaaaa\udc00)"),
                        "invalid_encoding", good, pw8(), user());
        login_sweep_row("high surrogate then non-surrogate", login(user(), R"(aaaaaa\ud800\u0041)"),
                        "invalid_encoding", good, pw8(), user());
    }
    void da09_invalid_encoding() { run_login_sweep(); }

    // DA10 (LG l.57-59, L13, l.180; OS l.215 S19a): a 1024-byte password, raw or escaped.
    void da10_password_1024_bytes_data() {
        QTest::addColumn<QByteArray>("token_content");
        QTest::newRow("512 raw e-acute") << e_acute().repeated(512);
        QTest::newRow("512 escaped e-acute (3074-byte token)") << esc(R"(\u00e9)", 512);
    }
    void da10_password_1024_bytes() {
        QFETCH(QByteArray, token_content);
        QVERIFY(str(token_content).size() <= 3074);
        login_accepted(login(user(), token_content), e_acute().repeated(512), false, user());
    }

    // DA11 (LG l.58-60, l.134, L14; OS l.98-105, l.215 S19b): the password's first excess.
    void da11_password_over_limit_data() {
        login_sweep_columns();
        login_sweep_row("1025 bytes", login(user(), QByteArray(1025, 'a')), "resource_limit",
                        login(user(), QByteArray(1024, 'a')), QByteArray(1024, 'a'), user());
        login_sweep_row("512 e-acute and one byte", login(user(), e_acute().repeated(512) + 'a'),
                        "resource_limit", login(user(), e_acute().repeated(512)),
                        e_acute().repeated(512), user());
        // 512 x \u0001 is a 3074-byte token of 512 decoded bytes; one more raw byte makes 3075.
        login_sweep_row("3075-byte token", login(user(), esc(R"(\u0001)", 512) + 'a'),
                        "resource_limit", login(user(), esc(R"(\u0001)", 512)),
                        QByteArray(512, '\x01'), user());
        login_sweep_row("1024 escaped U+0001", login(user(), esc(R"(\u0001)", 1024)),
                        "resource_limit", login(user(), esc(R"(\u0001)", 512)),
                        QByteArray(512, '\x01'), user());
    }
    void da11_password_over_limit() { run_login_sweep(); }

    // DA12 (LG l.53, l.60, l.180, L15-L16): the username's decoded and quoted bounds.
    void da12_username_bounds_data() {
        login_sweep_columns();
        login_sweep_row("513 ASCII bytes", login(QByteArray(513, 's'), pw8()), "resource_limit",
                        login(QByteArray(512, 's'), pw8()), pw8(), QByteArray(512, 's'));
        login_sweep_row("513 bytes in 257 characters", login(e_acute().repeated(256) + 's', pw8()),
                        "resource_limit", login(e_acute().repeated(256), pw8()), pw8(),
                        e_acute().repeated(256));
        // 170 x \u0001 is 1020 raw bytes: with two more bytes and the quotes 1024, with three 1025.
        login_sweep_row("1025-byte quoted token", login(esc(R"(\u0001)", 170) + "sss", pw8()),
                        "resource_limit", login(esc(R"(\u0001)", 170) + "ss", pw8()), pw8(),
                        QByteArray(170, '\x01') + "ss");
    }
    void da12_username_bounds() { run_login_sweep(); }

    // DA13 (LG l.57, l.134; RH l.219): the 4096-byte body bound.
    void da13_body_over_4096() {
        const auto base = login(user(), pw8());
        const auto bad = pad_to(base, 4097);
        const auto good = pad_to(base, 4096);
        QCOMPARE(bad.size(), qsizetype{4097});
        QCOMPARE(good.size(), qsizetype{4096});
        login_refused(bad, "resource_limit", pw8().size());
        if (QTest::currentTestFailed())
            return;
        login_accepted(good, pw8(), false, user());
    }

    // DA14 (LG l.54): pass 2 writes the decoded bytes exactly, no trim or normalisation.
    void da14_escapes_decoded_exactly_data() {
        QTest::addColumn<QByteArray>("token_content");
        QTest::addColumn<QByteArray>("decoded");
        QTest::newRow("newline") << QByteArray(R"(a\nb)") << QByteArray("a\nb");
        QTest::newRow("quote, backslash, slash") << QByteArray(R"(\"\\\/)") << QByteArray("\"\\/");
        QTest::newRow("b f r t") << QByteArray(R"(\b\f\r\t)") << QByteArray("\b\f\r\t");
        QTest::newRow("lower-case u escape") << QByteArray(R"(\u00e9)") << e_acute();
        QTest::newRow("upper-case u escape") << QByteArray(R"(\u00E9)") << e_acute();
        QTest::newRow("three-byte escape") << QByteArray(R"(\u20ac)") << QByteArray("\xE2\x82\xAC");
        QTest::newRow("surrogate pair")
            << QByteArray(R"(\ud83d\ude00)") << QByteArray("\xF0\x9F\x98\x80");
        QTest::newRow("NUL escape") << QByteArray(R"(\u0000)") << QByteArray(1, '\0');
        QTest::newRow("raw e-acute") << e_acute() << e_acute();
        QTest::newRow("outer spaces kept") << QByteArray("  a  ") << QByteArray("  a  ");
        QTest::newRow("decomposed form kept")
            << QByteArray(R"(e\u0301)") << QByteArray("e\xCC\x81");
    }
    void da14_escapes_decoded_exactly() {
        QFETCH(QByteArray, token_content);
        QFETCH(QByteArray, decoded);
        login_accepted(login(user(), token_content), decoded, false, user());
    }

    // DA15 (LG l.65): empty strings pass; the password length is 0.
    void da15_empty_strings() { login_accepted(login("", ""), "", false, ""); }

    // DA16 (RB2 l.141-144): pass 2 with a span of the wrong size refuses and writes nothing.
    void da16_wrong_span_size_data() {
        QTest::addColumn<int>("span");
        QTest::newRow("0 bytes") << 0;
        QTest::newRow("7 bytes") << 7;
        QTest::newRow("9 bytes") << 9;
    }
    void da16_wrong_span_size() {
        QFETCH(int, span);
        const auto body = login(user(), pw8());
        Buffer out(static_cast<std::size_t>(span));
        std::string selection = kUnchanged;
        QVERIFY(!dec::decode_login_body(view(body), out.span(), selection));
        QVERIFY(out.untouched());
        QCOMPARE(selection, kUnchanged);
        login_accepted(body, pw8(), false, user());
    }

    // DA17 (RB2 l.128-130): pass 2 on a body that pass 1 refused refuses and writes nothing,
    // even with a span of the password's size.
    void da17_decode_after_refusal_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("duplicate password")
            << obj({{"username", str(user())}, {"password", str(pw8())}, {"password", str(pw8())}});
        QTest::newRow("missing username") << obj({{"password", str(pw8())}});
        QTest::newRow("extra member")
            << obj({{"username", str(user())}, {"password", str(pw8())}, {"trusted", "true"}});
        QTest::newRow("trailing value") << login(user(), pw8()) + "{}";
        QTest::newRow("trailing invalid UTF-8") << login(user(), pw8()) + " \xFF";
    }
    void da17_decode_after_refusal() {
        QFETCH(QByteArray, body);
        QVERIFY(std::holds_alternative<dec::BodyCause>(dec::measure_login_body(view(body))));
        Buffer out(pw8().size());
        std::string selection = kUnchanged;
        QVERIFY(!dec::decode_login_body(view(body), out.span(), selection));
        QVERIFY(out.untouched());
        QCOMPARE(selection, kUnchanged);
        login_accepted(login(user(), pw8()), pw8(), false, user());
    }

    // DA18 (RB2 l.141-142): pass 2 allocates nothing for the secret. The username's capacity
    // is reserved first, so the whole call is expected to allocate nothing.
    void da18_no_allocation_in_pass_2_data() {
        QTest::addColumn<QByteArray>("password");
        QTest::newRow("8 bytes") << pw8();
        QTest::newRow("1024 bytes") << e_acute().repeated(512);
    }
    void da18_no_allocation_in_pass_2() {
        QFETCH(QByteArray, password);
        const auto body = login(user(), password);
        Buffer out(static_cast<std::size_t>(password.size()));
        std::string selection;
        selection.reserve(1024);
        g_allocations.store(0);
        g_counting.store(true);
        const bool ok = dec::decode_login_body(view(body), out.span(), selection);
        g_counting.store(false);
        QVERIFY(ok);
        QCOMPARE(out.written(), password);
        QCOMPARE(g_allocations.load(), std::size_t{0});
    }

    // DA19 (LG l.53, L07): the selection is the original username; folding is the directory's.
    void da19_selection_not_folded() {
        login_accepted(login("Streamer", pw8()), pw8(), false, "Streamer");
    }

    // DA20 (LG l.48-49, l.139-140): the logout body is exactly the empty object.
    void da20_logout_body_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("empty object") << QByteArray("{}") << QByteArray("accepted");
        QTest::newRow("one member") << obj({{"a", "1"}}) << QByteArray("invalid_primitive");
        QTest::newRow("empty array") << QByteArray("[]") << QByteArray("invalid_primitive");
        QTest::newRow("empty body") << QByteArray() << QByteArray("invalid_json");
    }
    void da20_logout_body() {
        QFETCH(QByteArray, body);
        QFETCH(QByteArray, expected);
        QCOMPARE(describe(dec::check_logout_body(view(body))), expected);
        QCOMPARE(describe(dec::check_logout_body(view(QByteArray("{}")))), QByteArray("accepted"));
    }

    // DS01 (OS §2, S01, l.217): the S01 body (87 bytes).
    void ds01_minimal_owner_setup() {
        const auto body = setup(code26(), user(), pw8());
        QCOMPARE(body.size(), qsizetype{87});
        setup_accepted(body, code26(), user(), pw8());
    }

    // DS02 (OS l.62-64, S03): a missing or extra member.
    void ds02_missing_or_extra_member_data() {
        setup_sweep_columns();
        const auto good = setup(code26(), user(), pw8());
        const Member c{"setup_code", str(code26())}, u{"username", str(user())},
            p{"password", str(pw8())};
        setup_sweep_row("missing password", obj({c, u}), "invalid_primitive", good, code26(),
                        user(), pw8());
        setup_sweep_row("missing username", obj({c, p}), "invalid_primitive", good, code26(),
                        user(), pw8());
        setup_sweep_row("missing setup_code", obj({u, p}), "invalid_primitive", good, code26(),
                        user(), pw8());
        setup_sweep_row("extra trusted", obj({c, u, p, {"trusted", "true"}}), "invalid_primitive",
                        good, code26(), user(), pw8());
        setup_sweep_row("extra remember", obj({c, u, p, {"remember", "false"}}),
                        "invalid_primitive", good, code26(), user(), pw8());
    }
    void ds02_missing_or_extra_member() { run_setup_sweep(); }

    // DS03 (OS l.165, S04): a duplicate decoded key.
    void ds03_duplicate_key_data() {
        setup_sweep_columns();
        const auto good = setup(code26(), user(), pw8());
        const Member c{"setup_code", str(code26())}, u{"username", str(user())},
            p{"password", str(pw8())};
        setup_sweep_row("duplicate setup_code", obj({c, u, p, c}), "invalid_json", good, code26(),
                        user(), pw8());
        setup_sweep_row("escaped duplicate password",
                        obj({c, u, p, {R"(p\u0061ssword)", str(pw8())}}), "invalid_json", good,
                        code26(), user(), pw8());
    }
    void ds03_duplicate_key() { run_setup_sweep(); }

    // DS04 (RB2 l.177; OS l.88, S08): a code over 256 decoded bytes.
    void ds04_code_over_256_data() {
        setup_sweep_columns();
        setup_sweep_row("257-byte code", setup(QByteArray(257, '0'), user(), pw8()),
                        "resource_limit", setup(QByteArray(256, '0'), user(), pw8()),
                        QByteArray(256, '0'), user(), pw8());
    }
    void ds04_code_over_256() { run_setup_sweep(); }

    // DS05 (1266.1 Q5; OS l.223-224): an empty code passes the decoder with length 0.
    void ds05_empty_code() { setup_accepted(setup("", user(), pw8()), "", user(), pw8()); }

    // DS06 (OS l.164-166, S05): a non-string member, or invalid UTF-8.
    void ds06_wrong_type_or_encoding_data() {
        setup_sweep_columns();
        const auto good = setup(code26(), user(), pw8());
        const Member c{"setup_code", str(code26())}, u{"username", str(user())},
            p{"password", str(pw8())};
        setup_sweep_row("numeric setup_code", obj({{"setup_code", "12345"}, u, p}),
                        "invalid_primitive", good, code26(), user(), pw8());
        setup_sweep_row("null username", obj({c, {"username", "null"}, p}), "invalid_primitive",
                        good, code26(), user(), pw8());
        setup_sweep_row("array password", obj({c, u, {"password", "[]"}}), "invalid_primitive",
                        good, code26(), user(), pw8());
        setup_sweep_row("object password", obj({c, u, {"password", "{}"}}), "invalid_primitive",
                        good, code26(), user(), pw8());
        setup_sweep_row("invalid UTF-8 username",
                        setup(code26(), QByteArray("stream") + '\xFF' + QByteArray("r"), pw8()),
                        "invalid_encoding", good, code26(), user(), pw8());
    }
    void ds06_wrong_type_or_encoding() { run_setup_sweep(); }

    // DS07 (E1: OS l.66-70, l.80-100): every member at its decoded and quoted limit, and +1.
    void ds07_member_bounds_data() {
        setup_sweep_columns();
        const auto u1 = esc(R"(\u0001)", 170); // 1020 raw bytes, 170 decoded
        setup_sweep_row("setup_code 257 decoded", setup(QByteArray(257, 'c'), user(), pw8()),
                        "resource_limit", setup(QByteArray(256, 'c'), user(), pw8()),
                        QByteArray(256, 'c'), user(), pw8());
        setup_sweep_row("setup_code 1025 quoted", setup(u1 + "ccc", user(), pw8()),
                        "resource_limit", setup(u1 + "cc", user(), pw8()),
                        QByteArray(170, '\x01') + "cc", user(), pw8());
        setup_sweep_row("username 513 decoded", setup(code26(), QByteArray(513, 's'), pw8()),
                        "resource_limit", setup(code26(), QByteArray(512, 's'), pw8()), code26(),
                        QByteArray(512, 's'), pw8());
        setup_sweep_row("username 1025 quoted", setup(code26(), u1 + "sss", pw8()),
                        "resource_limit", setup(code26(), u1 + "ss", pw8()), code26(),
                        QByteArray(170, '\x01') + "ss", pw8());
        setup_sweep_row("password 1025 decoded", setup(code26(), user(), QByteArray(1025, 'a')),
                        "resource_limit", setup(code26(), user(), QByteArray(1024, 'a')), code26(),
                        user(), QByteArray(1024, 'a'));
        setup_sweep_row("password 3075 quoted",
                        setup(code26(), user(), esc(R"(\u0001)", 512) + 'a'), "resource_limit",
                        setup(code26(), user(), esc(R"(\u0001)", 512)), code26(), user(),
                        QByteArray(512, '\x01'));
    }
    void ds07_member_bounds() { run_setup_sweep(); }
};

QTEST_APPLESS_MAIN(AuthBodyDecoderTests)
#include "decoder_tests.moc"
