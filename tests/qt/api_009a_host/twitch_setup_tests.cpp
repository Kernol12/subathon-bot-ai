// SPDX-License-Identifier: GPL-3.0-or-later
// #1573 rows 14-19, 25-27 and 29 (http-api-twitch-setup-v1): the two Twitch setup routes over the
// real Host, writer and authorization thread with the scripted Twitch of #978. That suite's rig is
// shared by include. Its four hooks are defined here, and its main() starts the H rows below.
// H20 to H24 and H32 to H40 are the start and the completion of the link (#1657). H41 to H54 are
// the StreamElements token (#1652, http-api-streamelements-setup-v1). H55 to H62 are commands
// whose write is refused or whose outcome is unknown (#1694, http-api-v1 §5). H63 to H75 are the
// audit rows of the StreamElements token (#1688). H76 to H90 are the callback address that the
// server makes itself, and the services that then take part in the event (#1844). H91 to H106 are
// the check of a StreamElements token without saving it (#1817). H107 to H119 save the token
// together with the channel that the owner confirmed. H86 and H120 to H132 are a Twitch link that
// joins the running event (#1924). H137 to H141 are the end and the return of a Twitch link while
// StreamElements goes on (#1936), as H87 and H127 are now.
#include "provider_status_tests.cpp"

#include "program/deployment.hpp"
#include "program/writer_profile.hpp"
#include <QScopeGuard>
#include <QSemaphore>

QByteArray read978(QString path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "fixture");
    return input.readAll();
}
QJsonObject example978(QString name) {
    return QJsonDocument::fromJson(read978(SETUP_EXAMPLES "/" + name + ".json")).object();
}
// As in the provider status rows, and with the setup ports of the consoles under test.
// Set to false before a rig is made, it leaves the StreamElements channel ID out.
bool channel978 = true;
const char *hint978 = "room-1"; // that ID
// Once true, the next staged save also leaves a row whose deferred key refuses the COMMIT.
bool orphan978 = false;
// Set before a rig is made (#1844): the program is launched with a protected deployment record.
bool launch978 = false;
bool gifts978 = false; // the rule also gives its minute for a bundle of three gifts (#1924)
// The check's own socket, clock and alarm (#1817), apart from the live lanes. One process has one
// rig, so one is enough. `sent` keeps every command of every check.
struct Checking {
    std::vector<ws978::Command> sent;
    std::function<void(ws978::Event)> sink;
    std::function<void()> wake;
    std::optional<std::int64_t> at; // of the armed wake
    std::int64_t now = 0;
    int alive = 0;         // sockets that exist
    std::int64_t slow = 0; // milliseconds that pass during each command
    struct Port final : ws978::Port {
        Checking &to;
        explicit Port(Checking &c) : to(c) { ++to.alive; }
        ~Port() override { --to.alive; }
        void execute(const ws978::Command &command) override {
            to.sent.push_back(command);
            to.now += to.slow;
        }
    };
    template <class T> int count() const {
        return int(std::ranges::count_if(
            sent, [](const auto &c) { return std::holds_alternative<T>(c); }));
    }
    template <class T> const T *last() const {
        return sent.empty() ? nullptr : std::get_if<T>(&sent.back());
    }
    std::uint64_t id = 0; // of the last Open that `opened` saw
    void event(ws978::Event e) {
        const auto to = sink;
        to(std::move(e));
    }
    void text(std::string frame) { event(ws978::Text{id, std::move(frame)}); }
    // The one attempt to connect, which then succeeds.
    bool opened() {
        const auto *open = last<ws978::Open>();
        if (!open || open->url != "wss://astro.streamelements.com/")
            return false;
        id = open->id;
        event(ws978::Opened{id});
        return true;
    }
    std::string subscribed(const std::string &token) {
        return opened() ? welcomed(token) : std::string();
    }
    // Gives the nonce of the exact subscription after the welcome. It names no channel.
    std::string welcomed(const std::string &token) {
        const auto sends = count<ws978::Send>();
        text(R"({"type":"welcome"})");
        const auto *send = last<ws978::Send>();
        if (!send || send->id != id || count<ws978::Send>() != sends + 1)
            return {};
        const auto request =
            QJsonDocument::fromJson(QByteArray::fromStdString(send->text)).object();
        const auto nonce = request["nonce"].toString();
        const QJsonObject data{{"topic", "channel.tips"},
                               {"token", QString::fromStdString(token)},
                               {"token_type", "jwt"}};
        return request == QJsonObject{{"type", "subscribe"}, {"nonce", nonce}, {"data", data}}
                   ? nonce.toStdString()
                   : std::string();
    }
    void advance(std::int64_t to) {
        now = to;
        const auto call = wake;
        call();
    }
} checking;
// The owner's session of the last Twitch command (#1924).
std::optional<twitch::SessionBinding> owner978;
// While true, the drain of the rig stops the consoles first, as main.cpp does.
bool drain978 = false;
pg::Launch parsed978(AssemblyRig &r, const QByteArray &authority = "timer.example") {
    return std::get<pg::Launch>(
        pg::split_launch(r.launchArgs() << "--deployment" << r.record(1, authority)));
}
void open978(AssemblyRig &r, p::Reader reader, bool twitch) {
    auto config = read978(API_009A_SAMPLE);
    if (twitch)
        config.replace(
            "\"providers\": {",
            R"("providers": {"twitch":{"installation_callback_url":"https://example.test/privatecb"},)");
    if (channel978)
        config.replace("\"settlement_policy\"",
                       QByteArray(R"("channel_id":")") + hint978 + R"(","settlement_policy")");
    if (tips978) {
        const auto from = config.indexOf("\"triggers\""), to = config.indexOf("\"actions\"");
        config.replace(from, to - from, R"("triggers":[{"kind":"payment_received","condition":[
{"money":{"field":"source_amount","op":"at_least","amount":"4.20","currency":"EUR"}}]}],)");
    }
    if (gifts978)
        config.replace("\"triggers\": [", R"("triggers": [{"kind":"gift_bundle","condition":[
{"count":{"field":"gift_count","op":"equal","value":3}}]},)");
    r.config = config;
    r.writeOnce(r.file, config);
    auto d = r.deployment(true);
    d.providers = std::move(reader);
    // The consoles are made after the program and are replaced by a restart.
    auto &made = static_cast<Consoles &>(r).consoles;
    d.twitch.read = [&made](const auto &who) {
        return made ? made->setup().read(who) : std::nullopt;
    };
    d.twitch.enter = [&made](auto who, auto pair) {
        owner978 = who;
        return made->setup().enter(std::move(who), std::move(pair));
    };
    using Entry = pg::streamelements_setup::Entry;
    d.streamelements.read = [&made] { return made ? made->token_setup().read() : std::nullopt; };
    d.streamelements.stage = [&made](const auto &session, auto &&...rest) {
        const auto out =
            made ? made->token_setup().stage(session, std::forward<decltype(rest)>(rest)...)
                 : Entry::unavailable;
        if (out == Entry::staged && std::exchange(orphan978, false))
            (void)session.execute({"INSERT INTO main.subathon_scene_revisions "
                                   "VALUES(X'49',X'53',X'52',X'44',NULL,X'43')",
                                   {}});
        return out;
    };
    d.streamelements.stored = [&made] { made->token_setup().stored(); };
    d.check_io = {[](auto sink) {
                      checking.sink = std::move(sink);
                      return std::make_unique<Checking::Port>(checking);
                  },
                  [] { return checking.now; },
                  [](auto at, auto wake) {
                      checking.at = at;
                      checking.wake = std::move(wake);
                  },
                  [&made] { return made && made->status().state == pg::IntakeState::admitted; }};
    r.program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(r), r.entropy,
                                              static_cast<sd::LiveScheduler &>(r));
    const auto launch = launch978 ? std::optional(parsed978(r)) : std::nullopt;
    r.program->start(
        launch ? launch->arguments : r.launchArgs(), pg::production_profile.writer,
        [&r, &launch, &d, &made](const pg::Program::Bound &bound, auto proceed) {
            r.writer = &bound.writer;
            if (launch)
                d.twitch_callback = static_cast<Consoles &>(r).callback_address =
                    pg::bind_deployment(bound, *launch)->twitch_callback;
            r.serving = std::make_unique<pg::Serving>(std::move(d));
            auto active = bound;
            active.drain = [&made, drain = bound.drain](auto drained) {
                if (!drain978)
                    return drain(std::move(drained));
                made->stop([drain, drained] { drain(drained); });
            };
            r.serving->start(active, [&r, proceed](Serve s, std::string reason) {
                r.served.emplace(s, std::move(reason));
                proceed(s == Serve::serving);
            });
        },
        [&r](auto s) { r.startup = std::move(s); });
    require(QTest::qWaitFor([&] { return r.startup.has_value(); }, 60000) && r.ready() && r.owner(),
            "owner with a configured callback");
}

namespace {
namespace setup1573 = pg::twitch_setup;
namespace se1652 = pg::streamelements_setup;
constexpr auto se_state_path = "/api/v1/providers/streamelements/setup"sv,
               se_enter_path = "/api/v1/providers/streamelements/token"sv,
               check_path = "/api/v1/providers/streamelements/token/check"sv;
const std::string sample_token = "sample-token";
constexpr auto state_path = "/api/v1/providers/twitch/setup"sv,
               enter_path = "/api/v1/providers/twitch/application"sv,
               begin_path = "/api/v1/providers/twitch/link/start"sv,
               complete_path = "/api/v1/providers/twitch/link/complete"sv;
// The callback address in use, and the one that the server makes for https://timer.example.
std::string callback = "https://example.test/privatecb";
const std::string made = "https://timer.example/twitch";
const auto conflict = failure("HTTP/1.1 409 Conflict", "conflict");
const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
const auto sign_in_again =
    failure("HTTP/1.1 403 Forbidden", "not_authorized", "X-Subathon-Reauthenticate: 1\r\n");
const auto broken_json = failure("HTTP/1.1 400 Bad Request", "invalid_json");
const QJsonObject no_link{{"state", "none"}, {"reason", {}}, {"login", {}}};

QJsonObject command(const char *state, QJsonValue refusal = {}, const char *kind = "application") {
    return {{"kind", kind}, {"state", state}, {"refusal", refusal}};
}
QJsonObject attempt(const char *state, const std::string &address = {}) {
    return {
        {"state", state},
        {"address", address.empty() ? QJsonValue() : QJsonValue(QString::fromStdString(address))}};
}
std::string body_of(QJsonObject fields) {
    return QJsonDocument(fields).toJson(QJsonDocument::Compact).toStdString();
}

struct FixedClock final : CurrentSessionClock {
    qint64 now;
    explicit FixedClock(qint64 at) : now(at) {}
    SessionClockResolution sample_current() override { return SessionClockSample{now}; }
};

// Gives the time once, as to the session check of a unit, and then has none.
struct OnceClock final : CurrentSessionClock {
    std::optional<SessionClockSample> now;
    explicit OnceClock(qint64 at) : now(SessionClockSample{at}) {}
    SessionClockResolution sample_current() override {
        if (const auto sample = std::exchange(now, {}))
            return *sample;
        return SessionSourceUnavailable{};
    }
};

// The rows of the StreamElements token in the security audit (#1688), and one that is expected:
// its category, its account (none for the console) and the readings around its command.
auto seRows(AssemblyRig &r) {
    return r.image("subathon_identity_security_audit WHERE category LIKE 'streamelements_token_%' "
                   "ORDER BY ordinal");
}
struct Entered {
    QString category;
    QVariant account;
    qint64 from, to;
};
const QString entered = "streamelements_token_entered", replaced = "streamelements_token_replaced";
// Compares every column of every row; empty if all are exact. It names a wrong column and never
// shows its value. All other rows were written before, or have the last ordinal.
QString seAudit(AssemblyRig &r, const std::vector<Entered> &expected) {
    const auto rows = seRows(r);
    if (rows.size() != qsizetype(expected.size()))
        return QString("%1 rows, expected %2").arg(rows.size()).arg(expected.size());
    auto ordinal = r.count("subathon_identity_security_audit WHERE ordinal<9223372036854775807 AND "
                           "category NOT LIKE 'streamelements_token_%'");
    static const QRegularExpression form("^[0-9a-f]{64}$");
    QSet<QByteArray> references;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        const auto &[category, account, from, to] = expected[std::size_t(i)];
        const auto reference = row.at(3).toByteArray();
        references.insert(reference);
        const bool good[]{row.at(0) == QByteArray("I"),
                          row.at(1) == ++ordinal,
                          row.at(2) == category,
                          references.size() == i + 1 && reference.size() == 64 &&
                              form.match(reference).hasMatch(),
                          account.isNull() ? row.at(4).isNull() : row.at(4) == account,
                          row.at(5) == QByteArray("streamelements"),
                          row.at(6).isNull(),
                          from <= row.at(7).toLongLong() && row.at(7).toLongLong() <= to};
        if (const auto wrong = std::ranges::find(good, false); wrong != std::end(good))
            return QString("row %1, column %2").arg(i + 1).arg(wrong - good);
    }
    return {};
}
// Compares the rows with those of an earlier read: every column of every row, in order; empty if
// all are the same. It names the first wrong column and never shows its value.
QString seKept(AssemblyRig &r, const QList<QVariantList> &before) {
    const auto rows = seRows(r);
    if (rows.size() != before.size())
        return QString("%1 rows, before %2").arg(rows.size()).arg(before.size());
    for (qsizetype i = 0; i < rows.size(); ++i)
        for (qsizetype c = 0; c < rows[i].size(); ++c) {
            const auto &now = rows[i][c], &old = before[i][c];
            // An empty value is not NULL, although their variants can compare equal.
            if (now.metaType() != old.metaType() || now.isNull() != old.isNull() || now != old)
                return QString("row %1, column %2 changed").arg(i + 1).arg(c);
        }
    return {};
}
qint64 utc_now() { return QDateTime::currentMSecsSinceEpoch(); }

// Holds one Twitch request until it is opened. Shared with the authorization thread.
struct Gate {
    std::atomic<bool> armed{};
    QSemaphore entered, leave;
};

// Lets the writer handle each queued call, and then keeps Qt inside that event until the worker
// stands. A write of something else only takes a second longer.
struct AfterWrite final : QObject {
    QSemaphore &stands;
    bool stood = false;
    explicit AfterWrite(QSemaphore &s) : stands(s) {}
    bool eventFilter(QObject *writer, QEvent *event) override {
        if (stood || event->type() != QEvent::MetaCall)
            return false;
        writer->event(event);
        stood = stands.tryAcquire(1, 1000);
        return true;
    }
};

// One loopback connection of a row that acts while a request is open.
struct Socket {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    Exchange got;
    qint64 ms = 0; // from the last write to the end of pump
    explicit Socket(std::uint16_t port) {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        require(fd >= 0 && !::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)),
                "FIXTURE: connect");
    }
    ~Socket() { ::close(fd); }
    Socket(const Socket &) = delete;
    Socket &operator=(const Socket &) = delete;
    void write(std::string_view text) {
        got = {};
        since.start();
        require(::send(fd, text.data(), text.size(), MSG_NOSIGNAL) == ssize_t(text.size()),
                "FIXTURE: send");
    }
    // Reads until the server closes or `size` bytes are here, at most 5 s after the write.
    // It passes one batch of events at a time and never sleeps.
    void pump(std::size_t size = std::size_t(-1)) {
        while (!got.closed && got.bytes.size() < size && since.elapsed() < 5000) {
            QCoreApplication::processEvents();
            std::array<char, 4096> buffer{};
            const auto n = ::recv(fd, buffer.data(), buffer.size(), MSG_DONTWAIT);
            if (n > 0)
                got.bytes.append(buffer.data(), std::size_t(n));
            else
                got.closed = n == 0 || errno == ECONNRESET;
        }
        ms = since.elapsed();
    }
    QString ending() {
        pump();
        return assembly::ending(got, ms);
    }

  private:
    QElapsedTimer since;
};

struct SetupRig : Consoles {
    using Endpoint = tt::Endpoint;
    const std::string first = std::string(20, 'x'), second = std::string(20, 'y');
    const std::string seA = std::string(24, 'j'), seB = std::string(24, 'k');
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
    std::vector<std::string> replies;
    const bool configured_callback;
    bool callback_once = true;

    explicit SetupRig(bool twitch = true)
        : Consoles(twitch), configured_callback(twitch || launch978) {
        script.http.on_exchange = [gate = gate, count = script.http.on_exchange](const auto &r) {
            count(r);
            if (gate->armed.exchange(false)) {
                gate->entered.release();
                gate->leave.acquire();
            }
        };
    }
    ~SetupRig() {
        gate->armed = false;
        open();
    }
    void open() { gate->leave.release(); }
    bool held() {
        return QTest::qWaitFor([&] { return gate->entered.tryAcquire(); }, 10000);
    }
    // Twitch accepts the next `times` pairs with this client ID.
    void answer(int times = 1, const std::string &client = "cid-A") {
        script.http.replies.clear();
        for (int i = 0; i < times; ++i) {
            script.http.reply(Endpoint::token, 200, R"({"access_token":"app-1"})");
            script.http.reply(
                Endpoint::validate, 200,
                R"({"client_id":")" + client +
                    R"(","login":null,"scopes":[],"user_id":null,"expires_in":5011271})");
        }
    }
    std::string ask(std::string_view text) {
        replies.push_back(wire(text).bytes);
        return replies.back();
    }
    // Every 200 state read names the callback address exactly once. It is kept without that member.
    std::string read(std::string_view lines) {
        const auto bytes = ask(request("GET", state_path, lines));
        const auto callback_member = R"("callback_address":")" + callback + '"';
        if (configured_callback && bytes.starts_with("HTTP/1.1 200 ")) {
            const auto at = bytes.find(callback_member);
            callback_once = callback_once && at != std::string::npos &&
                            bytes.find(callback_member, at + 1) == std::string::npos;
            if (at != std::string::npos)
                replies.back().erase(at, callback_member.size());
        }
        return bytes;
    }
    // The state read's body; empty unless it is an exact 200 reply.
    QJsonObject state(std::string_view who = {}) {
        const auto bytes = read(bearer(who.empty() ? token : who));
        const auto at = bytes.find("\r\n\r\n");
        const auto body = at == std::string::npos ? std::string() : bytes.substr(at + 4);
        if (bytes != ok_reply(body))
            return {};
        return QJsonDocument::fromJson(bytes_of(body)).object();
    }
    // The state once the last command is done.
    QJsonObject settled(std::string_view who = {}) {
        QJsonObject now;
        (void)QTest::qWaitFor(
            [&] {
                now = state(who);
                return now.isEmpty() || now["last_command"].toObject()["state"] == "done";
            },
            10000);
        return now;
    }
    QString revision(std::string_view who = {}) { return state(who)["revision"].toString(); }
    static QString next(const QString &revision) {
        return QString::number(revision.toULongLong() + 1);
    }
    std::string enter(const QString &revision, const std::string &secret,
                      const std::string &client = "cid-A", std::string_view who = {}) {
        return ask(post_json(enter_path,
                             body_of({{"expected_revision", revision},
                                      {"client_id", QString::fromStdString(client)},
                                      {"client_secret", QString::fromStdString(secret)}}),
                             bearer(who.empty() ? token : who)));
    }
    static std::string accepted(const QString &revision) {
        return ok_reply(R"({"revision":")" + revision.toStdString() + R"("})");
    }
    std::string start(const QString &revision, QJsonValue replace = false,
                      std::string_view who = {}) {
        return ask(post_json(
            begin_path, body_of({{"expected_revision", revision}, {"replace_account", replace}}),
            bearer(who.empty() ? token : who)));
    }
    std::string complete(const QString &revision, const std::string &address,
                         std::string_view who = {}) {
        return ask(post_json(complete_path,
                             body_of({{"expected_revision", revision},
                                      {"address", QString::fromStdString(address)}}),
                             bearer(who.empty() ? token : who)));
    }
    // Starts the link and gives Twitch's address as the same session reads it, else nothing.
    std::string started(bool replace = false, std::string_view who = {}) {
        const auto before = revision(who);
        if (before.isEmpty() || start(before, replace, who) != accepted(next(before)))
            return {};
        const auto shown = settled(who);
        return shown["last_command"] == command("done", {}, "start") &&
                       shown["attempt"].toObject()["state"] == "waiting"
                   ? shown["attempt"].toObject()["address"].toString().toStdString()
                   : std::string();
    }
    // The result of a completion that must be accepted; "" stands for success.
    QString completed(const std::string &address, std::string_view who = {}) {
        const auto before = revision(who);
        if (before.isEmpty() || complete(before, address, who) != accepted(next(before)))
            return "not accepted";
        const auto last = settled(who)["last_command"].toObject();
        if (last == command("done", {}, "complete"))
            return "";
        const auto refusal = last["refusal"].toString();
        return !refusal.isEmpty() && last == command("done", refusal, "complete") ? refusal
                                                                                  : "no result";
    }
    // Takes Twitch's address out of the replies from `from` on, but only out of a 200 state read
    // whose attempt waits. Gives the number of these reads.
    int hide(const std::string &address, std::size_t from = 0) {
        const auto member = "\"address\":\"" + address + '"';
        const auto waiting = "\"attempt\":{" + member + ",\"state\":\"waiting\"}";
        int count = 0;
        for (; from < replies.size(); ++from) {
            auto &reply = replies[from];
            const auto at = reply.find(waiting);
            if (!reply.starts_with("HTTP/1.1 200 ") || at == std::string::npos)
                continue;
            reply.erase(reply.find(member, at), member.size());
            ++count;
        }
        return count;
    }
    // Where Twitch sends the browser after `address`.
    static std::string pasted(const std::string &address, const std::string &rest = {}) {
        const QUrlQuery query(QUrl(QString::fromStdString(address)));
        return callback + "?code=" + std::string(12, 'q') +
               "&state=" + query.queryItemValue("state").toStdString() + rest;
    }
    // Twitch accepts the next link, for the account `id` with this login.
    void link(const std::string &id, const std::string &login) {
        script.http.replies.clear();
        tt::link_ok(script, id, R"(["bits:read","channel:read:subscriptions"])", login);
    }
    int exchanges() { return script.http.count(Endpoint::token); }
    // Every redirect address, decoded: of Twitch's address, and of the requests with a code.
    static std::vector<std::string> redirects(const tt::Params &sent) {
        std::vector<std::string> out;
        for (const auto &[name, value] : sent)
            if (name == "redirect_uri")
                out.push_back(value);
        return out;
    }
    std::vector<std::vector<std::string>> exchanged() {
        std::vector<std::vector<std::string>> out;
        for (const auto &sent : script.http.seen)
            if (tt::param(sent.form, "code"))
                out.push_back(redirects(sent.form));
        return out;
    }
    // Twitch's address in the reply of the console command twitch-link.
    std::string console_attempt() {
        const auto reply = client("twitch-link");
        return reply.starts_with("authorize: ") ? reply.substr(11, reply.size() - 12)
                                                : std::string();
    }
    // The state after a completed link.
    QJsonObject linked(const QString &revision, const std::string &login) {
        auto shown = expected(revision, "ready", command("done", {}, "complete"));
        shown["link"] = QJsonObject{
            {"state", "linked"}, {"reason", {}}, {"login", QString::fromStdString(login)}};
        return shown;
    }
    // Enters a pair that Twitch and the server accept, and waits for its result.
    bool configured(const std::string &secret, const std::string &client = "cid-A") {
        answer(1, client);
        const auto before = revision();
        return !before.isEmpty() && enter(before, secret, client) == accepted(next(before)) &&
               settled()["last_command"] == command("done");
    }
    QJsonObject expected(const QString &revision, const char *application, QJsonValue last) {
        return {{"revision", revision},
                {"application", application},
                {"link", no_link},
                {"attempt", QJsonObject{{"state", "none"}, {"address", {}}}},
                {"callback_address", QString::fromStdString(callback)},
                {"last_command", last}};
    }
    auto stored() { return image("subathon_provider_credentials ORDER BY scope"); }
    auto audited() { return image("subathon_twitch_management_audit ORDER BY ordinal"); }
    void sql_unit(const QString &text, const SqlRow &values = {}) {
        account_sessions_fixture::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            (void)s.execute({text, values});
            s.commit();
            return 1;
        });
    }
    // A session of `account` that signed in at `at`.
    void session(const std::string &bearer_token, const QByteArray &account, qint64 at) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(bearer_token));
        sql_unit(
            "INSERT INTO main.subathon_account_sessions SELECT a.installation_ref,"
            "a.account_ref,?,i.session_epoch_ref,a.session_epoch_ref,X'72',1,?,0,0,?,?,? "
            "FROM main.subathon_accounts a JOIN main.subathon_account_installation i "
            "ON i.installation_ref=a.installation_ref WHERE a.account_ref=?",
            {bytes_of(bearer_token.substr(0, 8)),
             QByteArray(reinterpret_cast<const char *>(digest.data()), qsizetype(digest.size())),
             at, at, at + 3600000, account});
    }
    QByteArray owner_account() {
        return image("subathon_account_sessions").at(0).at(1).toByteArray();
    }
    // Whether the whole value occurs in any reply, log line or audit row so far.
    bool disclosed(std::string_view value) {
        const auto in = [&](const std::string &text) {
            return text.find(value) != std::string::npos;
        };
        for (const auto &rows : {audited(), seRows(*this)})
            for (const auto &row : rows)
                for (const auto &cell : row)
                    if (in(cell.toByteArray().toStdString()))
                        return true;
        return std::ranges::any_of(replies, in) || std::ranges::any_of(messages(), in);
    }
    // The StreamElements state read's body; empty unless it is an exact 200 reply.
    QJsonObject seState(std::string_view who = {}) {
        const auto bytes = ask(request("GET", se_state_path, bearer(who.empty() ? token : who)));
        const auto at = bytes.find("\r\n\r\n");
        const auto body = at == std::string::npos ? std::string() : bytes.substr(at + 4);
        return bytes == ok_reply(body) ? QJsonDocument::fromJson(bytes_of(body)).object()
                                       : QJsonObject{};
    }
    QString seRevision() { return seState()["revision"].toString(); }
    static QJsonObject seExpected(const QString &revision, const char *token) {
        return {{"configured", true}, {"revision", revision}, {"token", token}};
    }
    // The request that enters a token, with further field lines.
    std::string seText(const QString &revision, const std::string &value,
                       std::string_view lines = {}) {
        return post_json(
            se_enter_path,
            body_of({{"expected_revision", revision}, {"token", QString::fromStdString(value)}}),
            auth() + std::string(lines));
    }
    std::string sePost(const std::string &body, std::string_view who = {}) {
        return ask(post_json(se_enter_path, body, bearer(who.empty() ? token : who)));
    }
    std::string seEnter(const QString &revision, const std::string &value,
                        std::string_view who = {}) {
        return sePost(
            body_of({{"expected_revision", revision}, {"token", QString::fromStdString(value)}}),
            who);
    }
    // Enters a token that must be stored.
    bool seStored(const std::string &value) {
        const auto before = seRevision();
        return !before.isEmpty() && seEnter(before, value) == accepted(next(before));
    }
    // --- #1817, the check of a token
    std::string check; // the ID of the last check that began
    std::string checkPost(const QJsonObject &fields, std::string_view who = {}) {
        return ask(post_json(check_path, body_of(fields), bearer(who.empty() ? token : who)));
    }
    // The body of an exact 200, otherwise the status line.
    static QString shown(const std::string &bytes) {
        const auto at = bytes.find("\r\n\r\n");
        const auto body = at == std::string::npos ? std::string() : bytes.substr(at + 4);
        return QString::fromStdString(bytes == ok_reply(body) ? body
                                                              : bytes.substr(0, bytes.find('\r')));
    }
    static QString only(const char *state) { return QString(R"({"state":"%1"})").arg(state); }
    // Accepted for `channel` beside the ID in use (JSON) and the revision when the check began.
    static QString accepts(const std::string &channel, const QString &revision,
                           const char *current = R"("room-1")") {
        return QString(
                   R"({"channel_id":"%1","current_channel_id":%2,"revision":"%3","state":"accepted"})")
            .arg(channel.c_str(), current, revision);
    }
    QString accepts(const std::string &channel) { return accepts(channel, seRevision()); }
    static QString saved(const QString &revision) {
        return QString(R"({"revision":"%1","state":"stored"})").arg(revision);
    }
    static QString running(const std::string &id) {
        return QString(R"({"check_id":"%1","state":"pending"})").arg(id.c_str());
    }
    // Begins a check: "pending" with the exact reply and a new ID, otherwise what came instead.
    QString begin(const std::string &value = sample_token, std::string_view who = {}) {
        return begun(checkPost({{"token", QString::fromStdString(value)}}, who));
    }
    QString begun(const std::string &reply) {
        const auto got = shown(reply);
        const auto id = QJsonDocument::fromJson(got.toUtf8())["check_id"].toString().toStdString();
        static const QRegularExpression form("^[0-9a-f]{32}\\z");
        if (!form.match(id.c_str()).hasMatch() || got != running(id) || id == check)
            return got;
        check = id;
        return "pending";
    }
    // A plain check of `value` that StreamElements accepts for room-1.
    QString checked(const std::string &value) {
        if (const auto got = begin(value); got != "pending")
            return got;
        const auto nonce = checking.subscribed(value);
        checking.text(answer(nonce, named("room-1")));
        return nonce.empty() ? "no exact subscription" : polled();
    }
    static QJsonObject saving(const std::string &value, const QString &revision,
                              const std::string &channel = "room-1") {
        return {{"token", value.c_str()},
                {"channel_id", channel.c_str()},
                {"expected_revision", revision}};
    }
    // Begins a save of `channel` and lets StreamElements name `answered`, by default the same one.
    // "pending" with a closed connection; the next poll then stores a match.
    QString match(const std::string &value, const QString &revision,
                  const std::string &channel = "room-1", const std::string &answered = {}) {
        if (const auto got = begun(checkPost(saving(value, revision, channel))); got != "pending")
            return got;
        const auto nonce = checking.subscribed(value);
        if (nonce.empty())
            return "no exact subscription";
        checking.text(answer(nonce, named(answered.empty() ? channel : answered)));
        const auto *close = checking.last<ws978::Close>();
        return close && close->id == checking.id ? "pending" : "not closed";
    }
    std::string poll(const std::string &id, std::string_view who = {}) {
        return checkPost({{"check_id", id.c_str()}}, who);
    }
    QString polled() { return shown(poll(check)); }
    // A whole check that ends with this text frame. Its result, or what was wrong before it. The
    // connection closes once and nothing is tried again.
    QString judged(const std::function<std::string(const std::string &nonce)> &frame) {
        if (const auto got = begin(); got != "pending")
            return got;
        const auto nonce = checking.subscribed(sample_token);
        if (nonce.empty())
            return "no exact subscription";
        if (polled() != running(check))
            return "not pending";
        const auto commands = checking.sent.size();
        checking.text(frame(nonce));
        const auto result = polled();
        const auto *close = checking.last<ws978::Close>();
        return close && close->id == checking.id && checking.sent.size() == commands + 1
                   ? result
                   : "not closed once: " + result;
    }
    static std::string answer(const std::string &nonce, const std::string &rest) {
        return R"({"type":"response","nonce":")" + nonce + R"(",)" + rest + '}';
    }
    static std::string named(const std::string &channel) {
        return R"("data":{"topic":"channel.tips","room":")" + channel + R"("})";
    }
    QString answered(const std::string &rest) {
        return judged([&](const auto &nonce) { return answer(nonce, rest); });
    }
    // Whether the whole value occurs in the database files.
    bool written(const std::string &value) {
        return read978(db).contains(bytes_of(value)) ||
               read978(db + "-wal").contains(bytes_of(value));
    }
    // Whether the stored record opens to `value`. No failure prints either text.
    bool opens(const std::string &value) {
        const auto key = std::get<CredentialKey>(
            credential_test_support::provision_path(QFile::encodeName(keys.filePath("key"))));
        bool same = false;
        account_sessions_fixture::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            const auto loaded = CredentialRepository(s, key).load(
                {"I", ConnectorProvider::streamelements, "streamelements", InstallationSubject{},
                 "astro-jwt"});
            if (const auto *found = std::get_if<CredentialValue>(&loaded))
                same = std::ranges::equal(found->bytes(), value);
            s.commit();
            return 1;
        });
        return same;
    }
    // Changes the last byte of the StreamElements record, which sorts after those of Twitch.
    void damage() {
        const auto last = stored().back();
        auto record = last.at(1).toByteArray();
        record.back() = char(record.back() ^ 1);
        sql_unit("UPDATE main.subathon_provider_credentials SET record=? WHERE scope=?",
                 {record, last.at(0)});
    }
    bool restart(const QString &key = "key") {
        resetConsole();
        return listen(key);
    }
    bool clean() {
        return callback_once && !disclosed(first) && !disclosed(second) && !disclosed(token) &&
               !disclosed("app-1") && !disclosed("privatecb") && !disclosed(callback);
    }
    bool seClean() { return clean() && !disclosed(seA) && !disclosed(seB) && !disclosed(jwt); }
};

// Enters tokens and keeps the rows that the audit must then have (#1688).
struct AuditRig : SetupRig {
    std::vector<Entered> rows;
    bool empty = true; // no token was stored before
    const QByteArray owner = owner_account();
    explicit AuditRig(bool twitch = true) : SetupRig(twitch) { require(listen(), "listen"); }
    // Runs a command that must store a token, of `account` or at the console.
    template <class Command> bool entry(const QVariant &account, Command command) {
        const auto from = utc_now();
        const bool done = command();
        rows.push_back(
            {std::exchange(empty, false) ? entered : replaced, account, from, utc_now()});
        return done;
    }
    bool put(const std::string &value) {
        return entry(owner, [&] { return seStored(value); });
    }
    bool console() {
        return entry({}, [&] { return client("streamelements-jwt", jwt + "\n") == "stored\n"; });
    }
    QString audit() { return seAudit(*this, rows); }
    // One POST in a unit of its own with another clock. Its session signed in at 1000000.
    se1652::Entry unit(CurrentSessionClock &clock, const std::string &value, bool commit = true) {
        const std::string own(64, 'c');
        if (!count("subathon_account_sessions WHERE authenticated_utc_ms=1000000"))
            session(own, owner, 1000000);
        se1652::Request request;
        request.expected_revision = seRevision().toULongLong();
        request.token_size = value.size();
        std::ranges::copy(value, request.token.begin());
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(own));
        se1652::Outcome out;
        const auto work =
            commit ? account_sessions_fixture::run : account_sessions_fixture::outcome;
        work(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            out = se1652::enter(true, s, {"I", digest}, clock, consoles->token_setup(), request);
            commit ? s.commit() : s.rollback();
            return 1;
        });
        require(out.access == pg::milestone::Access::permit, "FIXTURE: the owner's session");
        return out.entry;
    }
};

// #1844. One start of `r.program` up to the bound deployment, without a listener.
struct Launched {
    std::optional<std::string> address;
    std::string reference, installation;
    QByteArray file;
};
Launched launch1844(AssemblyRig &r, const pg::Launch &launch, bool proceed) {
    Launched out;
    r.startup.reset();
    r.program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(r), r.entropy,
                                              static_cast<sd::LiveScheduler &>(r));
    r.program->start(
        launch.arguments, pg::production_profile.writer,
        [&](const pg::Program::Bound &bound, auto go) {
            const auto deployment = pg::bind_deployment(bound, launch);
            require(deployment.has_value(), "bound deployment");
            r.writer = &bound.writer;
            out = {deployment->twitch_callback, bound.configuration.configuration_ref,
                   bound.installation, bound.configuration.file_document};
            go(proceed);
        },
        [&r](auto s) { r.startup = std::move(s); });
    require(QTest::qWaitFor([&] { return r.startup.has_value(); }, 60000) &&
                r.startup->status == (proceed ? Status::ready : Status::unavailable),
            "one start of the program");
    // The teardown must drain this program too, and it has no Serving.
    r.startup.reset();
    r.served.reset();
    r.stopped = false;
    return out;
}
// The step `services`, then for each service configured, linked and health in the provider status.
// The setup status must say the same.
QString services(AssemblyRig &r) {
    const auto get = [&](const char *path) {
        const auto reply = r.wire(request("GET", path, r.auth()));
        return reply.bytes == ok_reply(payload(reply))
                   ? QJsonDocument::fromJson(bytes_of(payload(reply))).object()
                   : QJsonObject{};
    };
    const auto setup = get("/api/v1/setup/status"), status = get("/api/v1/providers/status");
    auto out = setup["steps"][5]["state"].toString();
    for (int i = 0; i < 2; ++i) {
        const auto one = status["providers"][i], other = setup["providers"][i];
        for (const auto *key : {"provider", "configured", "linked"}) {
            if (one[key] != other[key])
                return QString("the replies differ in ") + key;
            out += ' ' + (one[key].isNull() ? "null" : one[key].toVariant().toString());
        }
        out += ' ' + one["health"].toString();
    }
    return out;
}
// Both services take part and are connected.
const QString both_services =
    "not_available twitch true true connected streamelements true true connected";
const QString only_tips = "streamelements:room-1:1 (1 of 1)",
              both_sources = "streamelements:room-1:1 twitch:777777777:1 (2 of 2)", no_source = "";
// #1924. What MadeRig::history then shows, by hand from the issue: StreamElements alone, the same
// event after the join of Twitch, both from the Start, and Twitch alone.
const QString alone_set = "1:room-1 2:room-1 | streamelements 2/2 | 0",
              joined_set =
                  "1:room-1 2:room-1 3:room-1+777777777 | streamelements 3/3 twitch 2/3 | 1",
              pair_set =
                  "1:room-1+777777777 2:room-1+777777777 | streamelements 2/2 twitch 2/2 | 0",
              twitch_set = "1:777777777 2:777777777 | twitch 2/2 | 0";
const QString both_on = "linked twitch token tips", tips_on = "linked - token tips",
              unlinked_on = "- - token tips";

// The scripted rig behind a protected record, by default without an address in the server file.
struct MadeRig : SetupRig {
    explicit MadeRig(bool twitch = false, bool tips = false)
        : SetupRig((launch978 = true, tips978 = tips, twitch)) {
        if (!twitch)
            callback = made;
    }
    // The address that the state read of a new installation shows, if everything else is empty.
    QString fresh() {
        const auto shown = state();
        const auto number = shown["revision"].toString();
        const auto value = number.toULongLong();
        const auto named = shown["callback_address"].toString("null");
        const auto empty = value >= 1 && value <= (1ULL << 62) &&
                           number == QString::number(value) &&
                           shown == expected(number, "none", {});
        return named != QString::fromStdString(callback) || empty ? named : "not empty";
    }
    // Enters the application and links the broadcaster over HTTP.
    bool join(const std::string &seconds = "5011271") {
        if (!configured(first))
            return false;
        const auto to = started();
        link(user, loginMarker);
        script.http.replies[Endpoint::validate].clear();
        validates(user, seconds);
        return !to.empty() && completed(pasted(to)) == "";
    }
    // Twitch accepts the stored token at the next check, for this user and with both scopes.
    void validates(const std::string &id, const std::string &seconds = "5011271") {
        script.http.reply(
            Endpoint::validate, 200,
            R"({"client_id":"cid-A","login":")" + loginMarker +
                R"(","scopes":["bits:read","channel:read:subscriptions"],"user_id":")" + id +
                R"(","expires_in":)" + seconds + "}");
    }
    // The registered set: each member with the number of its sources, then all members and sources.
    QString sources() {
        const auto text =
            value("SELECT group_concat(n,' ') FROM (SELECT CAST(provider AS TEXT)||':'||"
                  "CAST(account AS TEXT)||':'||(SELECT count(*) FROM subathon_intake_sources s "
                  "WHERE s.provider=m.provider AND s.account=m.account) n FROM "
                  "subathon_intake_members m WHERE policy_revision=1 ORDER BY n)")
                .toString();
        const auto members = count("subathon_intake_members WHERE policy_revision=1"),
                   sources = count("subathon_intake_sources"),
                   policies = count("subathon_intake_policies");
        return !members && !sources && !policies
                   ? no_source
                   : text + QString(" (%1 of %2)").arg(members).arg(sources);
    }
    bool idle() { return !tw.id && !se.id; }
    // The running event needs a service that is not known yet: nothing is chosen or connected.
    bool waits() {
        return QTest::qWaitFor(
                   [&] {
                       const auto seen = consoles->intake();
                       return seen.state == pg::IntakeState::waiting &&
                              seen.reason == pg::IntakeReason::missing_identity;
                   },
                   10000) &&
               idle() && sources() == no_source;
    }
    static auto said() {
        return std::ranges::count(messages(), "Twitch linked but not included in this event");
    }
    // #1924. The lines about a join: "included not-yet".
    static QString joins() {
        return QString("%1 %2")
            .arg(std::ranges::count(messages(), "Twitch included in this event"))
            .arg(std::ranges::count(messages(), "Twitch not included yet"));
    }
    // The accounts of each policy, then revision and policy of each source, then the joins. A
    // source that is not live has a mark.
    QString history() {
        return value("SELECT ifnull((SELECT group_concat(n,' ') FROM (SELECT p.revision||':'||"
                     "(SELECT group_concat(a,'+') FROM (SELECT CAST(account AS TEXT) a FROM "
                     "subathon_intake_members m WHERE m.policy_revision=p.revision ORDER BY "
                     "provider)) n FROM subathon_intake_policies p ORDER BY revision)),'')||' | '||"
                     "ifnull((SELECT group_concat(n,' ') FROM (SELECT CAST(provider AS TEXT)||' '||"
                     "revision||'/'||policy_revision||CASE baseline_state WHEN 1 THEN '' ELSE '!' "
                     "END n FROM subathon_intake_sources ORDER BY provider)),'')||' | '||(SELECT "
                     "count(*) FROM subathon_intake_operations WHERE operation_ref="
                     "CAST('twitch.eventsub.join' AS BLOB))")
            .toString();
    }
    // The next `times` reads of the registered set fail, once `hook` has run. `behind` gets the
    // state of the intake directly after each of them.
    std::vector<pg::IntakeState> behind;
    void failReads(int times) {
        hooks.read_fails = [this, times]() mutable {
            if (!times)
                return false;
            --times;
            QTimer::singleShot(0, [this] { behind.push_back(consoles->intake().state); });
            return true;
        };
    }
    // The subscriptions that the server asked Twitch for.
    int creates() { return script.http.count(Endpoint::other); }
    // The number of gaps of Twitch and StreamElements, if each is a restart without a start.
    QString gaps() const {
        const auto seen = consoles->providers();
        const auto of = [](const auto &driver, auto restart) {
            return std::ranges::all_of(
                       driver.records,
                       [&](const auto &gap) { return gap.reason == restart && !gap.start; })
                       ? QString::number(driver.records.size())
                       : QString("other");
        };
        return of(seen.twitch, T::restart) + ' ' + of(seen.astro, A::restart);
    }
    // Sends one Twitch event over the live connection.
    void notify(const std::string &type, const std::string &fields, const std::string &id) {
        const auto text = R"({"metadata":{"message_id":"id-)" + id +
                          R"(","message_type":"notification","subscription_type":")" + type +
                          R"(","subscription_version":"1"},"payload":{"subscription":{"type":")" +
                          type + R"(","version":"1","condition":{"broadcaster_user_id":")" + user +
                          R"("}},"event":{"broadcaster_user_id":")" + user +
                          R"(","user_id":"2001","user_name":"Viewer",)" + fields + "}}}";
        tw.invoke([&] { tw.receive(ws978::Text{tw.id, text}); });
    }
    // The same, and waits for the result of its receipt.
    bool event(const std::string &type, const std::string &fields,
               connector_intake::IntakeStatus status, const std::string &id = {}) {
        notify(type, fields, id.empty() ? type : id);
        return QTest::qWaitFor(
            [&] {
                const auto seen = consoles->intake().intake;
                return seen && seen->result && seen->result->status == status;
            },
            10000);
    }
    // The next lifetime on the same file, store and key, not listening yet. It has no Host, because
    // a process can have only one.
    void reopen() {
        drain();
        consoles.reset();
        closeReader();
        require(stop(), "end of the first lifetime");
        serving.reset();
        callback_address = launch1844(*this, parsed978(*this), true).address;
        resetConsole();
        script.http.replies.clear();
        validates(user);
    }
    // Linked, stored token and connection of the services after a restart, from the drivers.
    QString drivers() {
        const auto seen = consoles->providers();
        const auto word = [](bool on, const char *text) { return QString(on ? text : "-"); };
        return word(seen.grant.consent == Consent::granted, "linked") + ' ' +
               word(seen.twitch.connection == Conn::connected, "twitch") + ' ' +
               word(seen.token == true, "token") + ' ' +
               word(seen.astro.connection == Conn::connected, "tips");
    }
};

// The file names `file` as the channel, or none for null (#1817). Keeps the rows that the saves
// and entries must have in the audit.
struct SaveRig : MadeRig {
    std::vector<Entered> rows;
    const QByteArray owner, file_bytes;
    const qint64 made_at = utc_now();
    explicit SaveRig(const char *file = "room-1")
        : MadeRig((channel978 = file, hint978 = file, false), true), owner(owner_account()),
          file_bytes(read978(this->file)) {
        beginListen();
        require(QTest::qWaitFor([&] { return report.has_value(); }, 10000) &&
                    report->state == pg::IntakeState::admitted,
                "listen");
    }
    template <class Command> bool entry(const QVariant &account, Command command) {
        const auto from = utc_now();
        const bool done = command();
        rows.push_back({rows.empty() ? entered : replaced, account, from, utc_now()});
        return done;
    }
    // Saves a token with its channel at this revision; what came instead of `stored`, or empty.
    QString save(const std::string &value, const QString &revision,
                 const std::string &channel = "room-1") {
        QString got;
        (void)entry(owner, [&] {
            got = match(value, revision, channel);
            if (got == "pending")
                got = polled();
            return true;
        });
        return got == saved(next(revision)) ? QString() : got;
    }
    // The channel of every saved section, oldest first. Each other column must be exact.
    QString sections() {
        const auto policy =
            QJsonDocument::fromJson(file_bytes)["providers"]["streamelements"]["settlement_policy"];
        QStringList out;
        for (const auto &row : image("subathon_setup_sections ORDER BY section,revision")) {
            auto document = QJsonDocument::fromJson(row.at(3).toByteArray()).object();
            const auto channel = document.take("channel_id").toString("no channel");
            const auto utc = row.at(5).toLongLong();
            const bool exact = row.at(0) == QByteArray("I") && row.at(1) == "streamelements" &&
                               row.at(2) == out.size() + 1 && row.at(4) == owner &&
                               made_at <= utc && utc <= utc_now() &&
                               document == QJsonObject{{"settlement_policy", policy}};
            out += exact ? channel : "wrong row";
        }
        return out.join(' ');
    }
    // The channel in force, then what is wrong with the file, the audit or the secrecy.
    QString in_force() {
        const auto channel = program->configuration()->streamelements_channel_id;
        const auto named = [](const std::string &line) {
            return line.find("room-") != std::string::npos;
        };
        return QString::fromStdString(channel.value_or("none")) +
               (read978(file) == file_bytes ? "" : ", file changed") + seAudit(*this, rows) +
               (seClean() && std::ranges::none_of(messages(), named) ? "" : ", disclosed");
    }
    // Everything that a refused save leaves as it was.
    auto pair() {
        return std::tuple(snapshot(), stored(), seRows(*this),
                          image("subathon_setup_sections ORDER BY section,revision"),
                          program->configuration()->file_document);
    }
    // The first Start with this token, connected as `room-1` alone.
    bool starts() {
        return startTimer() &&
               QTest::qWaitFor([&] { return statusOf(1)["health"] == "connected"; }, 10000) &&
               sources() == only_tips;
    }
    bool console_refused() {
        QProcess child;
        child.start(qApp->applicationFilePath(),
                    {"streamelements-jwt", "--runtime-directory", run});
        child.write(bytes_of(jwt + "\n"));
        child.closeWriteChannel();
        return QTest::qWaitFor([&] { return child.state() == QProcess::NotRunning; }, 30000) &&
               child.exitCode() == 1 && child.readAllStandardOutput() == "unavailable\n";
    }
};

// Runs shared checks and ends the row if one of them failed.
#define CHECKED(checks)                                                                            \
    do {                                                                                           \
        checks;                                                                                    \
        if (QTest::currentTestFailed())                                                            \
            return;                                                                                \
    } while (false)

class TwitchSetup final : public QObject {
    Q_OBJECT
  private slots:
    // §4: every name of the body, and both examples.
    void H11() {
        using namespace subathon::server::twitch;
        const auto body = [](const setup1573::State &s) {
            const auto reply = setup1573::project(s, "https://timer.example/twitch");
            return reply.status == 200 ? QJsonDocument::fromJson(bytes_of(reply.body)).object()
                                       : QJsonObject{};
        };
        setup1573::State s;
        s.revision = 4096;
        s.application = ApplicationState::absent;
        QCOMPARE(body(s), example978("twitch-setup-empty"));
        s = {4097,
             ApplicationState::validated,
             GrantState::reauthorization_required,
             ReauthorizationReason::application_changed,
             "example_login",
             setup1573::Command{setup1573::Kind::application, false, {}}};
        QCOMPARE(body(s), example978("twitch-setup-linked"));
        setup1573::State waiting;
        waiting.revision = 4098;
        waiting.application = ApplicationState::validated;
        waiting.command = setup1573::Command{setup1573::Kind::start, false, {}};
        waiting.attempt = AttemptState::waiting;
        auto address = std::make_shared<setup1573::Address>();
        address->text = "https://id.twitch.tv/oauth2/authorize?client_id=example&state=example";
        waiting.address = std::move(address);
        QCOMPARE(body(waiting), example978("twitch-setup-waiting"));
        waiting.address = {};
        QCOMPARE(body(waiting)["attempt"].toObject(), attempt("waiting"));
        waiting.attempt = AttemptState::expired;
        QCOMPARE(body(waiting)["attempt"].toObject(), attempt("expired"));

        const char *applications[]{"none", "ready", "unreadable", "unknown"};
        for (int i = 0; i < 4; ++i) {
            s.application = ApplicationState(i);
            QCOMPARE(body(s)["application"].toString(), applications[i]);
        }
        const char *links[]{"none", "linked", "unverified", "uncertain", "link_again"};
        for (int i = 0; i < 5; ++i) {
            s.link = GrantState(i);
            QCOMPARE(body(s)["link"].toObject()["state"].toString(), links[i]);
        }
        const char *reasons[]{"rejected", "application_changed", "refresh_uncertain"};
        for (int i = 0; i < 3; ++i) {
            s.reason = ReauthorizationReason(i + 1);
            QCOMPARE(body(s)["link"].toObject()["reason"].toString(), reasons[i]);
        }
        const char *kinds[]{"application", "start", "complete"};
        for (int i = 0; i < 3; ++i) {
            s.command = setup1573::Command{setup1573::Kind(i), true, {}};
            const QJsonObject running{
                {"kind", kinds[i]}, {"state", "running"}, {"refusal", QJsonValue()}};
            QCOMPARE(body(s)["last_command"].toObject(), running);
            QCOMPARE(body(s)["application"].toString(), i == 0 ? "checking" : "unknown");
        }
        const auto refusals =
            QString("denied resource_limit invalid_input callback_unconfigured application_missing "
                    "unknown_state attempt_expired authorization_not_completed stale_application "
                    "transport clock_unavailable provider_unclassified client_mismatch "
                    "account_changed bot_is_broadcaster scope_mismatch grant_unavailable "
                    "credential_unreadable store_failed")
                .split(' ');
        for (int i = 0; i < refusals.size(); ++i) {
            s.command = setup1573::Command{setup1573::Kind::application, false, Refusal(i)};
            QCOMPARE(body(s)["last_command"].toObject(), command("done", refusals[i]));
        }
    }
    void H14() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(before.toULongLong() >= 1 && before.toULongLong() <= (1ULL << 62));
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        r.answer(2);
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QCOMPARE(r.settled(), r.expected(SetupRig::next(before), "ready", command("done")));
        const auto stored = r.stored(), audited = r.audited();
        QCOMPARE(stored.size(), 1);
        QCOMPARE(audited.size(), 1);
        QCOMPARE(audited.at(0).at(3).toString(), "configure_application");
        QVERIFY(audited.at(0).at(4).toByteArray() == r.owner_account());
        // The same pair again: checked once more, nothing stored and nothing audited.
        const auto again = SetupRig::next(before);
        QVERIFY(r.enter(again, r.first) == SetupRig::accepted(SetupRig::next(again)));
        QCOMPARE(r.settled(), r.expected(SetupRig::next(again), "ready", command("done")));
        QCOMPARE(r.calls.load(), 4);
        QVERIFY(r.stored() == stored && r.audited() == audited);
        QVERIFY(r.clean());
    }
    void H15() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", now);
        r.session(old, r.owner_account(), now - 300001);
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        QVERIFY(r.enter(before, r.first, "cid-A", unknown) == unauthorized);
        QVERIFY(r.enter(before, r.first, "cid-A", other) == forbidden);
        QVERIFY(r.enter(before, r.first, "cid-A", old) == sign_in_again);
        QVERIFY(r.read({}) == unauthorized);
        QVERIFY(r.read(bearer(other)) == forbidden);
        // The state read needs no fresh sign-in.
        QCOMPARE(r.state(old), r.expected(before, "none", {}));
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.stored().isEmpty() && r.audited().isEmpty());
        QVERIFY(r.configured(r.first));
        QVERIFY(r.clean());
    }
    void H16() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        const QString value(8, 'v'), limit(256, 'v'), over(257, 'v');
        const QJsonObject valid{
            {"expected_revision", before}, {"client_id", value}, {"client_secret", value}};
        const auto with = [&](const char *name, QJsonValue v) {
            auto fields = valid;
            fields[name] = v;
            return fields;
        };
        const auto without = [&](const char *name) {
            auto fields = valid;
            fields.remove(name);
            return fields;
        };
        std::vector<QJsonObject> bodies{with("operation_id", "01"), with("expected_revision", 1),
                                        with("client_id", 1), with("client_secret", true)};
        for (const auto *name : {"expected_revision", "client_id", "client_secret"}) {
            bodies.push_back(without(name));
            bodies.push_back(with(name, ""));
        }
        for (const auto *name : {"client_id", "client_secret"})
            bodies.push_back(with(name, over));
        for (const auto &wrong : {QString("0"), "0" + before, QString("9223372036854775808")})
            bodies.push_back(with("expected_revision", wrong));
        for (const auto &fields : bodies)
            QVERIFY(r.ask(SetupRig::post_json(enter_path, body_of(fields), r.auth())) == invalid);
        QCOMPARE(r.calls.load(), 0);
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        QVERIFY(r.configured(limit.toStdString(), limit.toStdString()));
        QCOMPARE(r.stored().size(), 1);
        QVERIFY(r.clean());
    }
    void H17() {
        SetupRig r;
        QVERIFY(r.listen());
        QVERIFY(r.configured(r.first));
        const auto stored = r.stored(), audited = r.audited();
        const auto refused = [&](const char *application, const char *name) {
            const auto before = r.revision();
            QVERIFY(r.enter(before, r.second) == SetupRig::accepted(SetupRig::next(before)));
            QCOMPARE(r.settled(),
                     r.expected(SetupRig::next(before), application, command("done", name)));
        };
        r.script.http.replies.clear();
        r.script.http.reply(SetupRig::Endpoint::token, 403, R"({"status":403})");
        refused("ready", "provider_unclassified");
        r.script.http.replies.clear();
        r.script.http.fail(SetupRig::Endpoint::token, tt::TransportFailure::not_sent);
        refused("ready", "transport");
        QVERIFY(r.stored() == stored);
        // A stored record that no longer opens.
        auto record = stored.at(0).at(1).toByteArray();
        record.back() = char(record.back() ^ 1);
        r.sql_unit("UPDATE main.subathon_provider_credentials SET record=?", {record});
        const auto damaged = r.stored();
        QVERIFY(damaged != stored);
        r.resetConsole();
        QVERIFY(r.listen());
        r.answer();
        const int calls = r.calls;
        refused("unreadable", "credential_unreadable");
        QCOMPARE(r.calls.load(), calls);
        QVERIFY(r.stored() == damaged && r.audited() == audited);
        QVERIFY(r.clean());
    }
    void H18() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(r.configured(r.first));
        QVERIFY(r.configured(r.second));
        const auto stored = r.stored();
        const auto calls = r.calls.load();
        const auto newest = SetupRig::next(SetupRig::next(before));
        r.answer();
        QVERIFY(r.enter(before, r.first) == conflict);
        QCOMPARE(r.state(), r.expected(newest, "ready", command("done")));
        r.resetConsole();
        QVERIFY(r.listen());
        const auto restarted = r.revision();
        QVERIFY(!restarted.isEmpty() && restarted != newest);
        QVERIFY(r.enter(newest, r.first) == conflict);
        QCOMPARE(r.state(), r.expected(restarted, "ready", {}));
        QCOMPARE(r.calls.load(), calls);
        QVERIFY(r.stored() == stored);
        QCOMPARE(r.audited().size(), 2);
        QVERIFY(r.clean());
    }
    void H19() {
        SetupRig r;
        QVERIFY(r.listen() && r.startTimer());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        QVERIFY(r.manual(true, "02"));
        QCOMPARE(r.state(), r.expected(SetupRig::next(before), "checking", command("running")));
        r.open();
        QCOMPARE(r.settled(), r.expected(SetupRig::next(before), "ready", command("done")));
        QVERIFY(r.clean());
    }
    // The console links an account and leaves another attempt waiting. Then a new secret.
    void H25() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        QVERIFY(r.linkUser());
        const auto attempt = r.client("twitch-link");
        const auto address = attempt.substr(11, attempt.size() - 12);
        const auto waiting =
            QUrlQuery(QUrl(QString::fromStdString(address))).queryItemValue("state").toStdString();
        QVERIFY(address.starts_with("https://") && !waiting.empty());
        // A console command does not count, and its attempt stays hidden.
        auto linked = r.expected(before, "ready", {});
        linked["link"] = QJsonObject{
            {"state", "linked"}, {"reason", {}}, {"login", QString::fromStdString(r.loginMarker)}};
        QTRY_COMPARE(r.state(), linked);
        QVERIFY(r.configured(r.first));
        const auto link = r.state()["link"].toObject();
        QCOMPARE(link["state"].toString(), "link_again");
        QCOMPARE(link["reason"].toString(), "application_changed");
        QCOMPARE(link["login"].toString(), QString::fromStdString(r.loginMarker));
        r.script.http.replies.clear();
        QVERIFY(r.enter(r.revision(), r.second) != conflict);
        QCOMPARE(r.settled()["last_command"].toObject()["refusal"].toString(), "transport");
        QVERIFY(r.enter(before, r.second) == conflict);

        // Positive controls: the search finds a value that belongs into the replies, and the
        // whole secret did reach Twitch.
        QVERIFY(r.disclosed(r.loginMarker));
        QVERIFY(std::ranges::any_of(r.script.http.seen, [&](const auto &sent) {
            return sent.request.form_body.find(r.first) != std::string::npos;
        }));
        const auto session = r.image("subathon_account_sessions").at(0);
        const std::vector<std::string> values{address,
                                              waiting,
                                              std::string(20, 'z'),
                                              std::string(12, 'q'),
                                              session.at(2).toByteArray().toStdString(),
                                              session.at(2).toByteArray().toHex().toStdString(),
                                              session.at(7).toByteArray().toStdString(),
                                              session.at(7).toByteArray().toHex().toStdString()};
        for (const auto &value : values)
            QVERIFY(!r.disclosed(value));
        QVERIFY(r.clean());
    }
    // Row 26, first half: without a key, and in H31 with a key but without a callback address.
    void H26() {
        SetupRig r;
        QVERIFY(r.read(r.auth()) == unavailable);
        QVERIFY(r.enter("1", r.first) == unavailable);
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.listen());
        QVERIFY(r.configured(r.first));
        QVERIFY(r.clean());
    }
    void H31() {
        SetupRig r(false);
        QVERIFY(r.listen());
        QCOMPARE(r.state(),
                 (QJsonObject{
                     {"revision", "1"},
                     {"application", "unknown"},
                     {"link", QJsonObject{{"state", "uncertain"}, {"reason", {}}, {"login", {}}}},
                     {"attempt", attempt("none")},
                     {"callback_address", {}},
                     {"last_command", {}}}));
        QVERIFY(r.enter("1", r.first) == unavailable);
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.start("1") == unavailable);
        QVERIFY(r.complete("1", callback + "?state=a") == unavailable);
    }
    void H27() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision(), running = SetupRig::next(before);
        QVERIFY(!before.isEmpty());
        r.answer(2);
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(running));
        QVERIFY(r.held());
        QVERIFY(r.enter(running, r.second) == conflict);
        QCOMPARE(r.state(), r.expected(running, "checking", command("running")));
        r.open();
        QCOMPARE(r.settled(), r.expected(running, "ready", command("done")));
        QCOMPARE(r.calls.load(), 2);
        QCOMPARE(r.audited().size(), 1);
        QVERIFY(r.clean());
    }
    // Row 26, second half: the server stops while a command waits for Twitch.
    void H28() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer();
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        bool stopped = false;
        r.consoles->stop([&] { stopped = true; });
        QVERIFY(r.read(r.auth()) == unavailable);
        QVERIFY(r.enter(SetupRig::next(before), r.first) == unavailable);
        QVERIFY(!stopped);
        r.open();
        QTRY_VERIFY(stopped);
        QVERIFY(r.clean());
    }
    void H29() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        r.answer(2);
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.held());
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        r.open();
        QCOMPARE(r.settled(second),
                 r.expected(SetupRig::next(before), "none", command("done", "denied")));
        QVERIFY(r.stored().isEmpty() && r.audited().isEmpty());
        // Control: the session that is still active may do the same.
        QVERIFY(r.enter(SetupRig::next(before), r.first, "cid-A", second) ==
                SetupRig::accepted(SetupRig::next(SetupRig::next(before))));
        QCOMPARE(r.settled(second)["application"].toString(), "ready");
        QCOMPARE(r.stored().size(), 1);
        QVERIFY(r.clean());
    }
    // The shipped server: 503 without a key, the state read with one. No command, so no request.
    void H30() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot() && r.libraryOwner() && r.signIn());
        const auto read = [&] { return r.wire(request("GET", state_path, r.auth())); };
        QVERIFY(read().bytes == unavailable);
        r.closeReader();
        QVERIFY(r.shutdown());
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        const auto key = keys.filePath("key");
        credential_test_support::KeyFixture::write(QFile::encodeName(key));
        QVERIFY(r.boot(true, key, [&] {
            return r.diagnostics.contains("listening 127.0.0.1:") &&
                   QFileInfo::exists(QDir(r.run).filePath("twitch.sock"));
        }));
        QTRY_COMPARE(QJsonDocument::fromJson(bytes_of(payload(read())))["application"].toString(),
                     "none");
        QVERIFY(r.shutdown());
    }

    // --- #1657, §§3.2, 3.3 and 4
    // ------------------------------------------------------------------
    void H20() {
        SetupRig r;
        QVERIFY(r.listen());
        exchange(r);
    }

  private:
    // The application, the start and the completion of one session, also with a made address (H82).
    static void exchange(SetupRig &r) {
        QVERIFY(r.configured(r.first));
        const auto before = r.revision(), started = SetupRig::next(before),
                   completed = SetupRig::next(started);
        QVERIFY(r.start(before) == SetupRig::accepted(started));
        const auto now = r.settled();
        const auto address = now["attempt"].toObject()["address"].toString().toStdString();
        QVERIFY(address.starts_with("https://id.twitch.tv/oauth2/authorize?"));
        const auto sent = tt::decode_params(address.substr(address.find('?') + 1));
        QCOMPARE(tt::param(sent, "client_id"), std::optional<std::string>("cid-A"));
        QCOMPARE(tt::param(sent, "redirect_uri"), std::optional(callback));
        QCOMPARE(SetupRig::redirects(sent), std::vector{callback});
        QCOMPARE(tt::param(sent, "state").value_or("").size(), 43U);
        auto waiting = r.expected(started, "ready", command("done", {}, "start"));
        waiting["attempt"] = attempt("waiting", address);
        QVERIFY(now == waiting); // a failure must not print the address

        const int exchanges = r.exchanges();
        r.link(r.user, r.loginMarker);
        r.gate->armed = true;
        QVERIFY(r.complete(started, SetupRig::pasted(address, "#part")) ==
                SetupRig::accepted(completed));
        QVERIFY(r.held());
        QCOMPARE(r.state()["last_command"].toObject(), command("running", {}, "complete"));
        r.open();
        QCOMPARE(r.settled(), r.linked(completed, r.loginMarker));
        QCOMPARE(r.exchanges(), exchanges + 1);
        // The one form with the code names the same address once, and nothing of the fragment.
        QCOMPARE(r.exchanged(), std::vector(1, std::vector{callback}));
        QVERIFY(std::ranges::none_of(r.script.http.seen, [](const auto &request) {
            return request.request.form_body.find("part") != std::string::npos;
        }));
        // One link and one audit row for it, beside those of the application.
        QCOMPARE(r.stored().size(), 2);
        const auto audited = r.audited();
        QCOMPARE(audited.size(), 2);
        QCOMPARE(audited.at(1).at(3).toString(), "link_grant");
        QCOMPARE(audited.at(1).at(7).toString(), "grant_linked");
        QVERIFY(audited.at(1).at(4).toByteArray() == r.owner_account());
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }

  private slots:
    void H21() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto old = r.started(), newest = r.started();
        QVERIFY(!old.empty() && !newest.empty() && old != newest);
        const int exchanges = r.exchanges();
        QCOMPARE(r.completed(SetupRig::pasted(old)), "unknown_state");
        QCOMPARE(r.exchanges(), exchanges);
        QVERIFY(r.state()["attempt"].toObject() == attempt("waiting", newest));
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.completed(SetupRig::pasted(newest)), "");
        QCOMPARE(r.state(), r.linked(r.revision(), r.loginMarker));
        QVERIFY(r.hide(old) > 0 && r.hide(newest) > 0);
        QVERIFY(r.clean());
    }
    void H22() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        auto address = r.started();
        QVERIFY(!address.empty());
        r.tick = 599999;
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.completed(SetupRig::pasted(address)), "");
        QCOMPARE(r.state(), r.linked(r.revision(), r.loginMarker));
        QVERIFY(r.hide(address) > 0);

        const int exchanges = r.exchanges();
        r.link(r.user, r.loginMarker);
        address = r.started();
        QVERIFY(!address.empty());
        r.tick = 599999 + 600000;
        QTRY_COMPARE(r.state()["attempt"].toObject(), attempt("expired"));
        QCOMPARE(r.completed(SetupRig::pasted(address)), "attempt_expired");
        QCOMPARE(r.state()["attempt"].toObject(), attempt("none"));
        QVERIFY(r.hide(address) > 0);

        address = r.started();
        QVERIFY(!address.empty());
        r.resetConsole();
        QVERIFY(r.listen());
        QCOMPARE(r.state()["attempt"].toObject(), attempt("none"));
        QCOMPARE(r.completed(SetupRig::pasted(address)), "unknown_state");
        QVERIFY(r.hide(address) > 0);

        address = r.started();
        QVERIFY(!address.empty());
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        const auto old = r.token;
        r.token = QJsonDocument::fromJson(bytes_of(payload(r.login())))["session_token"]
                      .toString()
                      .toStdString();
        QVERIFY(!r.token.empty() && r.token != old);
        QCOMPARE(r.completed(SetupRig::pasted(address)), "unknown_state");
        QCOMPARE(r.state()["attempt"].toObject(), attempt("waiting"));
        QCOMPARE(r.exchanges(), exchanges);
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }
    void H23() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto address = r.started();
        QVERIFY(!address.empty());
        const auto before = r.revision();
        const int exchanges = r.exchanges();
        r.link(r.user, r.loginMarker);
        (void)r.complete(before, SetupRig::pasted(address)); // this answer is lost
        QVERIFY(r.complete(before, SetupRig::pasted(address)) == conflict);
        QCOMPARE(r.settled(), r.linked(SetupRig::next(before), r.loginMarker));
        QVERIFY(r.complete(before, SetupRig::pasted(address)) == conflict);
        QCOMPARE(r.state(), r.linked(SetupRig::next(before), r.loginMarker));
        QCOMPARE(r.exchanges(), exchanges + 1);
        QCOMPARE(r.stored().size(), 2);
        QCOMPARE(r.audited().size(), 2);
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }
    void H24() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const std::string other(9, '8'), login(9, 'm');
        const auto linked = [&](bool replace = false) {
            const auto address = r.started(replace);
            const auto result = r.completed(SetupRig::pasted(address));
            return r.hide(address) > 0 ? result : "no address";
        };
        r.link(r.user, r.loginMarker);
        QCOMPARE(linked(), "");
        const auto stored = r.stored(), audited = r.audited();
        QCOMPARE(stored.size(), 2);
        r.link(other, login);
        QCOMPARE(linked(), "account_changed");
        QCOMPARE(r.state()["link"], r.linked("1", r.loginMarker)["link"]);
        QVERIFY(r.stored() == stored && r.audited() == audited);
        r.link(other, login);
        QCOMPARE(linked(true), "");
        QCOMPARE(r.state(), r.linked(r.revision(), login));
        QVERIFY(r.stored() != stored);
        QCOMPARE(r.stored().size(), 2);
        QCOMPARE(r.audited().size(), audited.size() + 1);
        QCOMPARE(r.audited().back().at(7).toString(), "grant_replaced");
        QVERIFY(r.clean());
    }
    void H32() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto address = r.console_attempt();
        QVERIFY(!address.empty());
        const auto before = r.revision();
        const int exchanges = r.exchanges();
        QCOMPARE(r.state(), r.expected(before, "ready", command("done")));
        QCOMPARE(r.completed(SetupRig::pasted(address)), "unknown_state");
        // The facts read after that command know the attempt of the console.
        QCOMPARE(r.state(), r.expected(SetupRig::next(before), "ready",
                                       command("done", "unknown_state", "complete")));
        QCOMPARE(r.exchanges(), exchanges);
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.client("twitch-complete", SetupRig::pasted(address) + "\n"),
                 "linked: " + r.loginMarker + "\n");
        QTRY_COMPARE(r.state()["link"], r.linked("1", r.loginMarker)["link"]);
        QVERIFY(r.clean());
    }
    // §5: a whole run with success and refusals.
    void H33() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e'), absent(64, 'd');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        QVERIFY(r.configured(r.first));
        const auto address = r.started();
        QVERIFY(!address.empty());
        const auto pasted = SetupRig::pasted(address);
        // The only place of Twitch's address: once in each waiting state read of its own session.
        std::size_t seen = 0;
        const auto hide = [&](const std::string &own) {
            return r.hide(own, std::exchange(seen, r.replies.size()));
        };
        QVERIFY(hide(address) > 0);
        const auto before = r.revision();
        QVERIFY(r.complete(before, pasted, absent) == unauthorized);
        QVERIFY(r.complete("1", pasted) == conflict);
        QVERIFY(r.complete(before, pasted + std::string(2048, 'a')).starts_with("HTTP/1.1 413 "));
        QVERIFY(r.ask(SetupRig::post_json(complete_path,
                                          body_of({{"expected_revision", before},
                                                   {"address", QString::fromStdString(pasted)},
                                                   {"code", ""}}),
                                          r.auth())) == invalid);
        QVERIFY(hide(address) > 0);
        QVERIFY(!r.state(second).isEmpty());
        QCOMPARE(r.completed(pasted, second), "unknown_state");
        seen = r.replies.size(); // nothing is hidden from what the other session got
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.completed(pasted), "");
        QVERIFY(hide(address) > 0);
        const auto refused = r.started();
        r.script.http.replies.clear();
        r.script.http.reply(SetupRig::Endpoint::token, 403, R"({"status":403})");
        QCOMPARE(r.completed(SetupRig::pasted(refused)), "provider_unclassified");
        QVERIFY(hide(refused) > 0);

        // Positive controls: each of the three places is searched and can show a value.
        qInfo("control-%s", "log-line");
        const auto in = [](const auto &texts, std::string_view value) {
            return std::ranges::any_of(
                texts, [&](const auto &text) { return text.find(value) != std::string::npos; });
        };
        std::vector<std::string> audit;
        for (const auto &row : r.audited())
            for (const auto &cell : row)
                audit.push_back(cell.toByteArray().toStdString());
        QVERIFY(in(r.replies, r.loginMarker));
        QVERIFY(in(messages(), "control-log-line"));
        QVERIFY(in(audit, r.owner_account().toStdString()));
        QVERIFY(std::ranges::any_of(r.script.http.seen, [&](const auto &sent) {
            return tt::param(sent.form, "code") == std::optional(std::string(12, 'q'));
        }));

        const auto state = [](const std::string &from) {
            return tt::param(tt::decode_params(from.substr(from.find('?') + 1)), "state").value();
        };
        const auto session = r.image("subathon_account_sessions").at(0);
        for (const auto &value :
             {address, pasted, state(address), refused, SetupRig::pasted(refused), state(refused),
              std::string(12, 'q'), std::string("at-1"), std::string("rt-1"), second,
              session.at(2).toByteArray().toStdString(),
              session.at(2).toByteArray().toHex().toStdString()})
            for (const auto &texts : {r.replies, messages(), audit})
                QVERIFY(!value.empty() && !in(texts, value));
        QVERIFY(r.clean());
    }
    void H34() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        QVERIFY(r.configured(r.first));
        const auto address = r.started();
        QVERIFY(!address.empty());
        const int exchanges = r.exchanges();
        QCOMPARE(r.state(second)["attempt"].toObject(), attempt("waiting"));
        QCOMPARE(r.completed(SetupRig::pasted(address), second), "unknown_state");
        QCOMPARE(r.exchanges(), exchanges);
        QCOMPARE(r.state(second)["attempt"].toObject(), attempt("waiting"));
        QVERIFY(r.state()["attempt"].toObject() == attempt("waiting", address));
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.completed(SetupRig::pasted(address)), "");
        QCOMPARE(r.state(second), r.linked(r.revision(), r.loginMarker));
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }
    void H35() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QVERIFY(!before.isEmpty());
        QVERIFY(r.ask(SetupRig::post_json(begin_path, body_of({{"expected_revision", before}}),
                                          r.auth())) == invalid);
        for (const auto &wrong : {QJsonValue("true"), QJsonValue(1), QJsonValue()})
            QVERIFY(r.start(before, wrong) == invalid);
        for (const auto &wrong : {std::string(), callback, callback + "#state=a"})
            QVERIFY(r.complete(before, wrong) == invalid);
        const auto prefix = callback + "?state=";
        const auto limit = prefix + std::string(2048 - prefix.size(), 'a');
        const auto over = r.complete(before, limit + "a");
        QVERIFY(over.starts_with("HTTP/1.1 413 ") &&
                over.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        QCOMPARE(r.calls.load(), 0);
        QCOMPARE(r.completed(limit), "unknown_state");
        QCOMPARE(r.revision(), SetupRig::next(before));
        QCOMPARE(r.calls.load(), 0);
        QVERIFY(r.clean());
    }
    void H36() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const std::string other(64, 'b'), old(64, 'c'), absent(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", now);
        r.session(old, r.owner_account(), now - 300001);
        const auto before = r.revision();
        for (const auto &[who, reply] : {std::pair{absent, unauthorized}, {other, forbidden}}) {
            QVERIFY(r.start(before, false, who) == reply);
            QVERIFY(r.complete(before, callback + "?state=a", who) == reply);
        }
        QCOMPARE(r.state(), r.expected(before, "ready", command("done")));
        const auto address = r.started(false, old);
        QVERIFY(!address.empty());
        r.link(r.user, r.loginMarker);
        QCOMPARE(r.completed(SetupRig::pasted(address), old), "");
        QCOMPARE(r.state(), r.linked(r.revision(), r.loginMarker));
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }
    // §§1 and 2: which 400 means what, and a repeat after a lost answer.
    void H37() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        QVERIFY(r.configured(r.first));
        const auto before = r.revision();
        const auto broken = failure("HTTP/1.1 400 Bad Request", "invalid_json");
        for (const auto &[path, name, value] :
             {std::tuple{begin_path, "replace_account", QJsonValue(false)},
              {complete_path, "address", QJsonValue("a?b")}}) {
            const QJsonObject fields{
                {"expected_revision", before}, {name, value}, {"operation_id", "01"}};
            const auto whole = body_of(fields);
            QVERIFY(r.ask(SetupRig::post_json(path, whole.substr(0, whole.size() - 1), r.auth())) ==
                    broken);
            QVERIFY(r.ask(SetupRig::post_json(path, whole, r.auth())) == invalid);
        }
        (void)r.start(before); // this answer is lost
        QVERIFY(r.start(before) == conflict);
        const auto own = r.settled();
        QVERIFY(!own.isEmpty());
        QVERIFY(r.start(before) == conflict);
        auto seen = r.expected(SetupRig::next(before), "ready", command("done", {}, "start"));
        seen["attempt"] = attempt("waiting");
        QCOMPARE(r.state(second), seen);
        QVERIFY(r.hide(own["attempt"].toObject()["address"].toString().toStdString()) > 0);
        QVERIFY(r.clean());
    }
    void H38() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto address = r.started();
        QVERIFY(!address.empty());
        const auto usual = r.script.http.on_exchange;
        r.script.http.on_exchange = [](const auto &) { throw std::runtime_error("synthetic"); };
        QCOMPARE(r.completed(SetupRig::pasted(address)), "store_failed");
        r.script.http.on_exchange = usual;
        const auto next = r.started();
        QVERIFY(!next.empty());
        QVERIFY(r.hide(address) > 0 && r.hide(next) > 0);
        QVERIFY(r.clean());
    }
    void H39() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.revision();
        QCOMPARE(r.state(), r.expected(before, "none", {}));
        QVERIFY(r.configured(r.first));
        QVERIFY(!r.console_attempt().empty());
        QVERIFY(r.configured(r.first)); // the facts read after it know the attempt
        QCOMPARE(r.state(),
                 r.expected(SetupRig::next(SetupRig::next(before)), "ready", command("done")));
        QVERIFY(r.clean());
    }
    // An attempt expires on time in the state read, also while Twitch keeps the authorization
    // thread busy.
    void H40() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first));
        const auto address = r.started();
        QVERIFY(!address.empty());
        const auto before = r.revision(), running = SetupRig::next(before);
        r.answer();
        r.gate->armed = true;
        QVERIFY(r.enter(before, r.first) == SetupRig::accepted(running));
        QVERIFY(r.held());
        auto shown = r.expected(running, "checking", command("running"));
        r.tick = 599999;
        shown["attempt"] = attempt("waiting", address);
        QVERIFY(r.state() == shown);
        r.tick = 600000;
        shown["attempt"] = attempt("expired");
        QVERIFY(r.state() == shown);
        r.open();
        shown = r.expected(running, "ready", command("done"));
        shown["attempt"] = attempt("expired");
        QVERIFY(r.settled() == shown);
        const int exchanges = r.exchanges();
        QCOMPARE(r.completed(SetupRig::pasted(address)), "attempt_expired");
        QCOMPARE(r.exchanges(), exchanges);
        QVERIFY(r.hide(address) > 0);
        QVERIFY(r.clean());
    }

    // --- #1652, the StreamElements token
    // ------------------------------------------------------------------
    void H41() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seRevision(), one = SetupRig::next(before), two = SetupRig::next(one);
        QVERIFY(before.toULongLong() >= 1 && before.toULongLong() <= (1ULL << 62));
        const auto example = [](const char *name, const QString &revision) {
            auto body = example978(name);
            body["revision"] = revision;
            return body;
        };
        QCOMPARE(r.seState(), example("streamelements-setup-none", before));
        const auto twitch = r.state();
        QVERIFY(r.seEnter(before, r.seA) == SetupRig::accepted(one));
        QCOMPARE(r.seState(), example("streamelements-setup-stored", one)); // before the next load
        QVERIFY(r.opens(r.seA) && !r.opens(r.seB));
        QVERIFY(r.seEnter(one, r.seB) == SetupRig::accepted(two));
        QCOMPARE(r.seState(), example("streamelements-setup-stored", two));
        QVERIFY(r.opens(r.seB) && !r.opens(r.seA));
        QCOMPARE(r.stored().size(), 1);
        QTRY_VERIFY(r.statusOf(1)["linked"] == true);
        QCOMPARE(r.seState(), example("streamelements-setup-stored", two));
        QCOMPARE(r.state(), twitch);
        QVERIFY(r.audited().isEmpty());
        QVERIFY(r.seClean());
    }
    void H42() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", now);
        r.session(old, r.owner_account(), now - 300001);
        const auto before = r.seRevision();
        QVERIFY(!before.isEmpty());
        // The current revision, then another one: a refusal of the caller is never a 409.
        for (const auto &revision : {before, SetupRig::next(before)}) {
            QVERIFY(r.seEnter(revision, r.seA, unknown) == unauthorized);
            QVERIFY(r.seEnter(revision, r.seA, other) == forbidden);
            QVERIFY(r.seEnter(revision, r.seA, old) == sign_in_again);
        }
        QVERIFY(r.ask(request("GET", se_state_path, {})) == unauthorized);
        QVERIFY(r.ask(request("GET", se_state_path, bearer(other))) == forbidden);
        QCOMPARE(r.seState(old), SetupRig::seExpected(before, "none"));
        QVERIFY(r.stored().isEmpty());
        QVERIFY(r.seEnter(before, r.seA) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.opens(r.seA));
        QVERIFY(r.seClean());
    }
    // §2: the checks inside the unit, which the transport hides, with a clock of their own.
    void H43() {
        SetupRig r;
        QVERIFY(r.listen());
        constexpr qint64 signed_in = 1000000, last_fresh = signed_in + 299999;
        const std::string other(64, 'b'), own(64, 'c');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", signed_in);
        r.session(own, r.owner_account(), signed_in);
        using enum pg::milestone::Access;
        const auto enter = [&](const std::string &who, qint64 at, const QString &revision,
                               const std::string &value, bool pinned = true, bool commit = true) {
            FixedClock clock{at};
            se1652::Request request;
            request.expected_revision = revision.toULongLong();
            request.token_size = value.size();
            std::ranges::copy(value, request.token.begin());
            const auto digest = std::get<AccountSessionDigest>(prepare_account_session(who));
            se1652::Outcome out;
            const auto unit =
                commit ? account_sessions_fixture::run : account_sessions_fixture::outcome;
            unit(*r.writer, [&](SqliteWorkContext c) -> QVariant {
                auto s = c.begin();
                out = se1652::enter(pinned, s, {"I", digest}, clock, r.consoles->token_setup(),
                                    request);
                commit ? s.commit() : s.rollback();
                return 1;
            });
            return std::pair(out.access, out.entry);
        };
        const auto before = r.seRevision(), one = SetupRig::next(before);
        QVERIFY(enter(own, last_fresh, before, r.seA) == std::pair(permit, se1652::Entry::staged));
        QVERIFY(r.opens(r.seA));
        const auto stored = r.stored();
        for (const auto &revision : {one, before}) {
            QVERIFY(enter(own, last_fresh + 1, revision, r.seB) ==
                    std::pair(permit, se1652::Entry::sign_in));
            QVERIFY(enter(other, last_fresh, revision, r.seB).first == denied);
            QVERIFY(enter(own, last_fresh, revision, r.seB, false).first == unavailable);
        }
        QVERIFY(enter(own, last_fresh, before, r.seB) ==
                std::pair(permit, se1652::Entry::conflict));
        QVERIFY(r.stored() == stored);
        QCOMPARE(r.seRevision(), one);
        // §3: a staged write that is not committed.
        QVERIFY(r.seStored(r.seA));
        const auto kept = r.stored();
        const auto two = SetupRig::next(one);
        QVERIFY(enter(own, last_fresh, two, r.seB, true, false) ==
                std::pair(permit, se1652::Entry::staged));
        QCOMPARE(r.seState(), SetupRig::seExpected(SetupRig::next(two), "stored"));
        QVERIFY(enter(own, last_fresh, two, r.seB) == std::pair(permit, se1652::Entry::conflict));
        QVERIFY(r.stored() == kept);
    }
    void H44() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seRevision();
        QVERIFY(!before.isEmpty());
        const QJsonObject valid{{"expected_revision", before}, {"token", "abc"}};
        const auto with = [&](const char *name, QJsonValue v) {
            auto fields = valid;
            fields[name] = v;
            return body_of(fields);
        };
        const auto without = [&](const char *name) {
            auto fields = valid;
            fields.remove(name);
            return body_of(fields);
        };
        std::vector<std::string> bodies{"[]", without("token"), without("expected_revision"),
                                        with("operation_id", "01"), with("token", 1)};
        for (const auto &wrong : {QString(), QString("a b"), QString("a") + QChar(0x7f),
                                  QString("a") + QChar(0xe9), QString("a\n")})
            bodies.push_back(with("token", wrong));
        for (const auto &wrong : {QJsonValue(1), QJsonValue("0"), QJsonValue("0" + before),
                                  QJsonValue("9223372036854775808")})
            bodies.push_back(with("expected_revision", wrong));
        for (const auto &body : bodies)
            QVERIFY(r.sePost(body) == invalid);
        const auto over = r.seEnter(before, std::string(2049, 'j'));
        QVERIFY(over.starts_with("HTTP/1.1 413 ") &&
                over.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
        QCOMPARE(r.seState(), SetupRig::seExpected(before, "none"));
        QVERIFY(r.stored().isEmpty());
        const std::string limit = "!~" + std::string(2046, 'j');
        QVERIFY(r.seEnter(before, limit) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.opens(limit));
        QVERIFY(!r.disclosed(limit) && r.seClean());
    }
    void H45() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), QDateTime::currentMSecsSinceEpoch());
        const auto before = r.seRevision();
        QVERIFY(!before.isEmpty());
        const auto whole =
            body_of({{"expected_revision", before}, {"token", QString::fromStdString(r.seA)}});
        QVERIFY(r.sePost(whole.substr(0, whole.size() - 1)) == broken_json);
        QVERIFY(r.stored().isEmpty());
        (void)r.sePost(whole); // this answer is lost
        const auto stored = r.stored();
        QCOMPARE(stored.size(), 1);
        QVERIFY(r.sePost(whole) == conflict);
        QVERIFY(r.sePost(whole, second) == conflict);
        QVERIFY(r.stored() == stored && r.opens(r.seA));
        const auto shown = SetupRig::seExpected(SetupRig::next(before), "stored");
        QCOMPARE(r.seState(), shown);
        QCOMPARE(r.seState(second), shown);
        QVERIFY(r.seClean());
    }
    void H46() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seRevision();
        QVERIFY(r.seStored(r.seA) && r.seStored(r.seB));
        const auto newest = SetupRig::next(SetupRig::next(before));
        QVERIFY(r.seEnter(before, r.seA) == conflict);
        QVERIFY(r.opens(r.seB));
        QVERIFY(r.restart());
        const auto restarted = r.seRevision();
        QVERIFY(!restarted.isEmpty() && restarted != newest);
        QVERIFY(r.seEnter(newest, r.seA) == conflict);
        QVERIFY(r.opens(r.seB));
        QCOMPARE(r.seState(), SetupRig::seExpected(restarted, "stored"));
        QVERIFY(r.seClean());
    }
    void H47() {
        SetupRig r(false);
        QVERIFY(r.listen());
        QVERIFY(r.seStored(r.seA) && r.startTimer());
        QTRY_VERIFY(r.statusOf(1)["health"] == "connected");
        QVERIFY(r.statusOf(1)["linked"] == true);
        const auto intact = r.stored();
        const auto refused = [&] {
            const auto before = r.seRevision();
            const auto stored = r.stored();
            QVERIFY(r.seEnter(before, r.seB) == conflict);
            QCOMPARE(r.seState(), SetupRig::seExpected(before, "unreadable"));
            QVERIFY(r.stored() == stored);
            QCOMPARE(r.statusOf(1)["linked"], QJsonValue(QJsonValue::Null));
        };
        // Damaged while the server runs: only the refused write can notice it.
        r.damage();
        QVERIFY(r.stored() != intact);
        refused();
        if (QTest::currentTestFailed())
            return;
        // The connection with the old token goes on, and its health still follows it.
        QVERIFY(r.statusOf(1)["health"] == "connected");
        r.se.lose();
        QTRY_VERIFY(r.statusOf(1)["health"] != "connected");
        for (const auto *key : {"key", "wrong"}) {
            QVERIFY(r.restart(key));
            QCOMPARE(r.seState()["token"].toString(), "unreadable");
            refused();
            if (QTest::currentTestFailed())
                return;
            QVERIFY(r.statusOf(1)["linked"].isNull());
            r.sql_unit("UPDATE main.subathon_provider_credentials SET record=?",
                       {intact.at(0).at(1)});
        }
        // Control: the intact record with its own key.
        QVERIFY(r.restart());
        QVERIFY(r.seStored(r.seB) && r.opens(r.seB));
        QVERIFY(r.seClean());
    }
    void H48() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seRevision();
        QVERIFY(!before.isEmpty());
        QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n");
        QTRY_COMPARE(r.seState(), SetupRig::seExpected(before, "stored"));
        QVERIFY(r.opens(r.jwt));
        QVERIFY(r.seEnter(before, r.seA) == SetupRig::accepted(SetupRig::next(before)));
        QVERIFY(r.opens(r.seA));
        QCOMPARE(r.stored().size(), 1);
        QVERIFY(r.seClean());
    }
    // A replacement ends the connection with the old token.
    void H49() {
        SetupRig r(false);
        QVERIFY(r.listen());
        QVERIFY(r.seStored(r.seA) && r.startTimer());
        QTRY_VERIFY(r.statusOf(1)["health"] == "connected");
        r.hold = true;
        const int sends = r.sends;
        QVERIFY(r.seStored(r.seB));
        bool connected = false;
        const auto shows = [&](const char *name, QJsonValue value) {
            const auto now = r.statusOf(1);
            connected = connected || now["health"] == "connected";
            return now[name] == value;
        };
        QVERIFY(QTest::qWaitFor([&] { return shows("linked", true) && r.sends > sends; }, 10000));
        QVERIFY(shows("linked", true) && !connected);
        r.hold = false;
        QVERIFY(r.seStored(r.seA));
        QTRY_VERIFY(r.statusOf(1)["health"] == "connected");
        QVERIFY(r.seClean());
    }
    void H50() {
        SetupRig r(false);
        QVERIFY(r.listen());
        const auto before = r.seRevision();
        QVERIFY(!before.isEmpty());
        const auto enter = [&] { return r.ending(r.seText(before, r.seA), &r.replies); };
        // The writer refuses: its queue is full.
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(enter(), refused_at_once);
        QVERIFY(queue.drain());
        QVERIFY(r.stored().isEmpty());
        QCOMPARE(r.seState(), SetupRig::seExpected(before, "none"));
        // The acknowledgement of the commit is lost, which also stops the writer.
        r.lose_next_commit();
        QCOMPARE(enter(), closed_at_once);
        const auto stored = r.stored();
        QCOMPARE(stored.size(), 1);
        QCOMPARE(enter(), refused_at_once);
        QVERIFY(r.stored() == stored);
        QVERIFY(r.seClean());
    }
    void H51() {
        SetupRig r;
        const auto both = [&] {
            return r.ask(request("GET", se_state_path, r.auth())) == unavailable &&
                   r.seEnter("1", r.seA) == unavailable;
        };
        QVERIFY(both());
        QVERIFY(r.listen());
        QVERIFY(r.seStored(r.seB));
        const auto stored = r.stored();
        bool stopped = false;
        r.consoles->stop([&] { stopped = true; });
        QVERIFY(both());
        QTRY_VERIFY(stopped);
        QVERIFY(both());
        QVERIFY(r.stored() == stored);
        QVERIFY(r.seClean());
    }
    void H52() {
        channel978 = false;
        SetupRig r;
        channel978 = true;
        const QJsonObject neutral{{"configured", false}, {"revision", "1"}, {"token", "unknown"}};
        QCOMPARE(r.seState(), neutral);
        QVERIFY(r.seEnter("1", r.seA) == unavailable);
        r.consoles->listen({"--credential-key", r.keys.filePath("key")}, [](auto) {});
        QTRY_VERIFY(r.consoles->status().state == pg::IntakeState::admitted);
        QCOMPARE(r.seState(), neutral);
        QVERIFY(r.seEnter("1", r.seA) == unavailable);
        QVERIFY(r.stored().isEmpty());
        QVERIFY(r.seClean());
    }
    // §5: a whole run with success and every refusal.
    void H53() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first)); // this pair writes an audit row
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", now);
        r.session(old, r.owner_account(), now - 300001);
        const std::string refused(24, 'h'), spaced = std::string(12, 'n') + ' ' + refused,
                                            over(2049, 'm');
        QVERIFY(r.seStored(r.seA) && r.seStored(r.seB) && r.opens(r.seB));
        const auto before = r.seRevision();
        QVERIFY(r.seEnter(before, spaced) == invalid);
        QVERIFY(r.sePost("{\"token\":\"" + refused + '"') == broken_json);
        QVERIFY(r.seEnter(before, over).starts_with("HTTP/1.1 413 "));
        QVERIFY(r.seEnter(before, refused, unknown) == unauthorized);
        QVERIFY(r.seEnter(before, refused, other) == forbidden);
        QVERIFY(r.seEnter(before, refused, old) == sign_in_again);
        QVERIFY(r.seEnter(SetupRig::next(before), refused) == conflict);
        QVERIFY(r.client("streamelements-jwt", r.jwt + "\n") == "stored\n" && r.opens(r.jwt));
        r.damage();
        QVERIFY(r.seEnter(before, refused) == conflict);
        QCOMPARE(r.seState(), SetupRig::seExpected(before, "unreadable"));

        // Positive controls: each of the three places is searched and can show a value.
        qInfo("control-%s", "log-line");
        const auto in = [](const auto &texts, std::string_view value) {
            return std::ranges::any_of(
                texts, [&](const auto &text) { return text.find(value) != std::string::npos; });
        };
        std::vector<std::string> audit;
        for (const auto &row : r.audited())
            for (const auto &cell : row)
                audit.push_back(cell.toByteArray().toStdString());
        std::vector<std::string> entries;
        for (const auto &row : seRows(r))
            for (const auto &cell : row)
                entries.push_back(cell.toByteArray().toStdString());
        QVERIFY(in(r.replies, "unreadable"));
        QVERIFY(in(messages(), "control-log-line"));
        QVERIFY(in(audit, r.owner_account().toStdString()));
        QVERIFY(in(entries, r.owner_account().toStdString()));
        for (const auto &value : {r.seA, r.seB, r.jwt, refused, spaced, over})
            for (const auto &texts : {r.replies, messages(), audit, entries})
                QVERIFY(!in(texts, value));
        QVERIFY(r.seClean());
    }
    // The shipped server: 503 without a key, then one token that survives a restart.
    void H54() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot() && r.libraryOwner() && r.signIn());
        const std::string value(24, 'j');
        const auto read = [&] { return r.wire(request("GET", se_state_path, r.auth())); };
        // The body of an exact 200, otherwise empty.
        const auto shown = [&] {
            const auto reply = read();
            const auto body = payload(reply);
            return reply.bytes == ok_reply(body) ? QJsonDocument::fromJson(bytes_of(body)).object()
                                                 : QJsonObject{};
        };
        const auto enter = [&](const QString &revision) {
            const auto body = body_of(
                {{"expected_revision", revision}, {"token", QString::fromStdString(value)}});
            return r.wire(SetupRig::post_json(se_enter_path, body, r.auth())).bytes;
        };
        QVERIFY(read().bytes == unavailable && enter("1") == unavailable);
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        const auto key = keys.filePath("key");
        credential_test_support::KeyFixture::write(QFile::encodeName(key));
        const auto reboot = [&] {
            r.closeReader();
            return r.shutdown() && r.boot(true, key, [&] {
                return r.diagnostics.contains("listening 127.0.0.1:") &&
                       QFileInfo::exists(QDir(r.run).filePath("streamelements.sock"));
            });
        };
        QVERIFY(reboot());
        QTRY_COMPARE(shown()["token"].toString(), "none");
        const auto before = shown()["revision"].toString();
        QVERIFY(enter(before) == SetupRig::accepted(SetupRig::next(before)));
        QCOMPARE(shown()["token"].toString(), "stored");
        QVERIFY(reboot());
        QJsonObject after;
        QTRY_VERIFY((after = shown())["token"] == "stored");
        const auto revision = after["revision"].toString();
        QVERIFY(revision.toULongLong() >= 1 && revision.toULongLong() <= (1ULL << 62));
        QVERIFY(revision != before && revision != SetupRig::next(before));
        QVERIFY(r.shutdown());
        r.diagnostics += r.server.process.readAllStandardError();
        QVERIFY(!r.diagnostics.contains(bytes_of(value)));
    }
    // http-api-v1 §5 (#1694): every command of the Host's writer path, each with a valid body.
    void H55() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto revision = r.revision();
        QVERIFY(!revision.isEmpty());
        const auto lines = r.auth();
        const auto get = [&](std::string_view path) { return request("GET", path, lines); };
        const auto send = [&](std::string_view path, std::string_view body) {
            return SetupRig::post_json(path, body, lines);
        };
        constexpr auto link =
            R"({"overlay":"timer","operation_id":"0a01","expected_revision":"0"})"sv;
        const std::vector<std::string> commands{
            get("/api/v1/milestones/progress"),
            get("/api/v1/milestones/details"),
            get("/api/v1/setup/status"),
            get("/api/v1/setup/time"),
            get("/api/v1/setup/rules"),
            send("/api/v1/setup/rules/try", R"({"bits":"100"})"),
            send("/api/v1/setup/rules/draft",
                 R"({"bits":"100","configuration_ref":"01","kind":"remove","index":"0"})"),
            send("/api/v1/setup/rules/save",
                 R"({"configuration_ref":"01","kind":"remove","index":"0","operation_id":"01",)"
                 R"("expected_revision":"0"})"),
            get("/api/v1/setup/milestones"),
            send("/api/v1/setup/milestones/save",
                 R"({"operation_id":"01","configuration_ref":"01","expected_revision":"0",)"
                 R"("kind":"remove","milestone_ref":"6d31"})"),
            get("/api/v1/providers/status"),
            get(state_path),
            get(se_state_path),
            send("/api/v1/setup/trial", R"({"bits":"100"})"),
            send(enter_path, body_of({{"expected_revision", revision},
                                      {"client_id", "cid-A"},
                                      {"client_secret", QString::fromStdString(r.first)}})),
            send(begin_path,
                 body_of({{"expected_revision", revision}, {"replace_account", false}})),
            send(complete_path, body_of({{"expected_revision", revision},
                                         {"address", QString::fromStdString(callback + "?a")}})),
            r.seText(r.seRevision(), r.seA),
            send(check_path, body_of({{"token", QString::fromStdString(sample_token)}})),
            get(timer_path),
            send(start_path, start_body),
            send(pause_path, pause_body),
            get("/api/v1/overlay-links"),
            send("/api/v1/overlay-links/issue", link),
            send("/api/v1/overlay-links/revoke", link),
            send("/api/v1/setup/time/save",
                 R"({"initial_main_ms":"1000","maximum_main_ms":null,"hard_end_utc_ms":null,)"
                 R"("end_mode":"grace","grace_duration_ms":"0","grace_reuse":"fresh",)"
                 R"("operation_id":"0a01","expected_revision":"0"})"),
            send(logoutPath, "{}")};
        // The row counts of every table, the timer head among them, and the rows of the others.
        const auto store = [&] {
            return std::tuple(r.snapshot(), r.image("subathon_account_sessions"),
                              r.image("subathon_overlay_grants"), r.stored(), r.history(),
                              r.audited());
        };
        const auto before = store();
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QStringList endings, expected;
        for (const auto &text : commands) {
            const auto name = QString::fromStdString(text.substr(0, text.find(" HTTP"))) + ": ";
            endings.append(name + r.ending(text));
            expected.append(name + refused_at_once);
        }
        QVERIFY(queue.drain());
        QCOMPARE(endings, expected);
        QCOMPARE(endings.size(), 27);
        QVERIFY(store() == before);
        QVERIFY(r.wire(get(state_path)).bytes.starts_with("HTTP/1.1 200 "));
    }
    // The first unit takes the last place in the queue and the Start takes it over, so the
    // unit that follows is refused while the Start still waits.
    void H56() {
        SetupRig r(false);
        const auto start = SetupRig::post_json(start_path, start_body, r.auth());
        Filler queue(*r.program);
        const auto capacity = queue.fill();
        QVERIFY(capacity > 1 && queue.drain());
        QCOMPARE(queue.fill(capacity - 1), capacity - 1);
        Socket client(r.port());
        client.write(start);
        QCOMPARE(client.ending(), closed_at_once);
        QVERIFY(queue.drain());
        QTRY_COMPARE(r.count("subathon_app_head"), 1);
        QVERIFY(r.wire(start).bytes == ok_reply(R"({"disposition":"already_started"})"));
        QCOMPARE(r.count("subathon_app_head"), 1);
    }
    // The timer contract promises outcome_unknown (S11), so no close replaces it.
    void H57() {
        SetupRig r(false);
        QVERIFY(r.listen() && !r.seRevision().isEmpty());
        r.lose_next_commit();
        QVERIFY(r.wire(SetupRig::post_json(start_path, start_body, r.auth())).bytes ==
                failure("HTTP/1.1 503 Service Unavailable", "outcome_unknown"));
        QCOMPARE(r.count("subathon_app_head"), 1);
        // The Host has not seen that the writer stopped.
        QCOMPARE(r.ending(request("GET", se_state_path, r.auth())), refused_at_once);
    }
    void H58() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto revision = r.revision();
        QVERIFY(!revision.isEmpty());
        const int calls = r.calls;
        r.lose_next_commit();
        QCOMPARE(r.ending(SetupRig::post_json(
                     enter_path,
                     body_of({{"expected_revision", revision},
                              {"client_id", "cid-A"},
                              {"client_secret", QString::fromStdString(r.first)}}),
                     r.auth())),
                 closed_at_once);
        r.drain(); // a command that was handed over ends here
        QVERIFY(r.calls == calls && r.exchanges() == 0);
    }
    void H59() {
        SetupRig r(false);
        r.lose_next_commit();
        QCOMPARE(r.ending(request("GET", "/api/v1/providers/status", r.auth())), closed_at_once);
    }
    // The second command still waits in the Host when the first one stops the writer.
    void H60() {
        SetupRig r(false);
        QVERIFY(r.listen());
        const auto first = r.seText(r.seRevision(), r.seA);
        const auto open = [&] { return r.serving->host()->inspect().associations; };
        const auto pump = [&](std::uint64_t count) {
            QDeadlineTimer limit(5000);
            while (open() != count && !limit.hasExpired())
                QCoreApplication::processEvents();
            return open() == count;
        };
        QVERIFY(pump(0));
        r.lose_next_commit();
        Filler queue(*r.program); // these works do not commit
        QCOMPARE(queue.fill(100), 100);
        Socket a(r.port()), b(r.port());
        a.write(first);
        QVERIFY(pump(1));
        b.write(request("GET", se_state_path, r.auth()));
        QVERIFY(pump(2)); // both are in the Host, so the first has not ended
        queue.stop();
        QCOMPARE(a.ending(), closed_at_once);
        QCOMPARE(b.ending(), refused_at_once);
        QCOMPARE(r.stored().size(), 1);
    }
    // The refusal carries the correlation and leaves the connection to the client.
    void H61() {
        SetupRig r(false);
        QVERIFY(r.listen());
        auto text = r.seText(r.seRevision(), r.seA, "X-Subathon-Correlation-Id: 0a1b\r\n");
        constexpr auto close = "Connection: close\r\n"sv;
        text.erase(text.find(close), close.size());
        constexpr auto body = R"({"code":"unavailable","correlation_id":"0a1b"})"sv;
        const auto refusal =
            "HTTP/1.1 503 Service Unavailable\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\nConnection: keep-alive\r\nCache-Control: no-store\r\n"
            "Content-Type: application/json\r\n"
            "X-Content-Type-Options: nosniff\r\n\r\n" +
            std::string(body);
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        Socket client(r.port());
        client.write(text);
        client.pump(refusal.size());
        QCOMPARE(bytes_of(client.got.bytes), bytes_of(refusal));
        QVERIFY(client.ms < 2500 && !client.got.closed);
        QVERIFY(queue.drain());
        client.write(request("GET", se_state_path, r.auth()));
        client.pump();
        QVERIFY(client.got.closed && client.got.bytes.starts_with("HTTP/1.1 200 "));
        QVERIFY(r.stored().isEmpty());
    }
    void H62() {
        SetupRig r(false);
        QVERIFY(r.listen());
        const auto before = r.seRevision();
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        {
            Socket gone(r.port());
            gone.write(r.seText(before, r.seA));
        }
        // The review routes use no Host unit. This answer comes after the end of that command.
        QCOMPARE(r.ending(SetupRig::post_json("/api/v1/review/list", R"({"after_receipt_id":null})",
                                              r.auth())),
                 refused_at_once);
        QTRY_COMPARE(r.serving->host()->inspect().associations, 0);
        QVERIFY(queue.drain());
        QCOMPARE(r.seState(), SetupRig::seExpected(before, "none"));
        QVERIFY(r.stored().isEmpty());
    }

    // --- #1688, the audit rows of the token
    void H63() {
        AuditRig r;
        QVERIFY(r.put(r.seA) && r.put(r.seB) && r.put(r.seB));
        QCOMPARE(r.audit(), "");
        QVERIFY(r.audited().isEmpty() && r.seClean());
    }
    // The time is the one of the unit's clock, and without a time nothing is stored.
    void H64() {
        AuditRig r;
        FixedClock clock{1299999};
        QVERIFY(r.unit(clock, r.seA) == se1652::Entry::staged);
        r.rows = {{entered, r.owner, 1299999, 1299999}};
        QCOMPARE(r.audit(), "");
        const auto before = r.seRevision();
        const auto kept = seRows(r);
        OnceClock once{1299999};
        QVERIFY(r.unit(once, r.seB) == se1652::Entry::unavailable);
        QCOMPARE(r.audit(), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(r.opens(r.seA));
        QCOMPARE(r.seRevision(), before);
    }
    void H65() {
        AuditRig r;
        QVERIFY(r.console() && r.put(r.seA) && r.console());
        QCOMPARE(r.audit(), "");
        QVERIFY(r.seClean());
    }
    void H66() {
        AuditRig r;
        const auto stale = r.seRevision();
        QVERIFY(r.put(r.seA));
        const auto now = r.seRevision();
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", utc_now());
        r.session(old, r.owner, utc_now() - 300001);
        QVERIFY(r.seEnter(now, r.seB, unknown) == unauthorized);
        QVERIFY(r.seEnter(now, r.seB, other) == forbidden);
        QVERIFY(r.seEnter(now, r.seB, old) == sign_in_again);
        QVERIFY(r.seEnter(stale, r.seB) == conflict);
        QVERIFY(r.sePost("{\"token\":\"" + r.seB + '"') == broken_json);
        QVERIFY(r.seEnter(now, std::string(2049, 'k')).starts_with("HTTP/1.1 413 "));
        QCOMPARE(r.audit(), "");
        QVERIFY(r.opens(r.seA) && r.seClean());
    }
    void H67() {
        AuditRig r;
        FixedClock clock{1000000};
        QVERIFY(r.unit(clock, r.seA, false) == se1652::Entry::staged);
        QVERIFY(r.stored().isEmpty());
        QCOMPARE(r.audit(), "");
        clock.now = 1000001;
        QVERIFY(r.unit(clock, r.seB) == se1652::Entry::staged);
        QVERIFY(r.opens(r.seB));
        r.rows = {{entered, r.owner, 1000001, 1000001}};
        QCOMPARE(r.audit(), "");
    }
    // No ordinal is left, so the row cannot be staged and the token is not stored.
    void H68() {
        AuditRig r;
        QVERIFY(r.put(r.seA));
        r.sql_unit("INSERT INTO main.subathon_identity_security_audit VALUES"
                   "(X'49',9223372036854775807,'synthetic',X'01',NULL,NULL,NULL,0)");
        const auto before = r.seRevision();
        QVERIFY(r.seEnter(before, r.seB) == unavailable);
        QVERIFY(r.opens(r.seA));
        QCOMPARE(r.seRevision(), before);
        QCOMPARE(r.audit(), "");
        QVERIFY(r.seClean());
    }
    void H69() {
        AuditRig r(false);
        const auto text = r.seText(r.seRevision(), r.seA);
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(r.ending(text, &r.replies), refused_at_once);
        QVERIFY(queue.drain());
        QVERIFY(r.stored().isEmpty());
        QCOMPARE(r.audit(), "");
        QVERIFY(r.entry(r.owner, [&] { return r.ask(text).starts_with("HTTP/1.1 200 "); }));
        QVERIFY(r.opens(r.seA));
        QCOMPARE(r.audit(), "");
        QVERIFY(r.seClean());
    }
    // The lost acknowledgement of the commit also stops the writer.
    void H70() {
        AuditRig r(false);
        const auto before = r.seRevision();
        r.lose_next_commit();
        QVERIFY(r.entry(r.owner, [&] {
            return r.ending(r.seText(before, r.seA), &r.replies) == closed_at_once;
        }));
        const auto stored = r.stored();
        QCOMPARE(stored.size(), 1);
        QCOMPARE(r.audit(), "");
        const auto kept = seRows(r);
        QCOMPARE(r.ending(r.seText(SetupRig::next(before), r.seB), &r.replies), refused_at_once);
        QVERIFY(r.stored() == stored);
        QCOMPARE(r.audit(), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(r.seClean());
    }
    // The console has no revision, so its repeated command counts again.
    void H71() {
        AuditRig r;
        const auto before = r.seRevision();
        QVERIFY(r.put(r.seA));
        const auto kept = seRows(r);
        QVERIFY(r.seEnter(before, r.seA) == conflict);
        QCOMPARE(r.audit(), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(r.console() && r.console());
        QCOMPARE(r.audit(), "");
        QVERIFY(r.seClean());
    }
    void H72() {
        AuditRig r;
        QVERIFY(r.put(r.seA));
        r.damage();
        const auto damaged = r.stored(), kept = seRows(r);
        QVERIFY(r.seEnter(r.seRevision(), r.seB) == conflict);
        QVERIFY(r.stored() == damaged);
        QCOMPARE(r.audit(), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(r.seClean());
    }
    // A token from before this record existed: no row is invented for it.
    void H73() {
        AuditRig r;
        const auto key = std::get<CredentialKey>(
            credential_test_support::provision_path(QFile::encodeName(r.keys.filePath("key"))));
        account_sessions_fixture::run(*r.writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            const auto put = CredentialRepository(s, key).stage_put(
                {"I", ConnectorProvider::streamelements, "streamelements", InstallationSubject{},
                 "astro-jwt"},
                {reinterpret_cast<const unsigned char *>(r.seA.data()), r.seA.size()});
            require(std::holds_alternative<CredentialStaged>(put), "FIXTURE: token without a row");
            s.commit();
            return 1;
        });
        r.empty = false;
        QVERIFY(r.restart());
        for (int i = 0; i < 2; ++i)
            QCOMPARE(r.seState()["token"].toString(), "stored");
        QCOMPARE(r.audit(), "");
        QVERIFY(r.put(r.seB));
        QCOMPARE(r.audit(), "");
        const auto kept = seRows(r);
        QVERIFY(r.restart());
        QCOMPARE(r.audit(), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(r.opens(r.seB) && r.seClean());
    }
    // The shipped server.
    void H74() {
        AssemblyRig r;
        r.configure();
        QVERIFY(r.boot() && r.libraryOwner() && r.signIn());
        const auto owner = r.value("SELECT account_ref FROM subathon_accounts");
        const std::string value(24, 'j');
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        const auto key = keys.filePath("key");
        credential_test_support::KeyFixture::write(QFile::encodeName(key));
        QByteArray log;
        const auto stop = [&] {
            r.closeReader();
            const bool stopped = r.shutdown();
            log += r.diagnostics + r.server.process.readAllStandardError();
            return stopped;
        };
        const auto reboot = [&] {
            return stop() && r.boot(true, key, [&] {
                return r.diagnostics.contains("listening 127.0.0.1:") &&
                       QFileInfo::exists(QDir(r.run).filePath("streamelements.sock"));
            });
        };
        const auto shown = [&] {
            const auto reply = r.wire(request("GET", se_state_path, r.auth()));
            return QJsonDocument::fromJson(bytes_of(payload(reply))).object();
        };
        QVERIFY(reboot());
        QTRY_COMPARE(shown()["token"].toString(), "none");
        const auto revision = shown()["revision"].toString();
        const auto body =
            body_of({{"expected_revision", revision}, {"token", QString::fromStdString(value)}});
        const auto from = utc_now();
        QVERIFY(r.wire(SetupRig::post_json(se_enter_path, body, r.auth())).bytes ==
                SetupRig::accepted(SetupRig::next(revision)));
        const std::vector<Entered> rows{{entered, owner, from, utc_now()}};
        QCOMPARE(seAudit(r, rows), "");
        const auto kept = seRows(r);
        QVERIFY(reboot());
        QTRY_COMPARE(shown()["token"].toString(), "stored");
        QCOMPARE(seAudit(r, rows), "");
        QCOMPARE(seKept(r, kept), "");
        QVERIFY(stop());
        QVERIFY(log.contains("listening 127.0.0.1:") && !log.contains(bytes_of(value)));
    }
    // The other readers of the table pass over the new rows.
    void H75() {
        AuditRig r;
        const auto links = [&] {
            return r.wire(request("GET", "/api/v1/overlay-links", r.auth())).bytes;
        };
        constexpr auto issue =
            R"({"overlay":"timer","operation_id":"0a01","expected_revision":"0"})"sv;
        QVERIFY(r.wire(SetupRig::post_json("/api/v1/overlay-links/issue", issue, r.auth()))
                    .bytes.starts_with("HTTP/1.1 200 "));
        const auto link = links();
        QVERIFY(link.starts_with("HTTP/1.1 200 ") &&
                link.find(R"("overlay":"timer","state":"active")") != std::string::npos);
        const auto setup = [&] {
            const auto digest = std::get<AccountSessionDigest>(prepare_account_session(r.token));
            FixedClock clock{utc_now()};
            auto result = OwnerSetup::unavailable;
            account_sessions_fixture::run(*r.writer, [&](SqliteWorkContext c) -> QVariant {
                auto s = c.begin();
                result = provision_owner_permissions(s, {"I", digest}, {}, clock,
                                                     *r.program->configuration(), "synthetic", 1);
                s.commit();
                return 1;
            });
            return result;
        };
        QVERIFY(setup() == OwnerSetup::already_provisioned);
        QVERIFY(r.put(r.seA) && r.console());
        QCOMPARE(r.audit(), "");
        QVERIFY(links() == link);
        QVERIFY(setup() == OwnerSetup::already_provisioned);
        QVERIFY(r.seClean());
    }

    // --- #1844: the address that the server makes, and which services take part
    // ----------------------------------------------------
    void H76_data() {
        QTest::addColumn<bool>("deployed");
        QTest::addColumn<bool>("keyed");
        QTest::newRow("sample") << true << true;
        QTest::newRow("H77") << false << true;
        QTest::newRow("H85") << true << false;
    }
    // The shipped server and the shipped sample, each a process of its own.
    void H76() {
        QFETCH(bool, deployed);
        QFETCH(bool, keyed);
        AssemblyRig r;
        r.config = read978(API_009A_SAMPLE);
        r.writeOnce(r.file, r.config);
        QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
        const auto key = keys.filePath("key");
        credential_test_support::KeyFixture::write(QFile::encodeName(key));
        const auto missing = "Twitch setup unavailable (missing installation_callback_url)";
        const auto socket = [&] { return QFileInfo::exists(QDir(r.run).filePath("twitch.sock")); };
        QVERIFY(r.boot(deployed, keyed ? key : QString(), [&] {
            return r.diagnostics.contains("listening 127.0.0.1:") &&
                   (r.diagnostics.contains(missing) ||
                    (keyed ? socket() : r.diagnostics.contains("providers.unavailable")));
        }));
        const auto lines = [&](const char *line) { return r.diagnostics.split('\n').count(line); };
        if (!deployed) {
            QVERIFY(r.diagnostics.contains("auth.unavailable:"));
            QCOMPARE(lines(missing), 1);
            QVERIFY(!socket() && !r.diagnostics.contains("localhost"));
            constexpr auto offer =
                R"({"supported_versions":["api.v1"],"required_capabilities":[]})"sv;
            QVERIFY(r.wire(post("/api/v1/negotiate", offer, false)).bytes ==
                    ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
            return;
        }
        QVERIFY(r.libraryOwner() && r.signIn());
        const auto read = [&] { return r.wire(request("GET", state_path, r.auth())); };
        const auto shown = [&] {
            return QJsonDocument::fromJson(bytes_of(payload(read()))).object();
        };
        if (!keyed) {
            QCOMPARE(QString::fromStdString(status_line(read())),
                     "HTTP/1.1 503 Service Unavailable");
            QVERIFY(read().bytes == unavailable);
            QVERIFY(r.wire(AssemblyRig::post_json(
                               begin_path,
                               body_of({{"expected_revision", "1"}, {"replace_account", false}}),
                               r.auth()))
                        .bytes == unavailable);
            QCOMPARE(services(r), "not_available twitch true null unknown "
                                  "streamelements false null unknown");
            QCOMPARE(lines("Twitch setup unavailable (missing credential key)"), 1);
            QCOMPARE(lines("providers.unavailable"), 1);
            QVERIFY(!socket());
        } else {
            QCOMPARE(shown()["callback_address"].toString("null"), QString::fromStdString(made));
            QTRY_COMPARE(shown()["application"].toString(), "none");
            const auto last = shown();
            const auto revision = last["revision"].toString().toULongLong();
            QVERIFY(revision >= 1 && revision <= (1ULL << 62));
            QCOMPARE(last, (QJsonObject{{"revision", QString::number(revision)},
                                        {"application", "none"},
                                        {"link", no_link},
                                        {"attempt", attempt("none")},
                                        {"callback_address", QString::fromStdString(made)},
                                        {"last_command", {}}}));
            QCOMPARE(services(r), "not_available twitch true false setup_required "
                                  "streamelements false null unknown");
            QVERIFY(socket());
            // No check, prompt, warning or socket without any StreamElements input (#1817, H106).
            QTRY_COMPARE(lines("server.ready"), 1);
            QCOMPARE(r.diagnostics.count("StreamElements"), 0);
            QVERIFY(!QFileInfo::exists(QDir(r.run).filePath("streamelements.sock")));
        }
        QCOMPARE(lines(missing), 0);
        QVERIFY(!r.count("subathon_provider_credentials") &&
                !r.count("subathon_twitch_management_audit"));
        r.closeReader();
        QVERIFY(r.shutdown() && read978(r.file) == r.config);
    }
    void H78_data() {
        QTest::addColumn<QByteArray>("authority");
        QTest::addColumn<QByteArray>("file");
        QTest::addColumn<std::string>("address");
        const auto sample = read978(API_009A_SAMPLE);
        const QByteArray longest = QByteArray(63, 'a') + '.' + QByteArray(63, 'b') + '.' +
                                   QByteArray(63, 'c') + '.' + QByteArray(61, 'd');
        const std::string own = "https://Other.example:8443/Mix%2fCase/";
        auto named = sample;
        named.replace("\"providers\": {",
                      "\"providers\": {\"twitch\":{\"installation_callback_url\":\"" +
                          bytes_of(own) + "\"},");
        QTest::newRow("made") << QByteArray("timer.example") << sample << made;
        QTest::newRow("longest") << longest << sample
                                 << "https://" + longest.toStdString() + "/twitch";
        QTest::newRow("explicit") << QByteArray("timer.example") << named << own;
    }
    void H78() {
        QFETCH(QByteArray, authority);
        QFETCH(QByteArray, file);
        QFETCH(std::string, address);
        AssemblyRig r;
        r.writeOnce(r.file, file);
        const auto now = launch1844(r, parsed978(r, authority), false);
        QCOMPARE(now.address.value_or("absent"), address);
        QCOMPARE(address.size(), authority.size() == 253 ? 268U : address.size());
    }
    // An installation that ran without a deployment, then under two public addresses.
    void H80_data() {
        QTest::addColumn<int>("revision");
        QTest::addColumn<QByteArray>("twitch");
        QTest::newRow("revision 1") << 1 << QByteArray();
        QTest::newRow("empty") << 2 << QByteArray("\"twitch\": {}, ");
        QTest::newRow("revision 3") << 3 << QByteArray();
    }
    void H80() {
        QFETCH(int, revision);
        QFETCH(QByteArray, twitch);
        AssemblyRig r;
        auto file = read978(API_009A_SAMPLE);
        file.replace("\"revision\": 2", "\"revision\": " + QByteArray::number(revision));
        file.replace("\"providers\": {", "\"providers\": {" + twitch);
        r.writeOnce(r.file, file);
        const auto first =
            launch1844(r, std::get<pg::Launch>(pg::split_launch(r.launchArgs())), false);
        QVERIFY(!first.address && first.installation == "I" && first.file == file);
        for (const QByteArray site : {"timer.example", "second.example"}) {
            QVERIFY(r.stop());
            const auto now = launch1844(r, parsed978(r, site), false);
            QCOMPARE(now.address.value_or("absent"), "https://" + site.toStdString() + "/twitch");
            QVERIFY(now.reference == first.reference && now.installation == "I" &&
                    now.file == file && read978(r.file) == file);
        }
    }
    void H82() {
        MadeRig r;
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        const auto before = r.revision();
        exchange(r);
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(r.revision(), SetupRig::next(SetupRig::next(SetupRig::next(before))));
        QVERIFY(r.seStored(r.seA) && r.startTimer());
        QTRY_COMPARE_WITH_TIMEOUT(services(r), both_services, 10000);
        QCOMPARE(r.sources(), both_sources);
        QCOMPARE(r.count("subathon_contributions"), 0);
        QCOMPARE(MadeRig::said(), 0);
        QVERIFY(r.seClean());
    }
    // The Start comes when the owner can already read that the first link succeeded, but the
    // authorization thread has not refreshed its facts yet. The event waits for the refresh.
    void H90() {
        std::unique_ptr<QObject> worker; // lives on the authorization thread, ends after it
        QSemaphore stopped, link, refresh;
        MadeRig r(false, true);
        const auto leave = qScopeGuard([&] {
            link.release();
            refresh.release();
        });
        r.script.http.on_exchange = [&, next = r.script.http.on_exchange](const auto &request) {
            if (!worker)
                worker = std::make_unique<QObject>();
            next(request);
        };
        // Queues a stop of that thread until `until` is released.
        const auto stop = [&](QSemaphore &until) {
            return QMetaObject::invokeMethod(
                worker.get(),
                [&] {
                    stopped.release();
                    until.acquire();
                },
                Qt::QueuedConnection);
        };
        const auto stands = [&] {
            return QTest::qWaitFor([&] { return stopped.tryAcquire(); }, 10000);
        };
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.seStored(r.seA));
        QTRY_VERIFY(r.consoles->providers().token == true);
        QVERIFY(r.configured(r.first));
        const auto address = r.started();
        const auto before = r.revision(), completed = SetupRig::next(before);
        r.link(r.user, r.loginMarker);
        // While the thread stands, the completion and the second stop are queued in this order. The
        // completion queues the refresh, so it always comes after the second stop.
        QVERIFY(worker && stop(link) && stands());
        QVERIFY(r.complete(before, SetupRig::pasted(address)) == SetupRig::accepted(completed));
        QVERIFY(stop(refresh));
        link.release();
        QCOMPARE(r.settled(), r.linked(completed, r.loginMarker));
        QVERIFY(stands());
        QVERIFY(r.idle() && r.sources() == no_source && r.startTimer());
        QTRY_VERIFY(r.consoles->intake().reason == pg::IntakeReason::missing_identity ||
                    r.sources() != no_source);
        QCOMPARE(r.sources(), no_source);
        QVERIFY(r.waits());
        refresh.release();
        QTRY_COMPARE_WITH_TIMEOUT(services(r), both_services, 10000);
        QCOMPARE(r.sources(), both_sources);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QCOMPARE(MadeRig::said(), 0);
        QVERIFY(r.seClean());
    }
    // Without a Twitch link StreamElements runs alone.
    void H84() {
        MadeRig r(false, true);
        startAlone(r);
        if (QTest::currentTestFailed())
            return;
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QVERIFY(!r.tw.id && !MadeRig::said() && r.seClean());
    }
    // A link during that event joins it: StreamElements reconnects once and nothing counts twice.
    void H86() {
        MadeRig r(false, true);
        startAlone(r);
        if (QTest::currentTestFailed())
            return;
        const QPointer<QObject> live = r.se.port.load();
        const int closes = r.closes, opened = r.se.opens, closed = r.se.closes;
        QVERIFY(live);
        CHECKED(linkLive(r));
        QTRY_COMPARE(services(r), both_services);
        QCOMPARE(MadeRig::said(), 0);
        QCOMPARE(MadeRig::joins(), "1 0");
        const QPointer<QObject> next = r.se.port.load();
        const auto same = [&] {
            return !live && next && next == r.se.port.load() && r.closes == closes + 1 &&
                   r.se.closes == closed + 1 && r.se.opens == opened + 1 && r.tw.opens == 1;
        };
        QVERIFY(same());
        using enum streamelements_astro::Status;
        QVERIFY(r.tip(1, admitted) && r.tip(2, retry));
        QVERIFY(same());
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.sources(), "streamelements:room-1:1 (1 of 2)"); // the first policy stays
        r.reopen();
        QVERIFY(r.listen());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "linked twitch token tips", 10000);
        QTRY_VERIFY(r.consoles->setup().read({})->link == twitch::GrantState::healthy);
        QVERIFY(r.tip(1, retry));
        QCOMPARE(r.drivers(), "linked twitch token tips");
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.sources(), "streamelements:room-1:1 (1 of 2)");
        QCOMPARE(r.gaps(), "1 1");
        QVERIFY(r.tw.id);
        QCOMPARE(MadeRig::said(), 0);
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // Both take part. After a restart only Twitch waits until the stored link is confirmed.
    void H87() {
        using enum streamelements_astro::Status;
        MadeRig r(false, true);
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.join() && r.seStored(r.seA) && r.startTimer());
        QTRY_COMPARE_WITH_TIMEOUT(services(r), both_services, 10000);
        QCOMPARE(r.sources(), both_sources);
        r.reopen();
        r.gate->armed = true;
        r.beginListen();
        // The load of the link needs this thread, so it cannot have returned yet.
        QCOMPARE(r.drivers(), "- - - -");
        QVERIFY(r.idle());
        QCOMPARE(r.sources(), both_sources);
        QVERIFY(r.listened() && r.held());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), unlinked_on, 10000);
        QCOMPARE(r.consoles->intake().state, pg::IntakeState::committed);
        QVERIFY(r.consoles->setup().read({})->link == twitch::GrantState::uncertain);
        QVERIFY(r.consoles->providers().grant.consent == Consent::unknown);
        QVERIFY(r.statusOf(0)["linked"].isNull() && !r.tw.id);
        QCOMPARE(r.sources(), both_sources);
        const Unmoved still{r};
        QVERIFY(r.tip(1, admitted) && still());
        r.open();
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "linked twitch token tips", 10000);
        QVERIFY(still() && r.tip(2, retry));
        QCOMPARE(r.gaps(), "1 1");
        QCOMPARE(r.sources(), both_sources);
        QCOMPARE(MadeRig::said(), 0);
    }
    // A link that exists but cannot be used at the Start: the event waits for it.
    void H88_data() {
        QTest::addColumn<bool>("heals");
        QTest::newRow("unverified") << true;
        QTest::newRow("sign_in_again") << false;
    }
    void H88() {
        QFETCH(bool, heals);
        // Each native listener needs its own process.
        if (const auto args = QCoreApplication::arguments(); !args.value(1).contains(':')) {
            QCOMPARE(QProcess::execute(args[0], {QString("H88:") + QTest::currentDataTag()}), 0);
            return;
        }
        MadeRig r;
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.configured(r.first));
        const auto to = r.started();
        r.link(r.user, r.loginMarker);
        if (heals)
            r.script.http.fail(SetupRig::Endpoint::validate, tt::TransportFailure::not_sent);
        r.validates(heals ? r.user : std::string(9, '8'));
        QCOMPARE(r.completed(SetupRig::pasted(to)), "");
        QVERIFY(r.seStored(r.seA));
        r.tick = 3600000;
        QTRY_COMPARE_WITH_TIMEOUT(r.state()["link"].toObject()["state"].toString(),
                                  heals ? "unverified" : "link_again", 10000);
        QVERIFY(r.startTimer() && r.waits());
        QCOMPARE(services(r), QString("not_available twitch true %1 unknown "
                                      "streamelements true true unknown")
                                  .arg(heals ? "true" : "false"));
        if (heals) {
            r.tick = 7200000;
            QTRY_COMPARE_WITH_TIMEOUT(services(r), both_services, 10000);
            QCOMPARE(r.sources(), both_sources);
        } else {
            QVERIFY(r.waits());
        }
        QCOMPARE(MadeRig::said(), 0);
    }
    // Control: with an address in the server file the event always waits for the link.
    void H89() {
        MadeRig r(true);
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), "https://example.test/privatecb");
        QVERIFY(r.seStored(r.seA) && r.startTimer() && r.waits());
        QCOMPARE(services(r), "not_available twitch true false setup_required "
                              "streamelements true true unknown");
        QCOMPARE(r.fresh(), "https://example.test/privatecb");
        QVERIFY(r.seClean());
    }

    // --- #1924, Twitch joins the running event
    // -------------------------------------------------------------------------------
    // A tip arrives directly before the change. The old intake finishes it before the join.
    void H120() {
        std::vector<QString> order;
        bool clean = false; // nothing opened and the tip counted under policy 2, at the join
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens, closed = r.se.closes;
        r.hooks.before_healthy_update = [&] {
            if (r.healthy++)
                return;
            r.send();
            const auto seen = r.consoles->intake().astro;
            const bool held =
                seen && !seen->completions && seen->admission &&
                *seen->admission == streamelements_intake::DeliveryAdmission{StorageError::none};
            order.push_back(held && r.se.closes == closed ? "admitted" : "not admitted");
        };
        r.hooks.before_recovery = [&](auto next) {
            order.push_back("recovery");
            next();
        };
        r.hooks.reached = [&](pg::IntakeHooks::Step step) {
            using enum pg::IntakeHooks::Step;
            order.push_back(step == delivered ? "delivered" : step == retired ? "retired" : "join");
            if (step == joining)
                clean =
                    r.credited() && r.history() == alone_set && r.se.opens == opened && !r.tw.opens;
        };
        r.hook();
        CHECKED(linkLive(r));
        CHECKED(connects(r, joined_set));
        QCOMPARE(order, (std::vector<QString>{"admitted", "delivered", "retired", "recovery",
                                              "join", "retired", "recovery"}));
        QVERIFY(clean);
        QVERIFY(r.se.closes == closed + 1 && r.se.opens == opened + 1 && r.tw.opens == 1);
        QVERIFY(r.tip(1, streamelements_astro::Status::retry));
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // Both take part from the Start. A new token during the recovery waits for its end.
    void H121() {
        MadeRig r(false, true);
        r.hooks.before_recovery = [&](auto next) { r.paused = next; };
        r.hook();
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.join() && r.seStored(r.seA));
        QTRY_VERIFY(r.consoles->providers().token == true);
        QVERIFY(r.startTimer());
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        const auto loads = r.consoles->status().loads;
        QVERIFY(r.seStored(r.seB));
        QTRY_VERIFY(r.consoles->status().loads > loads && r.consoles->providers().token == true);
        const int tips = r.se.opens, twitch = r.tw.opens;
        r.go();
        QTRY_VERIFY(r.consoles->intake().state == pg::IntakeState::committed); // the first idle
        QCOMPARE(tips, 0);
        QCOMPARE(twitch, 0);
        CHECKED(connects(r, pair_set));
        QVERIFY(r.se.opens == 1 && r.tw.opens == 1);
        QVERIFY(r.se.tokens == std::vector{r.seB});
        // After that a new token reconnects StreamElements alone, as before.
        QVERIFY(r.seStored(r.seA));
        QTRY_COMPARE(r.se.tokens.size(), 2U);
        CHECKED(connects(r, pair_set));
        QVERIFY(r.se.opens == 2 && r.se.closes == 1 && r.tw.opens == 1 && !r.tw.closes);
        QVERIFY(r.se.tokens.back() == r.seA);
        QCOMPARE(MadeRig::joins(), "0 0");
    }
    // A sub, a gift of three and Bits count from their first receipt on the live connection.
    void H122() {
        gifts978 = true;
        MadeRig r;
        CHECKED(startAlone(r));
        CHECKED(linkLive(r));
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.count("subathon_receipts"), 0);
        int total = 0;
        for (const auto &[type, fields] :
             {std::pair{"channel.subscribe", R"("tier":"1000","is_gift":false)"},
              {"channel.subscription.gift", R"("tier":"1000","total":3,"is_anonymous":false)"},
              {"channel.cheer", R"("is_anonymous":false,"bits":250)"}}) {
            using enum connector_intake::IntakeStatus;
            QVERIFY2(r.event(type, fields, committed) && r.counted(++total), type);
            const auto rows = r.snapshot();
            QVERIFY2(r.event(type, fields, exact_replay) && r.counted(total), type);
            QVERIFY2(r.snapshot() == rows, type);
        }
        QCOMPARE(r.creates(), 4);
    }
    // A tip from before the join does not count again, and a new one counts once.
    void H123() {
        using enum streamelements_astro::Status;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        QVERIFY(r.tip(1, admitted));
        CHECKED(linkLive(r));
        CHECKED(connects(r, joined_set));
        QVERIFY(r.tip(1, retry));
        QVERIFY(r.tip(2, admitted, "two", 2) && r.tip(3, retry, "two", 2));
        const auto got = r.wire(request("GET", "/api/v1/providers/status", r.auth()));
        QVERIFY(got.bytes == ok_reply(payload(got)));
        const auto shown = QJsonDocument::fromJson(bytes_of(payload(got)))["providers"];
        QCOMPARE(shown[0]["gap_count"], QJsonValue("0"));
        QCOMPARE(shown[0]["recent_gaps"], QJsonValue(QJsonArray{}));
        QCOMPARE(shown[1]["gap_count"], QJsonValue("1"));
        QCOMPARE(shown[1]["recent_gaps"], QJsonValue(QJsonArray{QJsonObject{{"reason", "restart"},
                                                                            {"started_at_ms", {}},
                                                                            {"ended_at_ms", "1000"},
                                                                            {"open", false}}}));
    }
    // The join is rolled back. StreamElements goes on alone until the next start.
    void H124() {
        int asked = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.before_commit = [&] { return ++asked > 1; };
        r.hook();
        CHECKED(linkLive(r));
        QTRY_COMPARE_WITH_TIMEOUT(MadeRig::joins(), "0 1", 10000);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), tips_on, 10000);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QCOMPARE(r.history(), alone_set);
        QCOMPARE(asked, 1);
        QVERIFY(r.se.opens == opened + 1 && !r.tw.opens);
        QCOMPARE(MadeRig::joins(), "0 1");
        r.reopen();
        QVERIFY(r.listen());
        CHECKED(connects(r, joined_set));
        QCOMPARE(asked, 2);
        QCOMPARE(MadeRig::joins(), "1 1");
        QVERIFY(r.credited() && r.tw.opens == 1);
    }
    // Nobody knows whether the join was stored. Nothing connects until a fresh start reads it.
    void H125() {
        int prepared = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.lose_commit_ack = true;
        r.hooks.join.on_prepared = [&](auto next) {
            ++prepared;
            r.paused = next;
        };
        r.hook();
        CHECKED(linkLive(r));
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        r.go();
        QTRY_VERIFY(r.consoles->intake().state == pg::IntakeState::unknown);
        QVERIFY(r.idle() && r.se.opens == opened && !r.tw.opens);
        QVERIFY(!r.consoles->intake().astro && !r.consoles->intake().twitch);
        QCOMPARE(prepared, 1);
        QCOMPARE(MadeRig::joins(), "0 0");
    }
    // The server stops directly after the join is stored. The next start finds both services.
    void H126() {
        int stored = 0, drained = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.on_prepared = [&](auto next) { r.paused = next; };
        r.hooks.join.after_commit = [&] {
            ++stored;
            r.consoles->stop([&] { ++drained; });
        };
        r.hook();
        CHECKED(linkLive(r));
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        r.go();
        QTRY_COMPARE_WITH_TIMEOUT(drained, 1, 10000);
        QVERIFY(stored == 1 && r.se.opens == opened && !r.tw.opens);
        r.reopen();
        QCOMPARE(r.history(), joined_set);
        QVERIFY(r.listen());
        CHECKED(connects(r, joined_set));
        QVERIFY(stored == 1 && r.se.opens == opened + 1 && r.tw.opens == 1);
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // Twitch is unlinked after the join. The event keeps both, and StreamElements goes on.
    void H127() {
        using enum streamelements_astro::Status;
        MadeRig r(false, true);
        CHECKED(startJoined(r));
        const Unmoved still{r};
        CHECKED(unlinks(r));
        QVERIFY(still() && r.tip(1, admitted));
        QVERIFY(r.through_writer("SELECT 1") && still());
        QCOMPARE(r.history(), joined_set);
        QCOMPARE(r.tw.opens.load(), 1);
        QCOMPARE(MadeRig::joins(), "1 0");
        r.reopen();
        QVERIFY(r.listen());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), unlinked_on, 10000);
        QVERIFY(r.consoles->setup().read({})->link == twitch::GrantState::absent);
        QVERIFY(r.tip(1, retry));
        QCOMPARE(r.gaps(), "0 1");
        QCOMPARE(r.history(), joined_set);
        QVERIFY(r.se.opens == still.opens + 1 && r.tw.opens == 1);
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // The server stops while the join is on its way: it waits for the end of the join.
    void H128() {
        int stored = 0, drained = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.on_prepared = [&](auto next) { r.paused = next; };
        r.hooks.join.after_commit = [&] { ++stored; };
        r.hook();
        CHECKED(linkLive(r));
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        r.consoles->stop([&] { ++drained; });
        QVERIFY(r.through_writer("SELECT 1"));
        QVERIFY(!drained && !stored);
        QCOMPARE(r.history(), alone_set);
        r.go();
        QTRY_COMPARE_WITH_TIMEOUT(drained, 1, 10000);
        QCOMPARE(stored, 1);
        QCOMPARE(r.history(), joined_set);
        QVERIFY(r.idle() && r.se.opens == opened && !r.tw.opens);
        QVERIFY(r.through_writer("SELECT 1") && drained == 1);
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // Control: without StreamElements the first link after the Start registers Twitch alone.
    void H129() {
        channel978 = false;
        MadeRig r;
        r.beginListen();
        QTRY_VERIFY(r.report && r.report->state == pg::IntakeState::admitted);
        QVERIFY(r.startTimer() && r.waits());
        QCOMPARE(r.mainTime(false), 3600000);
        QVERIFY(!r.tw.opens && r.join());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "linked twitch - -", 10000);
        QCOMPARE(r.history(), twitch_set);
        QVERIFY(r.tw.opens == 1 && r.creates() == 4 && !r.se.opens);
        QCOMPARE(MadeRig::said(), 0);
        QCOMPARE(MadeRig::joins(), "0 0");
    }
    // Control: the same with the link before the Start, and after a restart.
    void H130() {
        channel978 = false;
        MadeRig r;
        r.beginListen();
        QTRY_VERIFY(r.report && r.report->state == pg::IntakeState::admitted);
        QVERIFY(r.join() && r.startTimer());
        for (int lifetime = 1; lifetime <= 2; ++lifetime) {
            QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "linked twitch - -", 10000);
            QCOMPARE(r.history(), twitch_set);
            QVERIFY(r.tw.opens == lifetime && r.creates() == 4 * lifetime && !r.se.opens);
            if (lifetime == 1) {
                r.reopen();
                r.beginListen();
                QTRY_VERIFY(r.report && r.report->state == pg::IntakeState::admitted);
            }
        }
        QCOMPARE(MadeRig::joins(), "0 0");
    }
    // The Start comes while the success of the first link cannot be read yet (H90 reversed).
    void H131() {
        QSemaphore stands, leave;
        MadeRig r(false, true);
        const auto end = qScopeGuard([&] { leave.release(); });
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.seStored(r.seA));
        QTRY_VERIFY(r.consoles->providers().token == true);
        QVERIFY(r.configured(r.first));
        const auto address = r.started();
        const auto before = r.revision(), completed = SetupRig::next(before);
        r.link(r.user, r.loginMarker);
        pg::SwitchFixture::authorization(*r.consoles, [&](auto &) {
            stands.release();
            leave.acquire();
        });
        QVERIFY(QTest::qWaitFor([&] { return stands.tryAcquire(); }, 10000));
        QVERIFY(r.complete(before, SetupRig::pasted(address)) == SetupRig::accepted(completed));
        QVERIFY(r.startTimer());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "- - token tips", 10000);
        QCOMPARE(r.state()["last_command"], QJsonValue(command("running", {}, "complete")));
        QCOMPARE(r.history(), alone_set);
        QVERIFY(r.se.opens == 1 && !r.tw.opens);
        leave.release();
        QTRY_VERIFY_WITH_TIMEOUT(r.healthy, 10000);
        QCOMPARE(MadeRig::said(), 0);
        CHECKED(connects(r, joined_set));
        QVERIFY(r.se.opens == 2 && r.tw.opens == 1);
        QCOMPARE(MadeRig::joins(), "1 0");
    }
    // The server renews the sign-in while the join is on its way, for example for an older link.
    void H132() {
        int prepared = 0;
        QString kept; // the stored set at the second attempt
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        r.hooks.join.on_prepared = [&](auto next) {
            if (++prepared == 1) {
                r.paused = next;
                return;
            }
            kept = r.history();
            next();
        };
        r.hook();
        CHECKED(linkLive(r, "400"));
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        // 200 s later the sign-in ends in less than 300 s, so the server renews it.
        const int before = r.healthy;
        r.script.http.reply(SetupRig::Endpoint::token, 200,
                            R"({"access_token":"at-2","refresh_token":"rt-2"})");
        r.validates(r.user);
        r.tick = 200000;
        QTRY_VERIFY_WITH_TIMEOUT(r.healthy > before, 10000);
        QCOMPARE(r.history(), alone_set);
        QCOMPARE(MadeRig::joins(), "0 0");
        r.go();
        CHECKED(connects(r, joined_set));
        QCOMPARE(kept, alone_set);
        QCOMPARE(prepared, 2);
        QCOMPARE(MadeRig::joins(), "1 1");
    }
    // The join is rolled back, and then the set cannot be read once. The refusal stays certain.
    void H133() {
        int asked = 0, drained = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.before_commit = [&] {
            ++asked;
            return false;
        };
        r.failReads(1);
        r.hook();
        CHECKED(linkLive(r));
        QTRY_COMPARE_WITH_TIMEOUT(r.behind.size(), 1U, 10000);
        QVERIFY(r.behind[0] != pg::IntakeState::unknown);
        QTRY_COMPARE_WITH_TIMEOUT(MadeRig::joins(), "0 1", 10000);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), tips_on, 10000);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QCOMPARE(r.history(), alone_set);
        QCOMPARE(asked, 1);
        QVERIFY(r.se.opens == opened + 1 && !r.tw.opens);
        QCOMPARE(MadeRig::joins(), "0 1");
        // The next lifetime connects StreamElements until the stored link is confirmed, and then it
        // tries again. It stops while the read keeps failing.
        r.failReads(1000);
        r.reopen();
        r.gate->armed = true;
        QVERIFY(r.listen() && r.held());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "- - token tips", 10000);
        QCOMPARE(r.se.opens, opened + 2);
        r.open();
        QTRY_VERIFY_WITH_TIMEOUT(r.behind.size() > 1, 10000);
        r.consoles->stop([&] { ++drained; });
        QTRY_COMPARE_WITH_TIMEOUT(drained, 1, 10000);
        QCOMPARE(asked, 2);
        QCOMPARE(MadeRig::joins(), "0 1");
        QCOMPARE(r.history(), alone_set);
        QVERIFY(r.idle() && r.se.opens == opened + 2 && !r.tw.opens);
    }
    // The join is stored, and then the set cannot be read once. No intake starts without it.
    void H134() {
        int built = 0;
        MadeRig r(false, true);
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.before_recovery = [&](auto next) {
            ++built;
            next();
        };
        r.failReads(1);
        r.hook();
        CHECKED(linkLive(r));
        QTRY_COMPARE_WITH_TIMEOUT(r.behind.size(), 1U, 10000);
        QCOMPARE(int(r.behind[0]), int(pg::IntakeState::inert)); // there is none
        CHECKED(connects(r, joined_set));
        QCOMPARE(MadeRig::joins(), "1 0");
        QCOMPARE(r.gaps(), "0 1");
        QCOMPARE(built, 2); // the one that joined and the one with both
        QVERIFY(r.se.opens == opened + 1 && r.tw.opens == 1);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
    }
    // The sign-in is healthy just before the first idle turn, and Qt does not know it yet. It leads
    // to one attempt, not to one before and one after the notification.
    void H135() {
        QSemaphore stands, leave, published;
        int asked = 0, built = 0;
        bool ahead = false; // the sign-in was readable, and its notification waited
        MadeRig r(false, true);
        const auto end = qScopeGuard([&] { leave.release(2); });
        r.hooks.join.before_commit = [&] {
            ++asked;
            return false;
        };
        r.hooks.before_recovery = [&](auto next) {
            if (built++)
                next();
            else
                r.paused = next;
        };
        r.hooks.before_first_idle = [&] {
            if (built > 1)
                return;
            leave.release();
            ahead = published.tryAcquire(1, 10000) && !r.healthy;
        };
        r.hook();
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.seStored(r.seA));
        QTRY_VERIFY(r.consoles->providers().token == true);
        QVERIFY(r.configured(r.first));
        const auto address = r.started();
        const auto before = r.revision(), completed = SetupRig::next(before);
        r.link(r.user, r.loginMarker);
        // The worker waits before the link, and again between the link and its notification.
        const auto wait = [&](auto &) {
            stands.release();
            leave.acquire();
        };
        pg::SwitchFixture::authorization(*r.consoles, wait);
        QVERIFY(QTest::qWaitFor([&] { return stands.tryAcquire(); }, 10000));
        QVERIFY(r.complete(before, SetupRig::pasted(address)) == SetupRig::accepted(completed));
        pg::SwitchFixture::authorization(*r.consoles, wait);
        QVERIFY(r.startTimer());
        QTRY_VERIFY_WITH_TIMEOUT(r.paused, 10000);
        QCOMPARE(r.history(), alone_set);
        leave.release();
        QVERIFY(QTest::qWaitFor([&] { return stands.tryAcquire(); }, 10000));
        pg::SwitchFixture::authorization(*r.consoles, [&](auto &) { published.release(); });
        QCOMPARE(r.healthy, 0);
        r.go();
        QTRY_VERIFY_WITH_TIMEOUT(r.healthy, 10000);
        QVERIFY(ahead);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), tips_on, 10000);
        QCOMPARE(asked, 1);
        QCOMPARE(MadeRig::joins(), "0 1");
        QCOMPARE(r.history(), alone_set);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QVERIFY(asked == 1 && !r.tw.opens);
        QCOMPARE(MadeRig::joins(), "0 1");
    }
    // The server renews the sign-in. The worker reports the new pair at once and again later, and
    // both reports together lead to one attempt.
    void H136() {
        QSemaphore stands, leave;
        int asked = 0;
        bool handled = false;
        MadeRig r(false, true);
        const auto end = qScopeGuard([&] { leave.release(); });
        CHECKED(startAlone(r));
        const int opened = r.se.opens;
        r.hooks.join.before_commit = [&] {
            ++asked;
            return false;
        };
        r.hook();
        CHECKED(linkLive(r, "400"));
        QTRY_COMPARE_WITH_TIMEOUT(MadeRig::joins(), "0 1", 10000);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), tips_on, 10000);
        QVERIFY(asked == 1 && r.se.opens == opened + 1);
        QCOMPARE(r.history(), alone_set);
        // As in H132, but Twitch's answer waits. The call then stands behind the first report, and
        // before the later one, which the end of the old sign-in posts.
        const int before = r.healthy, tokens = r.script.http.count(SetupRig::Endpoint::token);
        r.script.http.reply(SetupRig::Endpoint::token, 200,
                            R"({"access_token":"at-2","refresh_token":"rt-2"})");
        r.validates(r.user);
        r.gate->armed = true;
        r.tick = 200000;
        QVERIFY(r.held());
        pg::SwitchFixture::authorization(*r.consoles, [&](auto &) {
            stands.release();
            leave.acquire();
        });
        // The new pair is stored in an event of the writer. Qt stays in that event until the call
        // runs, so the new pair is published before Qt handles the end of the old sign-in.
        AfterWrite filter(stands);
        r.writer->installEventFilter(&filter);
        r.open();
        QVERIFY(QTest::qWaitFor([&] { return filter.stood; }, 10000));
        r.writer->removeEventFilter(&filter);
        QCOMPARE(r.script.http.count(SetupRig::Endpoint::token), tokens + 1);
        QTRY_COMPARE_WITH_TIMEOUT(MadeRig::joins(), "0 2", 10000);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), tips_on, 10000);
        QCOMPARE(asked, 2);
        leave.release();
        pg::SwitchFixture::authorization(*r.consoles, [&](auto &) {
            QMetaObject::invokeMethod(qApp, [&] { handled = true; }, Qt::QueuedConnection);
        });
        QTRY_VERIFY_WITH_TIMEOUT(handled, 10000);
        QCOMPARE(r.healthy, before + 1);
        QCOMPARE(r.drivers(), tips_on);
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        QCOMPARE(asked, 2);
        QCOMPARE(MadeRig::joins(), "0 2");
        QCOMPARE(r.history(), alone_set);
        QVERIFY(r.se.opens == opened + 2 && !r.tw.opens);
    }
    // --- #1817, a token is checked and nothing is saved
    // ------------------------------------------------------------------
    // Without an Account ID in the server file, as soon as the provider setup is ready.
    void H91() {
        channel978 = false;
        MadeRig r;
        r.beginListen();
        QTRY_VERIFY(r.report && r.report->state == pg::IntakeState::admitted);
        QVERIFY(checking.sent.empty() && !r.sends && !r.se.port);
        QCOMPARE(r.begin(), "pending");
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        const auto nonce = checking.subscribed(sample_token);
        QVERIFY(!nonce.empty());
        checking.text(SetupRig::answer(nonce, SetupRig::named("Ab_9-")));
        const auto got = r.polled();
        const auto revision = QJsonDocument::fromJson(got.toUtf8())["revision"].toString();
        QVERIFY(revision.toULongLong() >= 1 && revision.toULongLong() <= (1ULL << 62));
        QCOMPARE(got, SetupRig::accepts("Ab_9-", revision, "null"));
        QCOMPARE(r.polled(), got);
        QCOMPARE(r.seState(),
                 (QJsonObject{{"configured", false}, {"revision", "1"}, {"token", "unknown"}}));
        QVERIFY(r.seEnter("1", sample_token) == unavailable);
        QVERIFY(r.stored().isEmpty());
    }
    // Before the Start any channel may answer, and the one of the server file stays.
    void H92() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seState();
        QCOMPARE(r.answered(SetupRig::named("room-2")), r.accepts("room-2"));
        QCOMPARE(r.answered(SetupRig::named("room-1")), r.accepts("room-1"));
        QCOMPARE(r.seState(), before);
        QCOMPARE(r.program->configuration()->streamelements_channel_id.value_or(""), "room-1");
        QVERIFY(r.stored().isEmpty());
    }
    void H93() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto valid = "," + SetupRig::named("room-1");
        const std::string refused = R"("error":"err_unauthorized")";
        QCOMPARE(r.answered(refused), SetupRig::only("refused"));
        QCOMPARE(r.answered(refused + valid), SetupRig::only("refused"));
        for (const std::string error :
             {R"("err_internal_error")", R"("err_deadline_exceeded")", R"("rate_limit_exceeded")",
              R"("err_bad_request")", R"("invalid_message_type")", R"("apricot")", "null"})
            QVERIFY2(r.answered("\"error\":" + error + valid) == SetupRig::only("invalid_reply"),
                     error.c_str());
        for (const auto *text : {"err_", "rate_limit", "message_type", "apricot", "room-1"})
            QVERIFY2(!r.disclosed(text), text);
    }
    void H94() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto data = [](const std::string &members) { return R"("data":{)" + members + '}'; };
        const std::string topic = R"("topic":"channel.tips")", room = R"("room":"room-1")",
                          good = data(topic + ',' + room), nonce = R"("nonce":"$")",
                          type = R"("type":"response")";
        const std::vector<std::tuple<const char *, std::string, const char *>> frames{
            {"no JSON", "{" + type, "invalid_reply"},
            {"duplicate", "{" + type + "," + type + "," + nonce + "," + good + "}",
             "invalid_reply"},
            {"over 256 KiB",
             "{" + type + "," + nonce + "," + good + ",\"pad\":\"" + std::string(262144, 'a') +
                 "\"}",
             "invalid_reply"},
            {"no type", "{" + nonce + "," + good + "}", "invalid_reply"},
            {"type number", R"({"type":1,)" + nonce + "," + good + "}", "invalid_reply"},
            {"no nonce", "{" + type + "," + good + "}", "invalid_reply"},
            {"empty nonce", "{" + type + R"(,"nonce":"",)" + good + "}", "invalid_reply"},
            {"nonce number", "{" + type + R"(,"nonce":1,)" + good + "}", "invalid_reply"},
            {"no data", "{" + type + "," + nonce + "}", "invalid_reply"},
            {"data text", "{" + type + "," + nonce + R"(,"data":"room-1"})", "invalid_reply"},
            {"no topic", "{" + type + "," + nonce + "," + data(room) + "}", "invalid_reply"},
            {"other topic",
             "{" + type + "," + nonce + "," + data(R"("topic":"channel.tip",)" + room) + "}",
             "invalid_reply"},
            {"room number", "{" + type + "," + nonce + "," + data(topic + R"(,"room":1)") + "}",
             "invalid_reply"},
            {"no room", "{" + type + "," + nonce + "," + data(topic) + "}", "missing_channel"},
            {"empty room", "{" + type + "," + nonce + "," + data(topic + R"(,"room":"")") + "}",
             "missing_channel"}};
        for (const auto &[name, frame, state] : frames) {
            const auto got = r.judged([&](const std::string &sent) {
                auto text = frame;
                if (const auto at = text.find('$'); at != std::string::npos)
                    text.replace(at, 1, sent);
                return text;
            });
            QVERIFY2(got == SetupRig::only(state), name);
        }
        // Control: the same parts together.
        QCOMPARE(r.answered(good), r.accepts("room-1"));
    }
    void H95() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string longest(256, 'Z');
        for (const auto &id : {std::string("a"), longest})
            QCOMPARE(r.answered(SetupRig::named(id)), r.accepts(id));
        for (const auto &id :
             {longest + 'Z', std::string("a b"), std::string("a/b"), std::string("a\\u0001"),
              std::string("\u00e9"), sample_token, "x" + sample_token + "x"})
            QVERIFY2(r.answered(SetupRig::named(id)) == SetupRig::only("invalid_reply"),
                     id.c_str());
        // A short entry can be a word of every answer. That is no echo.
        QCOMPARE(r.begin("channel"), "pending");
        const auto nonce = checking.subscribed("channel");
        QVERIFY(!nonce.empty());
        checking.text(SetupRig::answer(nonce, SetupRig::named("room-1")));
        QCOMPARE(r.polled(), r.accepts("room-1"));
        // The token beside a valid room.
        QCOMPARE(r.answered(R"("data":{"topic":"channel.tips","room":"room-1","token":")" +
                            sample_token + R"("})"),
                 SetupRig::only("invalid_reply"));
        QVERIFY(!r.disclosed(sample_token) && !r.disclosed(longest + 'Z'));
    }
    // Each phase has 10000 ms. At that moment the deadline wins over the alarm, over the event that
    // was awaited and over a read.
    void H96() {
        SetupRig r;
        QVERIFY(r.listen());
        for (int phase = 0; phase < 3; ++phase)
            for (int last = 0; last < 3; ++last) {
                const auto from = checking.now += 100000;
                QCOMPARE(r.begin(), "pending");
                QVERIFY(phase == 0 || checking.opened());
                const auto nonce = phase == 2 ? checking.welcomed(sample_token) : std::string();
                QVERIFY(phase != 2 || !nonce.empty());
                const auto commands = checking.sent.size();
                const auto id =
                    std::get<ws978::Open>(checking.sent[commands - (phase == 2 ? 2 : 1)]).id;
                const auto wake = checking.wake;
                const auto sink = checking.sink;
                const auto awaited = [&] {
                    if (phase == 0)
                        sink(ws978::Opened{id});
                    else
                        sink(ws978::Text{
                            id, phase == 1 ? R"({"type":"welcome"})"
                                           : SetupRig::answer(nonce, SetupRig::named("room-1"))});
                };
                QVERIFY(checking.at == from + 10000);
                checking.advance(from + 9999);
                QCOMPARE(r.polled(), SetupRig::running(r.check));
                checking.now = from + 10000;
                if (last == 0)
                    wake();
                else if (last == 1)
                    awaited();
                QCOMPARE(r.polled(), SetupRig::only("timeout"));
                awaited();
                wake();
                QCOMPARE(r.polled(), SetupRig::only("timeout"));
                QCOMPARE(checking.sent.size(), commands + 1);
                QVERIFY(checking.last<ws978::Close>());
            }
        // Late steps, while time passes during each command. Every deadline counts from the moment
        // of its step, so the three phases stay within 30000 ms.
        checking.slow = 5;
        for (const int early : {1, 0}) {
            const auto from = checking.now += 100000;
            QCOMPARE(r.begin(), "pending");
            QCOMPARE(*checking.at - from, 10000);
            checking.now = from + 9999;
            QVERIFY(checking.opened());
            QCOMPARE(*checking.at - from, 19999);
            checking.now = from + 19998;
            const auto nonce = checking.welcomed(sample_token);
            QVERIFY(!nonce.empty());
            QCOMPARE(*checking.at - from, 29998);
            checking.now = from + 29998 - early;
            checking.text(SetupRig::answer(nonce, SetupRig::named("room-1")));
            QCOMPARE(r.polled(), early ? r.accepts("room-1") : SetupRig::only("timeout"));
        }
    }
    void H97() {
        SetupRig r;
        QVERIFY(r.listen());
        QCOMPARE(r.begin(), "pending");
        checking.event(ws978::Failed{checking.last<ws978::Open>()->id, {}});
        QCOMPARE(r.polled(), SetupRig::only("lost"));
        QCOMPARE(r.begin(), "pending");
        QVERIFY(!checking.subscribed(sample_token).empty());
        checking.event(ws978::Closed{checking.id, {}});
        QCOMPARE(r.polled(), SetupRig::only("lost"));
        QCOMPARE(checking.count<ws978::Close>(), 0);
        QCOMPARE(r.answered(SetupRig::named("room-1")), r.accepts("room-1"));
        checking.event(ws978::Closed{checking.id, {}});
        QCOMPARE(r.polled(), r.accepts("room-1"));
        QCOMPARE(checking.count<ws978::Close>(), 1);
        QCOMPARE(checking.count<ws978::Open>(), 3);
    }
    // Everything else on the connection is ignored, and a tip counts nowhere.
    void H98() {
        SetupRig r;
        QVERIFY(r.listen());
        QCOMPARE(r.answered(SetupRig::named("room-1")), r.accepts("room-1"));
        const auto old = checking.sink;
        const auto former = checking.id;
        const auto before = r.snapshot();
        const auto status = r.statusOf(1);
        const auto tip = [&] {
            checking.text(R"({"type":"message","topic":"channel.tips","room":"room-1","id":"e",)"
                          R"("data":{"channel":"room-1","_id":"one","transactionId":"paid-one",)"
                          R"("createdAt":"2026-01-02T03:04:05.123Z","status":"success","donation":)"
                          R"({"amount":4.20,"currency":"EUR","user":{"username":"Viewer"}}}})");
        };
        QCOMPARE(r.begin(), "pending");
        QVERIFY(checking.opened() && checking.id != former);
        checking.text(SetupRig::answer("1", SetupRig::named("room-9")));
        const auto nonce = checking.welcomed(sample_token);
        QVERIFY(!nonce.empty());
        const auto commands = checking.sent.size();
        const auto wrong = SetupRig::answer(nonce, SetupRig::named("room-9"));
        tip();
        checking.text(R"({"type":"reconnect","data":{"reconnect_token":"again"}})");
        checking.event(ws978::Binary{checking.id});
        checking.event(ws978::Pong{checking.id});
        checking.text(R"({"type":"welcome"})");
        checking.event(ws978::Text{former, wrong});
        old(ws978::Text{checking.id, wrong});
        checking.text(SetupRig::answer(nonce + '0', SetupRig::named("room-9")));
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        QCOMPARE(checking.sent.size(), commands);
        checking.text(SetupRig::answer(nonce, SetupRig::named("room-1")));
        tip();
        QCOMPARE(r.polled(), r.accepts("room-1"));
        QCOMPARE(checking.sent.size(), commands + 1);
        QVERIFY(r.through_writer("SELECT 1").has_value());
        QVERIFY(r.snapshot() == before);
        QCOMPARE(r.statusOf(1), status);
        QVERIFY(!r.count("subathon_receipts") && !r.count("subathon_contributions"));
    }
    // One check at a time, for the session that began it.
    void H99() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), utc_now());
        QCOMPARE(r.begin(), "pending");
        const auto old = r.check;
        const auto sink = checking.sink;
        const auto wake = checking.wake;
        const auto id = checking.last<ws978::Open>()->id;
        QVERIFY(r.checkPost({{"token", "another-token"}}) == conflict);
        QVERIFY(r.poll(old, second) == conflict);
        QVERIFY(r.checkPost({{"cancel", old.c_str()}}, second) == conflict);
        QCOMPARE(r.polled(), SetupRig::running(old));
        QCOMPARE(checking.sent.size(), 1U);
        QCOMPARE(SetupRig::shown(r.checkPost({{"cancel", old.c_str()}})),
                 SetupRig::only("cancelled"));
        QCOMPARE(checking.count<ws978::Close>(), 1);
        QCOMPARE(r.begin(), "pending");
        QCOMPARE(checking.alive, 1);
        const auto commands = checking.sent.size();
        sink(ws978::Opened{id});
        sink(ws978::Text{id, R"({"type":"welcome"})"});
        wake();
        QCOMPARE(checking.sent.size(), commands);
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        QVERIFY(r.poll(old) == conflict);
        QCOMPARE(checking.alive, 1);
    }
    void H100() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string other(64, 'b'), old(64, 'c'), unknown(64, 'd');
        r.sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        r.session(other, "B", utc_now());
        r.session(old, r.owner_account(), utc_now() - 300001);
        const auto refused = [&](const QJsonObject &fields) {
            return r.checkPost(fields, unknown) == unauthorized &&
                   r.checkPost(fields, other) == forbidden &&
                   r.checkPost(fields, old) == sign_in_again;
        };
        const QJsonObject valid{{"token", sample_token.c_str()}};
        QVERIFY(refused(valid));
        QVERIFY(checking.sent.empty());
        QCOMPARE(r.begin(), "pending");
        QVERIFY(refused(valid) && refused({{"check_id", r.check.c_str()}}) &&
                refused({{"cancel", r.check.c_str()}}));
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        QCOMPARE(checking.sent.size(), 1U);
        QCOMPARE(SetupRig::shown(r.checkPost({{"cancel", r.check.c_str()}})),
                 SetupRig::only("cancelled"));
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(r.ending(SetupRig::post_json(check_path, body_of(valid), r.auth()), &r.replies),
                 refused_at_once);
        QVERIFY(queue.drain());
        QCOMPARE(checking.count<ws978::Open>(), 1);
        QVERIFY(!r.disclosed(sample_token));
    }
    void H101() {
        SetupRig r;
        const QString value = sample_token.c_str(), handle(32, '0');
        QVERIFY(r.checkPost({{"token", value}}) == unavailable);
        QVERIFY(checking.sent.empty());
        QVERIFY(r.listen());
        for (const QJsonObject &fields :
             {QJsonObject{{"token", ""}},
              {{"token", "sample token"}},
              {{"token", value}, {"expected_revision", "1"}},
              {{"token", value}, {"check_id", handle}},
              {{"token", value}, {"channel_id", "a"}},
              {{"channel_id", "a"}, {"expected_revision", "1"}},
              {{"check_id", handle}, {"expected_revision", "1"}},
              SetupRig::saving(sample_token, "0"),
              SetupRig::saving(sample_token, "9223372036854775808"),
              SetupRig::saving(sample_token, "1", ""),
              SetupRig::saving(sample_token, "1", "a b"),
              SetupRig::saving(sample_token, "1", std::string(257, 'Z')),
              {{"check_id", handle.left(31) + 'A'}}})
            QVERIFY2(r.checkPost(fields) == invalid, body_of(fields).c_str());
        const auto over = r.checkPost({{"token", QString(2049, 'j')}});
        QVERIFY(over.starts_with("HTTP/1.1 413 ") &&
                over.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
        QVERIFY(r.checkPost(SetupRig::saving(std::string(2049, 'j'), "1")) == over);
        QVERIFY(checking.sent.empty());
        QCOMPARE(r.begin(std::string(2048, 'j')), "pending");
        QVERIFY(r.checkPost({{"token", QString(4000, 'j')}}) == header_limit);
        QVERIFY(r.checkPost({{"token", QString(4096, 'j')}}).starts_with("HTTP/1.1 413 "));
        QCOMPARE(checking.sent.size(), 1U);
    }
    // The server stops while the connection opens. Its drain ends the consoles first.
    void H102() {
        channel978 = false;
        MadeRig r;
        const auto plain = qScopeGuard([] { drain978 = false; });
        drain978 = true;
        r.beginListen();
        QTRY_VERIFY(r.report && r.report->state == pg::IntakeState::admitted);
        QCOMPARE(r.begin(), "pending");
        const auto sink = checking.sink;
        const auto wake = checking.wake;
        const auto id = checking.last<ws978::Open>()->id;
        int drains = 0, alive = -1;
        r.stopped = true;
        r.serving->stop([&] {
            ++drains;
            alive = checking.alive;
        });
        QTRY_COMPARE_WITH_TIMEOUT(drains, 1, 30000);
        QCOMPARE(alive, 0);
        checking.now = 10000;
        wake();
        sink(ws978::Opened{id});
        sink(ws978::Text{id, R"({"type":"welcome"})"});
        QCoreApplication::processEvents();
        QCOMPARE(checking.sent.size(), 2U);
        QCOMPARE(checking.count<ws978::Close>(), 1);
        QCOMPARE(drains, 1);
    }
    // Nobody asks again. The deadlines end the check and forget it, and so does a sign-out.
    void H103() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e');
        r.session(second, r.owner_account(), utc_now());
        QCOMPARE(r.begin(), "pending"); // the client loses this answer
        checking.advance(10000);
        QCOMPARE(checking.count<ws978::Close>(), 1);
        QVERIFY(checking.at == 60000);
        checking.advance(60000);
        QCOMPARE(checking.alive, 0);
        QVERIFY(!checking.at);
        QVERIFY(r.poll(r.check) == conflict);

        QCOMPARE(r.begin(), "pending");
        QVERIFY(r.logout(bearer(second)) == ok_reply("{}")); // another session
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        const auto sink = checking.sink;
        const auto id = checking.last<ws978::Open>()->id;
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QCOMPARE(checking.count<ws978::Close>(), 2);
        QCOMPARE(checking.alive, 0);
        QVERIFY(r.poll(r.check) == unauthorized);
        sink(ws978::Opened{id});
        sink(ws978::Text{id, R"({"type":"welcome"})"});
        QCOMPARE(checking.count<ws978::Send>(), 0);
    }
    // As H103, for the end of a sign-in by its reference (#976), whichever sign-in asks for it.
    // The end of another one leaves the check alone.
    void H143() {
        SetupRig r;
        QVERIFY(r.listen());
        const std::string second(64, 'e'), third(64, 'd');
        r.session(second, r.owner_account(), utc_now());
        r.session(third, r.owner_account(), utc_now());
        const auto end = [&](const QByteArray &ref) {
            const auto body = "{\"session_ref\":\"" + ref.toHex().toStdString() + "\"}";
            return r.wire(SetupRig::post_json("/api/v1/sessions/end", body, r.auth())).bytes;
        };
        const auto own =
            r.value("SELECT session_ref FROM subathon_account_sessions "
                    "WHERE session_ref NOT IN (CAST('eeeeeeee' AS BLOB),CAST('dddddddd' AS BLOB))")
                .toByteArray();
        QCOMPARE(own.size(), 32);
        // The check goes with the sign-in that began it, and the next one need not wait.
        QCOMPARE(r.begin(sample_token, third), "pending");
        QCOMPARE(bytes_of(end("dddddddd")), bytes_of(ok_reply("{}")));
        QCOMPARE(checking.count<ws978::Close>(), 1);
        QCOMPARE(checking.alive, 0);
        QCOMPARE(r.begin(), "pending");
        QCOMPARE(bytes_of(end("eeeeeeee")), bytes_of(ok_reply("{}")));
        QVERIFY(r.poll(r.check, second) == unauthorized);
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        const auto sink = checking.sink;
        const auto id = checking.last<ws978::Open>()->id;
        QCOMPARE(bytes_of(end(own)), bytes_of(ok_reply("{}")));
        QCOMPARE(checking.count<ws978::Close>(), 2);
        QCOMPARE(checking.alive, 0);
        QVERIFY(r.poll(r.check) == unauthorized);
        sink(ws978::Opened{id});
        sink(ws978::Text{id, R"({"type":"welcome"})"});
        QCOMPARE(checking.count<ws978::Send>(), 0);
    }
    // After the Start the check of a replacement never touches the connection that is in use.
    void H104() {
        SetupRig r(false);
        QVERIFY(r.listen());
        QVERIFY(r.seStored(r.seA) && r.startTimer());
        QTRY_VERIFY(r.statusOf(1)["health"] == "connected");
        const auto status = r.statusOf(1);
        const QPointer<QObject> live = r.se.port.load();
        const int sends = r.sends, closes = r.closes;
        QCOMPARE(r.answered(SetupRig::named("room-1")), r.accepts("room-1"));
        QCOMPARE(r.answered(SetupRig::named("room-2")), SetupRig::only("different_after_start"));
        QVERIFY(!r.disclosed("room-2"));
        QVERIFY(live && live == r.se.port.load());
        QVERIFY(r.sends == sends && r.closes == closes);
        QCOMPARE(r.statusOf(1), status);
        QVERIFY(r.opens(r.seA));
        // A record that cannot be read does not say which token would be replaced.
        r.damage();
        QVERIFY(r.seEnter(r.seRevision(), r.seB) == conflict);
        QVERIFY(r.checkPost({{"token", sample_token.c_str()}}) == unavailable);
        QCOMPARE(checking.count<ws978::Open>(), 2);
    }
    // Whether the event has started is read once, when a check begins.
    void H105() {
        SetupRig r;
        QVERIFY(r.listen());
        const auto before = r.seState();
        QCOMPARE(before["token"].toString(), "none");
        QCOMPARE(r.begin(), "pending");
        const auto nonce = checking.subscribed(sample_token);
        QVERIFY(!nonce.empty() && r.startTimer());
        QVERIFY(r.through_writer("SELECT 1").has_value());
        const auto kept = r.snapshot();
        checking.text(SetupRig::answer(nonce, SetupRig::named("room-2")));
        QCOMPARE(r.polled(), r.accepts("room-2"));
        QVERIFY(r.snapshot() == kept && r.stored().isEmpty());
        QCOMPARE(r.count("subathon_intake_sources"), 0);
        QCOMPARE(r.seState(), before);
        const auto commands = checking.sent.size();
        QCOMPARE(SetupRig::shown(r.checkPost({{"token", sample_token.c_str()}})),
                 SetupRig::only("first_after_start"));
        QCOMPARE(checking.sent.size(), commands);
        QVERIFY(r.poll(r.check) == conflict); // the check before it is replaced
    }
    // A check writes no row, no byte and no line. Only the save does.
    void H106() {
        SetupRig r;
        QVERIFY(r.listen() && r.configured(r.first)); // this pair writes an audit row
        const auto state = r.seState();
        const auto kept = [&] {
            return std::tuple(r.snapshot(), read978(r.file), r.stored(), r.history(), seRows(r),
                              r.audited());
        };
        const auto before = kept();
        const auto lines = messages().size();
        QCOMPARE(r.answered(SetupRig::named("room-3")), r.accepts("room-3"));
        QCOMPARE(r.answered(R"("error":"err_unauthorized")"), SetupRig::only("refused"));
        QCOMPARE(r.begin(), "pending");
        checking.advance(10000);
        QCOMPARE(r.polled(), SetupRig::only("timeout"));
        QVERIFY(kept() == before);
        QCOMPARE(messages().size(), lines);
        QCOMPARE(r.seState(), state);
        // Positive controls: each place is searched and can show a value.
        qInfo("control-%s", "log-line");
        QVERIFY(r.disclosed("room-3") && r.disclosed("control-log-line") && r.written("streamer"));
        QVERIFY(!r.disclosed(sample_token) && !r.written(sample_token));
        QVERIFY(!r.written("room-3"));

        const auto revision = r.seRevision();
        const auto records = r.stored().size();
        QVERIFY(r.seEnter(revision, sample_token) == SetupRig::accepted(SetupRig::next(revision)));
        QCOMPARE(r.stored().size(), records + 1);
        QCOMPARE(seRows(r).size(), 1);
        QCOMPARE(r.seRevision(), SetupRig::next(revision));
        QVERIFY(r.opens(sample_token));
        QVERIFY(!r.disclosed(sample_token) && !r.written(sample_token));
    }

    // --- #1817, the confirmed channel is saved with its token
    // ------------------------------------------------------------------
    // From an unused installation to one counted tip, over a restart.
    void H107() {
        SaveRig r(nullptr);
        const auto shown = r.checked(r.seA);
        const auto before = QJsonDocument::fromJson(shown.toUtf8())["revision"].toString();
        QCOMPARE(shown, SetupRig::accepts("room-1", before, "null"));
        QVERIFY(before.toULongLong() >= 1 && before.toULongLong() <= (1ULL << 62));
        QCOMPARE(r.save(r.seA, before), "");
        QCOMPARE(checking.count<ws978::Send>(), 2);
        QCOMPARE(r.seState(), SetupRig::seExpected(SetupRig::next(before), "stored"));
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.in_force(), "room-1");
        QVERIFY(r.opens(r.seA) && r.starts());
        QVERIFY(r.tip(1, streamelements_astro::Status::admitted));
        r.reopen();
        QCOMPARE(r.in_force(), "room-1");
        QVERIFY(r.listen());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), "- - token tips", 10000);
        QVERIFY(r.tip(1, streamelements_astro::Status::retry));
        QCOMPARE(r.sources(), only_tips);
        QVERIFY(r.opens(r.seA));
    }
    // The saved channel wins over the one of the file.
    void H108() {
        SaveRig r("room-2");
        const auto before = r.seRevision();
        QCOMPARE(r.checked(r.seA), SetupRig::accepts("room-1", before, R"("room-2")"));
        QCOMPARE(r.in_force(), "room-2");
        QCOMPARE(r.save(r.seA, before), "");
        QVERIFY(r.starts() && r.opens(r.seA));
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.in_force(), "room-1");
    }
    // Only another channel than the newest saved one gets a row.
    void H109() {
        SaveRig r;
        const auto before = r.seRevision(), one = SetupRig::next(before), two = SetupRig::next(one);
        QCOMPARE(r.save(r.seA, before, "room-2"), "");
        QCOMPARE(r.in_force(), "room-2");
        QCOMPARE(r.save(r.seB, one), "");
        QCOMPARE(r.save(r.seA, two), "");
        QCOMPARE(r.seState(), SetupRig::seExpected(SetupRig::next(two), "stored"));
        QCOMPARE(r.sections(), "room-2 room-1");
        QCOMPARE(r.stored().size(), 1);
        QVERIFY(r.starts() && r.opens(r.seA));
        QCOMPARE(r.in_force(), "room-1");
    }
    // StreamElements names another channel than the owner confirmed.
    void H110_data() {
        QTest::addColumn<std::string>("file");
        QTest::addColumn<QByteArray>("current");
        QTest::newRow("safe") << std::string("room-1") << QByteArray(R"("room-1")");
        QTest::newRow("unsafe") << std::string("room 1") << QByteArray("null");
        QTest::newRow("token") << "x" + std::string(24, 'j') << QByteArray("null");
    }
    void H110() {
        QFETCH(std::string, file);
        QFETCH(QByteArray, current);
        if (!apart())
            return;
        SaveRig r(file.c_str());
        const auto before = r.seRevision();
        const auto pair = r.pair();
        QCOMPARE(r.match(r.seA, before, "room-1", "room-2"), "pending");
        for (int i = 0; i < 2; ++i)
            QCOMPARE(r.polled(), SetupRig::accepts("room-2", before, current));
        QCOMPARE(r.seState(), SetupRig::seExpected(before, "none"));
        QVERIFY(r.pair() == pair);
        QCOMPARE(r.in_force(), QString::fromStdString(file));
    }
    // The event starts between the answer and the read that would store.
    void H111_data() {
        QTest::addColumn<bool>("before");
        QTest::addColumn<std::string>("channel");
        QTest::addColumn<QByteArray>("state");
        QTest::newRow("empty") << false << std::string("room-1") << QByteArray("first_after_start");
        QTest::newRow("change") << true << std::string("room-2")
                                << QByteArray("different_after_start");
        QTest::newRow("again") << true << std::string("room-1") << QByteArray();
    }
    void H111() {
        QFETCH(bool, before);
        QFETCH(std::string, channel);
        QFETCH(QByteArray, state);
        if (!apart())
            return;
        SaveRig r;
        if (before)
            QCOMPARE(r.save(r.seA, r.seRevision()), "");
        const auto revision = r.seRevision();
        const auto attempt = [&] {
            QCOMPARE(r.match(r.seB, revision, channel), "pending");
            QVERIFY(before ? r.starts() : r.startTimer());
            QTRY_VERIFY(r.consoles->intake().state == pg::IntakeState::committed);
            QVERIFY(r.through_writer("SELECT 1").has_value());
            const auto pair = r.pair();
            const auto got = r.polled();
            QCOMPARE(got, state.isEmpty() ? SetupRig::saved(SetupRig::next(revision))
                                          : SetupRig::only(state));
            QVERIFY(state.isEmpty() || r.pair() == pair);
        };
        if (state.isEmpty())
            (void)r.entry(r.owner, [&] { return attempt(), true; });
        else
            attempt();
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(r.sections(), before ? "room-1" : "");
        QCOMPARE(r.in_force(), "room-1");
        QCOMPARE(r.stored().size(), before ? 1 : 0);
        QVERIFY(!before || r.opens(state.isEmpty() ? r.seB : r.seA));
        QCOMPARE(r.seRevision(), state.isEmpty() ? SetupRig::next(revision) : revision);
    }
    // After the Start a save replaces the token of the same channel only.
    void H112() {
        SaveRig r;
        const auto before = r.seRevision(), one = SetupRig::next(before), two = SetupRig::next(one);
        QCOMPARE(r.save(r.seA, before), "");
        QVERIFY(r.starts());
        QCOMPARE(r.save(r.seB, one), "");
        QTRY_VERIFY_WITH_TIMEOUT(r.statusOf(1)["health"] == "connected", 10000);
        QCOMPARE(r.sources(), only_tips);
        QVERIFY(r.opens(r.seB));
        const auto kept = r.stored();
        QCOMPARE(r.match(r.seA, two, "room-2"), "pending");
        QCOMPARE(r.polled(), SetupRig::only("different_after_start"));
        QVERIFY(r.stored() == kept);
        r.damage();
        const auto damaged = r.stored();
        QCOMPARE(r.match(r.seA, two), "pending");
        QVERIFY(r.poll(r.check) == conflict);
        QVERIFY(r.stored() == damaged);
        const auto commands = checking.sent.size();
        QVERIFY(r.checkPost({{"token", sample_token.c_str()}}) == unavailable);
        QCOMPARE(checking.sent.size(), commands);
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.in_force(), "room-1");
    }
    // A revision that has passed stores nothing, before and after the answer.
    void H113_data() {
        QTest::addColumn<bool>("section");
        QTest::newRow("save") << true;
        QTest::newRow("entry") << false;
    }
    void H113() {
        QFETCH(bool, section);
        if (!apart())
            return;
        SaveRig r;
        const std::string second(64, 'e');
        r.session(second, r.owner, utc_now());
        const auto before = r.seRevision(), one = SetupRig::next(before);
        if (section) {
            QCOMPARE(r.save(r.seB, before), "");
            const auto commands = checking.sent.size();
            QVERIFY(r.checkPost(SetupRig::saving(r.seA, before)) == conflict);
            QCOMPARE(checking.sent.size(), commands);
        } else {
            QCOMPARE(r.match(r.seA, before), "pending");
            QVERIFY(r.entry(r.owner,
                            [&] { return r.seEnter(before, r.seB) == SetupRig::accepted(one); }));
            QVERIFY(r.poll(r.check) == conflict);
            QVERIFY(r.poll(r.check) == conflict); // the first read used the token up
        }
        QCOMPARE(r.in_force(), "room-1");
        const auto kept = r.stored();
        QCOMPARE(r.match(r.seA, one, "room-2"), "pending");
        QVERIFY(r.poll(r.check, second) == conflict);
        QCOMPARE(checking.alive, 1); // the match still waits
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QCOMPARE(checking.alive, 0);
        QVERIFY(r.poll(r.check) == unauthorized);
        QVERIFY(r.poll(r.check, second) == conflict);
        QVERIFY(r.stored() == kept && r.opens(r.seB));
        QCOMPARE(r.sections(), section ? "room-1" : "");
    }
    // A match that nobody reads is given up by a cancel, by the next check or by its age.
    void H114() {
        SaveRig r;
        const auto before = r.seRevision();
        const auto pair = r.pair();
        QCOMPARE(r.match(r.seA, before, "room-2"), "pending");
        const auto commands = checking.sent.size();
        for (int i = 0; i < 2; ++i)
            QCOMPARE(SetupRig::shown(r.checkPost({{"cancel", r.check.c_str()}})),
                     SetupRig::only("cancelled"));
        QCOMPARE(r.polled(), SetupRig::only("cancelled"));
        QCOMPARE(checking.sent.size(), commands); // it is closed already

        QCOMPARE(r.match(r.seA, before, "room-2"), "pending");
        const auto old = r.check;
        QCOMPARE(r.begin(r.seB), "pending");
        QVERIFY(r.poll(old) == conflict);
        QCOMPARE(r.polled(), SetupRig::running(r.check));
        QCOMPARE(SetupRig::shown(r.checkPost({{"cancel", r.check.c_str()}})),
                 SetupRig::only("cancelled"));

        const auto from = checking.now;
        QCOMPARE(r.match(r.seA, before, "room-2"), "pending");
        QVERIFY(checking.at == from + 60000);
        checking.advance(from + 60000);
        QCOMPARE(checking.alive, 0);
        QVERIFY(r.poll(r.check) == conflict);
        QVERIFY(r.pair() == pair);
        QCOMPARE(r.seRevision(), before);
        QCOMPARE(r.in_force(), "room-1");
    }
    // The server stops before the match is read.
    void H115() {
        SaveRig r("room-2");
        const auto plain = qScopeGuard([] { drain978 = false; });
        drain978 = true;
        const auto before = r.seRevision();
        QCOMPARE(r.save(r.seA, before), "");
        QCOMPARE(r.match(r.seB, SetupRig::next(before), "room-2"), "pending");
        QVERIFY(r.stop());
        QCOMPARE(checking.alive, 0);
        r.reopen();
        QVERIFY(r.listen() && r.opens(r.seA));
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.in_force(), "room-1");
    }
    // The COMMIT is refused after everything was staged.
    void H116() {
        SaveRig r;
        const auto before = r.seRevision(), one = SetupRig::next(before);
        QCOMPARE(r.save(r.seA, before), "");
        const auto pair = r.pair();
        QCOMPARE(r.match(r.seB, one, "room-2"), "pending");
        orphan978 = true;
        QVERIFY(r.poll(r.check) == unavailable);
        QVERIFY(!orphan978 && r.pair() == pair && r.opens(r.seA));
        QCOMPARE(r.count("subathon_scene_revisions"), 0);
        QCOMPARE(r.in_force(), "room-1");
        QVERIFY(r.poll(r.check) == conflict);
        QCOMPARE(r.seRevision(), SetupRig::next(one));
        QCOMPARE(r.save(r.seB, SetupRig::next(one), "room-2"), "");
        QCOMPARE(r.sections(), "room-1 room-2");
    }
    // The COMMIT happens, and its acknowledgement is lost.
    void H117() {
        SaveRig r("room-2");
        QCOMPARE(r.match(r.seA, r.seRevision()), "pending");
        const auto text =
            SetupRig::post_json(check_path, body_of({{"check_id", r.check.c_str()}}), r.auth());
        r.lose_next_commit();
        QVERIFY(r.entry(r.owner, [&] { return r.ending(text, &r.replies) == closed_at_once; }));
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.stored().size(), 1);
        QCOMPARE(seAudit(r, r.rows), "");
        QCOMPARE(r.ending(request("GET", se_state_path, r.auth()), &r.replies), refused_at_once);
        QVERIFY(r.seClean());
    }
    // The older ways to enter a token end with the first saved channel.
    void H118() {
        SaveRig r;
        const auto before = r.seRevision(), one = SetupRig::next(before);
        QVERIFY(
            r.entry(r.owner, [&] { return r.seEnter(before, r.seA) == SetupRig::accepted(one); }));
        QVERIFY(r.entry(
            {}, [&] { return r.client("streamelements-jwt", r.jwt + "\n") == "stored\n"; }));
        QVERIFY(r.restart() && r.opens(r.jwt));
        const auto legacy = r.seRevision();
        QCOMPARE(r.seState(), SetupRig::seExpected(legacy, "stored"));
        QCOMPARE(r.save(r.seB, legacy), "");
        const auto pair = r.pair();
        QCOMPARE(r.polled(), SetupRig::saved(SetupRig::next(legacy))); // its reply was lost
        QVERIFY(r.seEnter(SetupRig::next(legacy), r.seA) == conflict);
        QVERIFY(r.console_refused());
        QVERIFY(r.pair() == pair && r.opens(r.seB));
        QCOMPARE(r.seState(), SetupRig::seExpected(SetupRig::next(legacy), "stored"));
        QCOMPARE(r.sections(), "room-1");
        QCOMPARE(r.in_force(), "room-1");
    }
    // The session ends between the access step and the storing unit, and is valid again later.
    void H119() {
        SaveRig r;
        const auto pair = r.pair();
        QCOMPARE(r.match(r.seA, r.seRevision()), "pending");
        const auto sessions = r.image("subathon_account_sessions");
        const auto units = [&] { return r.serving->host()->inspect().accepted_units; };
        QTRY_COMPARE(units(), 0);
        Filler queue(*r.program); // the unit of the read waits behind these works
        QCOMPARE(queue.fill(100), 100);
        Socket a(r.port());
        a.write(
            SetupRig::post_json(check_path, body_of({{"check_id", r.check.c_str()}}), r.auth()));
        const QDeadlineTimer limit(5000);
        while (units() == 0 && !limit.hasExpired())
            QCoreApplication::processEvents();
        QCOMPARE(units(), 1); // so the access step has passed
        r.exec("UPDATE subathon_account_sessions SET state=1");
        queue.stop();
        a.pump(unauthorized.size());
        QCOMPARE(bytes_of(a.got.bytes), bytes_of(unauthorized));
        QVERIFY(r.image("subathon_account_sessions") != sessions);
        r.exec("UPDATE subathon_account_sessions SET state=0");
        QVERIFY(r.image("subathon_account_sessions") == sessions);

        QCOMPARE(r.polled(), QString("HTTP/1.1 409 Conflict")); // that read used the token up
        QCOMPARE(checking.alive, 0);
        QVERIFY(r.pair() == pair && r.stored().isEmpty() && seRows(r).isEmpty());
        QCOMPARE(r.sections(), "");
        QCOMPARE(r.in_force(), "room-1");
    }

    // --- #1936, the Twitch sign-in ends and StreamElements goes on
    // -------------------------------------------------------------------------------
    // The stored link needs a new sign-in. Then the same account is linked again. A retry that is
    // due while a later check is uncertain opens no socket.
    void H137() {
        using enum streamelements_astro::Status;
        MadeRig r(false, true);
        CHECKED(startBoth(r));
        const Unmoved still{r};
        CHECKED(mismatches(r));
        QVERIFY(still() && r.tip(1, admitted));
        QCOMPARE(r.history(), pair_set);
        std::optional<bool> queued; // the tip was already here when the link came back
        r.hooks.before_healthy_update = [&] {
            if (queued)
                return;
            r.send("two");
            const auto seen = r.consoles->intake().astro;
            queued =
                seen && seen->completions == 1 && seen->admission &&
                *seen->admission == streamelements_intake::DeliveryAdmission{StorageError::none};
        };
        r.hook();
        CHECKED(relinks(r));
        QTRY_COMPARE_WITH_TIMEOUT(services(r), both_services, 10000);
        QCOMPARE(queued, true);
        QVERIFY(r.tipped(2, admitted, 2));
        QVERIFY(r.tip(3, retry, "one", 2) && r.tip(4, retry, "two", 2) && still());
        CHECKED(connects(r, pair_set));
        QCOMPARE(r.tw.opens.load(), 2);
        QCOMPARE(r.gaps(), "1 0");
        QCOMPARE(MadeRig::joins(), "0 0");
        r.tw.lose();
        CHECKED(doubts(r, 7200000, [&r] { r.tw.resume(); }));
        QVERIFY(still());
    }
    // The same with the address in the server file, and a restart in place of the new link.
    void H138() {
        using enum streamelements_astro::Status;
        MadeRig r(true, true);
        CHECKED(startBoth(r));
        const Unmoved still{r};
        CHECKED(mismatches(r));
        QVERIFY(r.tip(1, admitted) && still());
        r.reopen();
        QVERIFY(r.listen());
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), unlinked_on, 10000);
        QVERIFY(r.consoles->setup().read({})->link == twitch::GrantState::reauthorization_required);
        QVERIFY(r.tip(1, retry));
        QCOMPARE(r.history(), pair_set);
        QCOMPARE(r.gaps(), "0 1");
        QVERIFY(r.se.opens == still.opens + 1 && r.tw.opens == 1);
    }
    // Another account is linked. Twitch stays out until the one that takes part is back. It also
    // follows a change while StreamElements always has a delivery that is not finished, also if the
    // owner's right cannot be read once.
    void H139() {
        using enum streamelements_astro::Status;
        std::uint64_t sent = 2; // tips on this connection
        bool busy = true, always = true;
        std::optional<bool> failed; // the one read
        MadeRig r(false, true);
        CHECKED(startJoined(r));
        const Unmoved still{r};
        CHECKED(unlinks(r));
        const auto to = r.started();
        r.link(std::string(9, '8'), std::string(9, 'm'));
        QCOMPARE(r.completed(SetupRig::pasted(to)), "");
        QTRY_COMPARE_WITH_TIMEOUT(services(r),
                                  "not_available twitch true true unknown "
                                  "streamelements true true connected",
                                  10000);
        QVERIFY(r.tip(1, admitted) && still());
        QVERIFY(!r.tw.id && r.tw.opens == 1);
        QCOMPARE(r.history(), joined_set);
        CHECKED(relinks(r, true));
        CHECKED(connects(r, joined_set));
        QVERIFY(r.tip(2, retry) && still());
        QCOMPARE(r.tw.opens.load(), 2);
        QCOMPARE(r.gaps(), "1 1");
        CHECKED(unlinks(r));
        // Each finished delivery sends the next, and one more is on its way then.
        r.hooks.reached = [&](auto step) {
            if (step != pg::IntakeHooks::Step::delivered || !busy)
                return;
            if (failed)
                readable(r, true);
            const auto seen = r.consoles->intake().astro;
            always &= seen && sent > seen->completions;
            ++sent;
            r.send();
        };
        r.hook();
        sent += 2;
        r.send();
        r.send();
        CHECKED(relinks(r));
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.tw.opens.load(), 3);
        CHECKED(unlinks(r));
        busy = false;
        QVERIFY(always && r.tipped(sent, retry, 1) && still());
        r.hooks.before_healthy_update = [&] {
            if (failed)
                return;
            readable(r, false);
            failed = SqliteReader{}.open(r.db) != StorageError::none;
        };
        r.hook();
        busy = true;
        sent += 2;
        r.send();
        r.send();
        CHECKED(relinks(r));
        QTRY_COMPARE_WITH_TIMEOUT(failed, true, 10000);
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.tw.opens.load(), 4);
        busy = false;
        QVERIFY(always && r.tipped(sent, retry, 1) && still());
    }
    // The server renews the sign-in. Only Twitch connects again. A reconnect message during a later
    // uncertain check opens no socket.
    void H140() {
        using enum streamelements_astro::Status;
        MadeRig r(false, true);
        CHECKED(startBoth(r, "400"));
        const Unmoved still{r};
        const int before = r.healthy;
        const auto first = generation(r);
        r.script.http.reply(SetupRig::Endpoint::token, 200,
                            R"({"access_token":"at-2","refresh_token":"rt-2"})");
        r.validates(r.user);
        r.tick = 200000; // as in H132
        QTRY_VERIFY_WITH_TIMEOUT(r.healthy > before, 10000);
        const auto next = generation(r);
        QVERIFY(first && next && next != first);
        QTRY_COMPARE_WITH_TIMEOUT(r.tw.opens.load(), 2, 10000);
        CHECKED(connects(r, pair_set));
        QCOMPARE(r.gaps(), "1 0");
        QVERIFY(still());
        QVERIFY(r.tip(1, admitted) && r.tip(2, retry) && still());
        QCOMPARE(r.tw.opens.load(), 2);
        const auto reconnect = [&r] {
            r.tw.receive(ws978::Text{
                r.tw.id,
                R"({"metadata":{"message_type":"session_reconnect"},"payload":{"session":{"id":"room","reconnect_url":"wss:/)"
                R"(/eventsub.wss.twitch.tv/ws?next"}}})"}); // split, or moc reads a comment
        };
        CHECKED(doubts(r, 3800000, reconnect));
        QVERIFY(still());
    }
    // The owner has no access when the renewed sign-in arrives, and the old driver ends after that.
    // Its end starts no other one. Twitch connects once when the access is back.
    void H142() {
        using enum streamelements_astro::Status;
        const auto access = [](MadeRig &r, int on) {
            r.exec(QString("UPDATE subathon_accounts SET application_access_enabled=%1").arg(on));
        };
        bool refused = false;
        MadeRig r(false, true);
        CHECKED(startBoth(r, "400"));
        const Unmoved still{r};
        r.hooks.before_healthy_update = [&] {
            if (!std::exchange(refused, true))
                access(r, 0);
        };
        r.hook();
        r.script.http.reply(SetupRig::Endpoint::token, 200,
                            R"({"access_token":"at-2","refresh_token":"rt-2"})");
        r.validates(r.user);
        r.tick = 200000; // as in H132
        QTRY_VERIFY_WITH_TIMEOUT(refused, 10000);
        // The first answer comes after the end of the old driver, whose own answer Qt then handles.
        // The second comes after a start that this has asked for.
        QVERIFY(generation(r));
        QCoreApplication::processEvents();
        QVERIFY(generation(r));
        QCOMPARE(r.tw.opens.load(), 1);
        QVERIFY(!r.tw.id && still());
        access(r, 1);
        CHECKED(connects(r, pair_set));
        QCOMPARE(r.gaps(), "1 0");
        QVERIFY(r.tip(1, admitted) && still());
        QCOMPARE(r.tw.opens.load(), 2);
    }
    // Twitch events from before the end of a link never count, also after a quick new link.
    void H141() {
        using enum connector_intake::IntakeStatus;
        const std::string cheer = "channel.cheer", bits = R"("is_anonymous":false,"bits":250)";
        std::vector<std::function<void()>> paused;
        int writes = 0; // deliveries that passed the check on Qt
        // Live checks that passed after that. One delivery has three: before its transactions, in
        // the one that reads and in the one that writes.
        int passed = 0;
        bool ended = false;
        MadeRig r;
        CHECKED(startJoined(r));
        const Unmoved still{r};
        r.hooks.before_delivery = [&](bool checked, auto next) {
            writes += checked;
            // The first two wait before the check, the third and the fourth after it.
            if (paused.size() < 4 && checked == (paused.size() >= 2))
                paused.push_back(next);
            else
                next();
        };
        r.hook();
        for (const auto *id : {"one", "two", "three", "four"}) {
            const auto count = paused.size() + 1;
            r.notify(cheer, bits, id);
            QTRY_COMPARE(paused.size(), count);
        }
        QCOMPARE(writes, 2);
        const auto first = generation(r);
        // Refused on Qt by the call itself.
        const auto refused = [&](const auto &go) {
            const bool before = r.consoles->intake().state == pg::IntakeState::committed;
            go();
            const auto seen = r.consoles->intake();
            return before && seen.state == pg::IntakeState::refused &&
                   seen.reason == pg::IntakeReason::authority && !seen.intake && writes == 2;
        };
        // The link ends after the second check of the third delivery, which waits here for that. It
        // ends as in mismatches(): on its own thread, and only afterwards that needs the writer.
        // The owner's session cannot end it here, because its check needs the writer first.
        r.validates(std::string(9, '8'));
        r.hooks.live_passed = [&] {
            if (++passed != 2)
                return;
            r.tick = 3600000;
            const QDeadlineTimer limit(10000);
            while (!ended && !limit.hasExpired()) {
                QThread::msleep(1);
                ended = r.consoles->providers().grant.consent != Consent::granted;
            }
        };
        r.hook();
        paused[2]();
        QTRY_VERIFY(ended);
        QTRY_COMPARE_WITH_TIMEOUT(r.state()["link"].toObject()["state"].toString(), "link_again",
                                  10000);
        CHECKED(unlinks(r));
        QVERIFY(still());
        // Refused in the transaction of the writer.
        QCOMPARE(passed, 2);
        QTRY_VERIFY(r.consoles->intake().intake);
        const auto out = *r.consoles->intake().intake;
        QVERIFY(out.admission == StorageError::none && out.completion && out.result);
        QCOMPARE(out.result->status, denied);
        QVERIFY(r.counted(0) && still());
        QVERIFY(refused(paused[0]) && r.counted(0));
        CHECKED(relinks(r));
        CHECKED(connects(r, joined_set));
        const auto next = generation(r);
        QVERIFY(first && next && next != first);
        QCOMPARE(r.tw.opens.load(), 2);
        QCOMPARE(r.gaps(), "1 1");
        QTRY_VERIFY(r.consoles->intake().state == pg::IntakeState::committed);
        QVERIFY(refused(paused[1]) && r.counted(0));
        // After the new link the fourth is refused before any transaction.
        paused[3]();
        QTRY_VERIFY(r.consoles->intake().intake);
        const auto late = *r.consoles->intake().intake;
        QVERIFY(late.admission == StorageError::none && !late.completion && late.result);
        QCOMPARE(late.result->status, denied);
        QVERIFY(r.counted(0) && still() && passed == 2);
        // The first event counts once if it comes again on the new connection.
        const auto credit = [&] {
            return std::tuple(r.image("subathon_receipts"), r.image("subathon_contributions"),
                              r.image("subathon_app_effects"));
        };
        QVERIFY(r.event(cheer, bits, committed, "one") && r.counted(1));
        const auto stored = credit();
        QVERIFY(r.event(cheer, bits, exact_replay, "one") && r.counted(1) && credit() == stored);
        r.reopen();
        QVERIFY(r.listen());
        CHECKED(connects(r, joined_set));
        QVERIFY(r.event(cheer, bits, exact_replay, "one") && r.counted(1) && credit() == stored);
    }

  private:
    // A process can have only one Host, so each data row runs in its own. False: it did.
    static bool apart() {
        const auto args = QCoreApplication::arguments();
        if (args.value(1).contains(':'))
            return true;
        [&] {
            QCOMPARE(QProcess::execute(args[0], {QString("%1:%2").arg(QTest::currentTestFunction(),
                                                                      QTest::currentDataTag())}),
                     0);
        }();
        return false;
    }
    // The Start with a StreamElements token and without any Twitch link.
    static void startAlone(MadeRig &r) {
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(made));
        QVERIFY(r.seStored(r.seA) && r.startTimer());
        QTRY_COMPARE_WITH_TIMEOUT(services(r),
                                  "not_available twitch true false setup_required "
                                  "streamelements true true connected",
                                  10000);
        QCOMPARE(r.sources(), only_tips);
    }
    // Links Twitch in the running event, up to the notification on Qt. The old line stays away.
    static void linkLive(MadeRig &r, const std::string &seconds = "5011271") {
        const int before = r.healthy;
        QVERIFY(r.join(seconds));
        QTRY_VERIFY_WITH_TIMEOUT(r.healthy > before, 10000);
        QCOMPARE(MadeRig::said(), 0);
    }
    // Both take part from the Start.
    static void startBoth(MadeRig &r, const std::string &seconds = "5011271") {
        QVERIFY(r.listen());
        QCOMPARE(r.fresh(), QString::fromStdString(callback));
        QVERIFY(r.join(seconds) && r.seStored(r.seA) && r.startTimer());
        CHECKED(connects(r, pair_set));
        QCOMPARE(r.gaps(), "0 0");
    }
    // Twitch joined the running event.
    static void startJoined(MadeRig &r) {
        CHECKED(startAlone(r));
        CHECKED(linkLive(r));
        CHECKED(connects(r, joined_set));
        QCOMPARE(r.gaps(), "0 1");
    }
    // The owner's session ends the link, and the running event has taken that in.
    static void unlinks(MadeRig &r) {
        QSemaphore done;
        bool unlinked = false;
        r.script.http.reply(SetupRig::Endpoint::revoke, 200, "");
        pg::SwitchFixture::authorization(*r.consoles, [&, who = owner978.value()](auto &auth) {
            const auto out = auth.disconnect(who, twitch::GrantRole::broadcaster);
            const auto *report = std::get_if<twitch::DisconnectReport>(&out);
            unlinked = report && report->health.state == twitch::GrantState::absent;
            done.release();
        });
        QVERIFY(QTest::qWaitFor([&] { return done.tryAcquire(); }, 10000) && unlinked);
        QTRY_VERIFY_WITH_TIMEOUT(!r.tw.id, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), unlinked_on, 10000);
        QTRY_VERIFY(r.consoles->intake().state == pg::IntakeState::committed);
    }
    // The hourly check finds another account, so the stored link needs a new sign-in.
    static void mismatches(MadeRig &r) {
        r.validates(std::string(9, '8'));
        r.tick = 3600000;
        QTRY_COMPARE_WITH_TIMEOUT(r.state()["link"].toObject()["state"].toString(), "link_again",
                                  10000);
        QTRY_VERIFY_WITH_TIMEOUT(!r.tw.id, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(services(r),
                                  "not_available twitch true false unknown "
                                  "streamelements true true connected",
                                  10000);
        QCOMPARE(r.statusOf(0)["missing_grants"], QJsonValue(both));
        QCOMPARE(r.tw.opens.load(), 1);
    }
    // The hourly check at `at` cannot reach Twitch. `then` runs on the thread of Twitch directly
    // after that check, before Qt can end the driver, and it opens no socket.
    static void doubts(MadeRig &r, int at, std::function<void()> then) {
        const int opens = r.tw.opens;
        const auto ran = std::make_shared<std::atomic<bool>>();
        r.tw.invoke([&] {
            auto &http = r.script.http;
            http.fail(SetupRig::Endpoint::validate, tt::TransportFailure::not_sent);
            http.on_exchange = [&tw = r.tw, usual = http.on_exchange, ran,
                                then = std::move(then)](const auto &request) {
                usual(request);
                if (tw.port && tt::endpoint_of(request.url) == SetupRig::Endpoint::validate)
                    QMetaObject::invokeMethod(
                        tw.port.load(), [then, ran] { then(), *ran = true; }, Qt::QueuedConnection);
            };
        });
        r.tick = at;
        QTRY_COMPARE_WITH_TIMEOUT(r.state()["link"].toObject()["state"].toString(), "unverified",
                                  10000);
        QTRY_VERIFY_WITH_TIMEOUT(!r.tw.id, 10000);
        QVERIFY(*ran);
        QCOMPARE(r.tw.opens.load(), opens);
    }
    // Whether a new reader can reach the database. The writer keeps its connection. The rights of
    // the file are not enough for this, because SQLite takes a descriptor that it still has.
    static void readable(MadeRig &r, bool yes) {
        QFileDevice::Permissions rights;
        if (yes)
            rights = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        QVERIFY(QFile::setPermissions(QFileInfo(r.db).path(), rights));
    }
    // The owner links the account that takes part again.
    static void relinks(MadeRig &r, bool replace = false) {
        const auto to = r.started(replace);
        r.link(r.user, r.loginMarker);
        QVERIFY(!to.empty());
        QCOMPARE(r.completed(SetupRig::pasted(to)), "");
    }
    // Of the healthy stored link, else 0.
    static std::uint64_t generation(MadeRig &r) {
        QSemaphore done;
        std::uint64_t out = 0;
        pg::SwitchFixture::authorization(*r.consoles, [&](auto &auth) {
            const auto health = auth.health(twitch::GrantRole::broadcaster);
            if (health.state == twitch::GrantState::healthy)
                out = health.generation;
            done.release();
        });
        return QTest::qWaitFor([&] { return done.tryAcquire(); }, 10000) ? out : 0;
    }
    // Both services are connected on this stored set, with four subscriptions after each welcome.
    static void connects(MadeRig &r, const QString &set) {
        QTRY_COMPARE_WITH_TIMEOUT(r.drivers(), both_on, 10000);
        QCOMPARE(r.history(), set);
        QCOMPARE(r.creates(), 4 * r.tw.opens);
    }
};
} // namespace

int runHost978(int argc, char **argv) {
    TwitchSetup tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "twitch_setup_tests.moc"
