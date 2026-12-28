// SPDX-License-Identifier: GPL-3.0-or-later
// #1681, review_service.hpp revision 1: the owner's review of held Twitch contributions with real
// sessions, permissions and SQLite. Amounts, rows and JSON are written here from that header and
// board.315, never taken from the service. The stored records are checked by the #1619 rig.
#include "program/review_service.hpp"
#include "providers.hpp"
#include "reviewed_accept_cases.hpp"
#include <QTimer>

namespace {
using namespace api009a4::accept;
namespace rv = subathon::server::program::review;
using F = rv::Failure;
using rv::Kind;
using Answer = rv::Result<rv::Decided>;
using Ids = std::vector<std::uint64_t>;
constexpr std::int64_t expiry = 86'401'000; // of the seeded sessions
const std::string one("\x01"), two("\x02"), three("\x03");
const rc::Selector pair1{{0}, {1}}, pair2{{1}, {2}};
const rv::Decided applied{D::applied, rv::Totals{2000, 0, 3000, 2500000}, {}},
    uncapped{D::applied, rv::Totals{5000, 0, 0, 0}, {}}, rejected{D::rejected, {}, {}};

struct OwnerClock final : CurrentSessionClock {
    std::int64_t now = 2000; // negative: unreadable
    int calls{}, expires{};  // the session is over from this sample on
    SessionClockResolution sample_current() override {
        ++calls;
        if (now < 0)
            return SessionSourceUnavailable{};
        return SessionClockSample{expires && calls >= expires ? expiry : now};
    }
};

template <class T> T value(rv::Result<T> result) {
    if (const auto *failure = std::get_if<F>(&result))
        require(false, QString("an answer, not failure %1").arg(int(*failure)));
    return std::get<T>(std::move(result));
}
template <class T> void fails(const rv::Result<T> &result, F expected) {
    const auto *failure = std::get_if<F>(&result);
    const int got = failure ? int(*failure) : -1;
    if (got != int(expected))
        require(false, QString("failure %1, expected %2").arg(got).arg(int(expected)));
}
Answer decided(const std::function<void(std::function<void(Answer)>)> &submit) {
    auto got = std::make_shared<std::vector<Answer>>();
    submit([got](auto answer) { got->push_back(std::move(answer)); });
    require(QTest::qWaitFor([got] { return !got->empty(); }, 10000), "the decision completes");
    QTest::qWait(20);
    require(got->size() == 1, "exactly once");
    return got->front();
}

// The owner's service beside the scripted rig of the shipped engine. The rig holds one Cheer of
// 250 bits, contribution 0 and receipt 1, in a paused store.
struct Desk : Accept {
    OwnerClock clock;
    SqliteReader reader;
    bool pinned = true, hosted = true;
    SessionLookupRequest who = StartRig::lookup('A');
    std::optional<rv::Service> service;
    explicit Desk(const QByteArray &file = goals()) : Accept(file) {
        r.q.account.principal_ref = "A";
        open();
    }
    void open() {
        (void)reader.close();
        require(reader.open(c.r.db) == StorageError::none, "milestone reader");
        service.emplace(rv::Ports{*c.r.writer, clock, reader, [this] { return pinned; },
                                  [this] { return hosted ? c.rules.get() : nullptr; }});
    }
    void restart(bool copy = false) {
        service.reset();
        (void)reader.close();
        copy ? copied() : reopen();
        open();
    }
    void restart(const StorageLimits &writer) {
        service.reset();
        lane.reset();
        c.rules.reset();
        c.r.stop();
        c.launch(writer);
        enter();
        open();
    }
    template <class Call> auto quiet(Call call) {
        const auto image = c.r.image();
        const auto n = r.changes();
        auto answer = call();
        require(c.r.image() == image && r.changes() == n, "no write");
        return answer;
    }
    rc::Preview preview(I intent = I::accept) {
        return quiet([&] { return value(service->preview(who, q.subject, intent)); });
    }
    rv::Decide consent(I intent = I::accept, const std::string &operation = one) {
        const auto p = preview(intent);
        require(p.status == S::ready && p.basis && p.details, "consent");
        return {who, q.subject, intent, operation, *p.basis, "not eligible"};
    }
    Answer decide(const rv::Decide &request) {
        return decided(
            [&](auto done) { probe([&](auto) { return service->decide(request, done), 0; }); });
    }
    Answer reads(const rv::Decide &request) {
        return quiet([&] { return decide(request); });
    }
    rv::Result<rv::Resumed> resume(const std::string &unit, const std::string &operation,
                                   rc::Selector pair = pair1) {
        return service->resume(who, pair, unit, operation);
    }
    // What the store has to show for this request, in the terms of the #1619 rig.
    void expect(const rv::Decide &d, const Want &credit = exampleA) {
        const auto key = QByteArray::fromStdString(d.operation_id).toHex().toStdString();
        q = {r.q.account, d.subject, d.intent, d.expected_revision, key, key, d.reason};
        want = credit;
        live = c.head().token;
    }
    std::vector<rv::Row> list(std::optional<std::uint64_t> after = {},
                              std::optional<std::uint64_t> next = {}) {
        const auto page = quiet([&] { return value(service->list(who, after)); });
        require(page.next == next, "cursor");
        return page.items;
    }
    Ids receipts(std::optional<std::uint64_t> after = {}, std::optional<std::uint64_t> next = {}) {
        Ids out;
        for (const auto &row : list(after, next)) {
            require(row.subject.cid.value + 1 == row.subject.receipt.value, "its own pair");
            out.push_back(row.subject.receipt.value);
        }
        return out;
    }
    // All four operations.
    void refuses(F failure, rv::Decide d) {
        d.session = who;
        fails(reads(d), failure);
        fails(quiet([&] { return service->list(who); }), failure);
        fails(quiet([&] { return service->preview(who, d.subject, d.intent); }), failure);
        fails(quiet([&] { return resume("U1", one, d.subject); }), failure);
    }
    void uncredited() {
        require(!c.r.count("subathon_app_claims") && !c.r.count("subathon_review_work"),
                "no credit and no decision");
    }
    // One raw notification, received while the timer is paused.
    void feed(int id, const std::string &type, const std::string &name, const std::string &facts) {
        const auto text = R"({"metadata":{"message_id":"n-)" + std::to_string(id) +
                          R"(","message_type":"notification","subscription_type":")" + type +
                          R"(","subscription_version":"1"},"payload":{"subscription":{"type":")" +
                          type + R"(","version":"1","condition":{"broadcaster_user_id":"1001"}},)" +
                          R"("event":{"broadcaster_user_id":"1001","user_id":"2001","user_name":)" +
                          name + "," + facts + "}}}";
        const auto item =
            tw::to_item(std::get<es::Event>(es::normalize(text, {"1001"}, lane->arrival())));
        const auto paused = [](const auto &) { return rule_intake::Cut{true, "A"}; };
        (void)lane->submit([&](auto &owner, auto done) {
            return rule_intake::receive(owner, lane->selected, item, paused, done);
        });
        for (int i = 0; i < 2; ++i)
            (void)lane->submit(
                [](auto &owner, auto done) { return rule_intake::advance(owner, done); });
        require(c.r.count("subathon_rule_intake WHERE phase=3") == id, "notification held");
    }
};
using Change = std::function<void(Desk &)>;

// A, G. The first contribution of the store, its credit and the retries.
void accepts() {
    Desk x;
    const auto row = x.list().at(0);
    require(row.subject.cid.value == 0 && row.subject.receipt.value == 1 &&
                row.kind == Kind::cheer && row.amount == 250 && row.arrival_utc_ms == 1000 &&
                row.supporter_name == "Viewer" && !row.resume_unit,
            "contribution 0 is listed");
    const auto award = x.preview().details.value().award.value();
    timeAward(award, 5000, 2000, 0, 3000);
    require(award.micro_points == 2500000 && award.track_ref == "goals" &&
                award.crossings == firstTwo,
            "example A");
    const auto d = x.consent();
    x.expect(d);
    require(value(x.decide(d)) == applied, "applied");
    x.credited();
    require(std::get<sd::LiveCut>(x.c.r.program->project(x.c.head())).paused, "still paused");
    x.lane->ready(2, 250, 3);
    require(x.c.turn(Outcome::idle) && x.receipts() == Ids{2}, "only the next Cheer is held");
    x.c.manual(false);
    x.lane->ready(3);
    require(x.c.turn(Outcome::committed), "a later live credit");
    x.restart();
    require(value(x.reads(d)) == applied, "the first totals, without a write");
    using Edit = std::function<void(rv::Decide &)>;
    for (const Edit &change :
         {Edit([](auto &v) { v.reason += " "; }), Edit([](auto &v) { v.intent = I::reject; }),
          Edit([](auto &v) { v.expected_revision[31] ^= 1; }),
          Edit([](auto &v) { v.subject = pair2; })}) {
        auto other = d;
        change(other);
        fails(x.reads(other), F::conflict);
    }
    x.clock.now = expiry;
    fails(x.reads(d), F::unauthorized);
}
void rejects() {
    Desk x;
    require(x.preview(I::reject).details->award.value().main_added_ms == 2000, "suppressed award");
    const auto d = x.consent(I::reject);
    x.expect(d);
    require(value(x.decide(d)) == rejected, "rejected without totals");
    x.stored(x.live, {}, noHolds);
    x.pair(3);
    require(x.list().empty(), "a final Reject is not held");
    x.restart();
    require(value(x.reads(d)) == rejected, "the same after a restart");
}

// Access.
void otherAccount() {
    Desk x;
    x.lane->ready(2, 250, 3);
    const auto used = x.consent();
    require(value(x.decide(used)) == applied, "a used operation");
    orphan(x.c, 1, 2);
    auto open = used, missing = used;
    open.subject = pair2;
    open.operation_id = two;
    missing.subject = {{9}, {9}};
    missing.operation_id = three;
    x.who = StartRig::lookup('B');
    for (const auto &d : {used, open, missing})
        x.refuses(F::denied, d);
    x.who = StartRig::lookup('A');
    require(x.receipts() == Ids{2}, "the owner still sees the open one");
}
void access(F failure, const Change &change) {
    Desk x;
    const auto d = x.consent();
    require(x.receipts() == Ids{1}, "the owner before the change");
    change(x);
    x.refuses(failure, d);
    x.uncredited();
}
// The session ends before its first check, before the second one and so on, until no check is left.
void expiresMeanwhile() {
    Desk x;
    const auto d = x.consent();
    x.expect(d);
    int n = 0;
    for (std::optional<Answer> answer; !answer || std::holds_alternative<F>(*answer);) {
        if (answer) {
            fails(*answer, F::unauthorized);
            x.uncredited();
        }
        require(++n < 30, "a bounded number of checks");
        x.clock.calls = 0;
        x.clock.expires = n;
        answer = x.decide(d);
        x.clock.expires = 0;
    }
    const auto units = x.c.r.count(attempts);
    require(n > 3 && units > 1, "checked before, in the attempt and in the credit");
    x.credited(int(units));
}
void missingPair() {
    Desk x;
    auto d = x.consent();
    d.subject = {{9}, {9}};
    fails(x.reads(d), F::unavailable);
    fails(x.quiet([&] { return x.service->preview(x.who, d.subject, I::accept); }), F::unavailable);
    fails(x.quiet([&] { return x.resume("U1", one, d.subject); }), F::unavailable);
}

// List.
void pages() {
    Desk x;
    require(value(x.decide(x.consent(I::reject))) == rejected && x.receipts().empty(), "none held");
    x.c.manual(false);
    x.lane->ready(40);
    x.c.manual(true);
    Ids page;
    for (std::uint64_t receipt = 3; receipt < 19; ++receipt) {
        x.lane->ready(42 - int(receipt), 250, 3);
        page.push_back(receipt);
    }
    require(x.receipts() == page, "exactly one full page");
    x.lane->ready(23, 250, 3);
    orphan(x.c, 1, 5);
    require(x.receipts({}, 18) == page && x.receipts(18) == Ids{19} && x.receipts(19).empty(),
            "sixteen, then the rest");
    for (const auto &row : x.list({}, 18))
        require(row.resume_unit.value_or("") == (row.subject.receipt.value == 5 ? "U1" : ""),
                "only the open attempt offers its unit");
}
void kinds() {
    Desk x;
    x.feed(2, "channel.cheer", R"("Ada")", R"("is_anonymous":false,"bits":500)");
    x.feed(3, "channel.subscription.gift", "null",
           R"("tier":"1000","total":3,"is_anonymous":true)");
    x.feed(4, "channel.subscribe", R"("Zo\u00eb \"Z\"")", R"("tier":"1000","is_gift":false)");
    x.feed(5, "channel.subscription.message", R"("Lin")", R"("tier":"2000","cumulative_months":7)");
    using Shown = std::tuple<Kind, std::optional<std::uint64_t>, std::optional<std::string>>;
    std::vector<Shown> shown;
    for (const auto &row : x.list(1)) {
        shown.emplace_back(row.kind, row.amount, row.supporter_name);
        require(row.arrival_utc_ms == 1000, "arrival");
    }
    require(shown == std::vector<Shown>{{Kind::cheer, 500, "Ada"},
                                        {Kind::gift_bundle, 3, {}},
                                        {Kind::new_subscription, {}, "Zo\xC3\xAB \"Z\""},
                                        {Kind::reported_resub, {}, "Lin"}},
            "the four kinds as received");
}
void encoded() {
    const std::string first =
        R"({"items":[{"contribution_id":"7","receipt_id":"12","kind":"cheer","amount":"500",)"
        R"("arrival_utc_ms":"1234","supporter_name":"Ada","needs_resume":true,"resume_unit":"U1"})";
    rv::Page page{{{{{7}, {12}}, Kind::cheer, 500, 1234, "Ada", "U1"}}, {}};
    require(rv::body(page) == first + R"(],"next_after_receipt_id":null})", "the example");
    page.items.push_back({{{0}, {~0ull}}, Kind::new_subscription, {}, -5, "\"\\\n\xC3\xAB", {}});
    page.items.push_back({{{1}, {2}}, Kind::gift_bundle, 3, 0, {}, {}});
    page.next = 2;
    const std::string closed = R"(,"needs_resume":false,"resume_unit":null})";
    require(
        rv::body(page) ==
            first + R"(,{"contribution_id":"0","receipt_id":"18446744073709551615",)" +
                R"("kind":"new_subscription","amount":null,"arrival_utc_ms":"-5",)" +
                R"("supporter_name":"\"\\\u000a)" + "\xC3\xAB\"" + closed +
                R"(,{"contribution_id":"1","receipt_id":"2","kind":"gift_bundle","amount":"3",)" +
                R"("arrival_utc_ms":"0","supporter_name":null)" + closed +
                R"(],"next_after_receipt_id":"2"})",
        "every escape and null");
}
// Two rows and their cursor fill 65,536 bytes exactly, and then one byte more. Every quote of a
// name takes two bytes.
void sizes() {
    Desk x;
    const std::string row = R"({"contribution_id":"1","receipt_id":"2","kind":"cheer",)"
                            R"("amount":"250","arrival_utc_ms":"1000","supporter_name":"",)"
                            R"("needs_resume":false,"resume_unit":null})",
                      frame = R"({"items":[,],"next_after_receipt_id":"3"})";
    std::string quotes;
    for (int i = 0; i < 10000; ++i)
        quotes += R"(\")";
    const auto rest = 65536 - frame.size() - 2 * row.size() - quotes.size();
    int id = 2;
    for (const auto &name :
         {quotes, std::string(rest, 'x'), std::string("small"), quotes, std::string(rest + 1, 'x'),
          std::string("small"), std::string(65536, 'x')})
        x.feed(id++, "channel.cheer", '"' + name + '"', R"("is_anonymous":false,"bits":250)");
    require(x.receipts(1, 3) == Ids{2, 3}, "exactly full");
    require(x.receipts(4, 5) == Ids{5} && x.receipts(5, 7) == Ids{6, 7}, "whole rows only");
    fails(x.quiet([&] { return x.service->list(x.who, 7); }), F::unavailable);
}
QString cut(Desk &x, const QString &table, const QString &column) {
    return document(x, table, column, [](auto &bytes) { bytes.chop(1); });
}
void damaged(const std::function<QString(Desk &)> &damage, bool decision = false) {
    Desk x;
    if (decision)
        require(value(x.decide(x.consent(I::reject))) == rejected, "a final Reject");
    x.lane->ready(2, 250, 3);
    require(x.receipts() == (decision ? Ids{2} : Ids{1, 2}), "sound history");
    sql::corrupt(x.c.r.db, {damage(x)});
    fails(x.quiet([&] { return x.service->list(x.who); }), F::unavailable);
}
// The stored record of a Reject counts when its decision is used again, not for the list.
void damagedReject() {
    Desk x;
    const auto d = x.consent(I::reject);
    require(value(x.decide(d)) == rejected, "a final Reject");
    x.lane->ready(2, 250, 3);
    require(x.receipts() == Ids{2} && value(x.reads(d)) == rejected, "sound history");
    sql::corrupt(x.c.r.db, {cut(x, "subathon_review_entries", "outcome")});
    require(x.receipts() == Ids{2}, "the held one stays in sight");
    fails(x.reads(d), F::unavailable);
}
// The last list has 128 statements. A list of one held original fails at 89, so it needs at least
// 90. With only one more for each of the 48 Rejects it would need at least 138.
void manyRejects() {
    constexpr std::uint64_t rejects = 48;
    Desk x;
    for (std::uint64_t receipt = 1; receipt <= rejects; ++receipt) {
        x.q.subject = {{receipt - 1}, {receipt}};
        const auto d = x.consent(I::reject, std::string(1, char(receipt)));
        require(value(x.decide(d)) == rejected, "a final Reject");
        x.lane->ready(int(receipt) + 1, 250, 3);
    }
    auto few = limits;
    few.statements_per_batch = 128;
    x.restart(few);
    require(x.receipts() == Ids{rejects + 1}, "behind the Rejects");
}
// No StreamElements tip is held today. A stored one belongs to another list.
void otherProvider() {
    Desk x;
    x.lane->ready(2, 250, 3);
    require(x.receipts() == Ids{1, 2}, "two of Twitch");
    const auto label = [&](const char *table, const char *provider) {
        sql::corrupt(x.c.r.db, {QString("UPDATE subathon_%1 SET provider=CAST('%2' AS BLOB) "
                                        "WHERE receipt_id=X'0000000000000001'")
                                    .arg(table, provider)});
    };
    const auto refused = [&] {
        fails(x.quiet([&] { return x.service->list(x.who); }), F::unavailable);
    };
    label("receipts", "streamelements");
    refused();
    label("intake_entries", "streamelements");
    refused(); // the facts are of Twitch
    label("receipts", "other");
    refused();
    label("intake_entries", "other");
    require(x.receipts() == Ids{2}, "the receipt and its entry agree");
}

// Input.
void bounds() {
    Desk x;
    x.lane->ready(2, 250, 3);
    x.lane->ready(3, 250, 3);
    orphan(x.c, 1, 3);
    const rc::Selector open{{2}, {3}};
    const std::string longest(113, '\xff');
    std::string text;
    for (int i = 0; i < 128; ++i)
        text += "\xC3\xAB";
    auto d = x.consent(I::reject, longest);
    d.reason = text;
    for (const auto &id : {std::string(), longest + "a"}) {
        auto wrong = d;
        wrong.operation_id = id;
        fails(x.reads(wrong), F::invalid);
        fails(x.quiet([&] { return x.resume("U1", id, open); }), F::invalid);
    }
    for (const auto &reason : {std::string(), text + "a", text.substr(0, 255)}) {
        auto wrong = d;
        wrong.reason = reason;
        fails(x.reads(wrong), F::invalid);
    }
    for (const char *unit : {"", "U", "1", "u1", "U0", "U01", "U+1", "U1 ", "U4294967296"})
        fails(x.quiet([&] { return x.resume(unit, one, open); }), F::invalid);
    fails(x.quiet([&] { return x.resume("U4294967295", one, open); }), F::conflict);
    fails(x.resume("U1", one, {{2}, {0}}), F::invalid);
    fails(x.service->preview(x.who, {{0}, {0}}, I::accept), F::invalid);
    fails(x.service->list(x.who, 0), F::invalid);
    x.expect(d);
    require(value(x.decide(d)) == rejected, "the longest operation and reason");
    x.stored(x.live, {}, noHolds);
    x.q.subject = pair2;
    d = x.consent(I::reject, std::string(1, '\0'));
    d.reason = "a";
    require(value(x.decide(d)) == rejected &&
                x.c.r.count("subathon_review_work WHERE work_ref=CAST('reviewed-credit:00' AS "
                            "BLOB)") == 1,
            "the shortest ones");
    (void)value(x.resume("U1", longest, open));
}

// H, O, U. A reason that also blocks Reject, or one that Reject suppresses.
void blocked(R reason, bool both, const Change &change, const QByteArray &file = goals()) {
    Desk x(file);
    auto d = x.consent();
    change(x);
    const bool end = reason == R::finished;
    auto p = x.preview();
    require(p.status == (end ? S::finished : S::held) && !p.basis && !p.details.value().award &&
                p.details->blockers == std::vector{reason},
            "Accept is blocked");
    const rv::Decided held{D::held, {}, std::vector{reason}},
        finished{D::finished, {}, std::vector{reason}};
    require(value(x.reads(d)) == (end ? finished : held), "not credited");
    p = x.preview(I::reject);
    require(p.status == (both ? S::held : S::ready) && p.basis.has_value() != both &&
                !p.details.value().award && p.details->blockers == std::vector{reason},
            "the reason also of a Reject");
    d.intent = I::reject;
    d.expected_revision = p.basis.value_or(rc::Basis{});
    require(value(x.decide(d)) == (both ? held : rejected), "Reject decides");
    require(!x.c.r.count("subathon_app_claims"), "no partial effect");
}
void unsupported() {
    Desk x;
    const auto d = x.consent();
    x.extra().proposal = P::unknown;
    const auto p = x.preview();
    require(p.status == S::unsupported && !p.basis &&
                value(x.reads(d)) == rv::Decided{D::unsupported, {}, {}},
            "unsupported");
}

// E, N, T.
void clockAlone() {
    Desk x(fileFor());
    x.c.manual(false);
    const auto d = x.consent();
    later(x);
    x.expect(d, {time(5000, 5000, 0, 0), 84000});
    require(value(x.decide(d)) == uncapped, "still fresh");
    x.credited();
}
const QString revoke = "UPDATE subathon_account_sessions SET state=1 WHERE account_ref=X'41'";
void stale(const std::function<void(Desk &, rv::Decide &)> &change) {
    Desk x;
    auto d = x.consent();
    change(x, d);
    fails(x.reads(d), F::conflict);
    x.r.change(revoke);
    fails(x.reads(d), F::unauthorized);
    x.uncredited();
}
// Two operations with consent for one pair.
void race(I winner, I loser) {
    Desk x;
    const auto first = x.consent(winner), second = x.consent(loser, two);
    const bool credit = winner == I::accept;
    require(value(x.decide(first)) == (credit ? applied : rejected), "the winner");
    fails(x.reads(second), F::conflict);
    auto elsewhere = second;
    elsewhere.subject = {{0}, {2}};
    fails(x.reads(elsewhere), F::unavailable);
    require(x.c.r.count("subathon_review_work") == 1 &&
                x.c.r.count("subathon_review_entries") == 1 &&
                x.c.r.count("subathon_app_claims") == int(credit),
            "one record, credited only by an Accept");
    sql::corrupt(x.c.r.db, {cut(x, "subathon_review_entries", "outcome")});
    fails(x.reads(second), F::unavailable);
}

// Recovery.
void interrupted() {
    Desk x;
    const auto old = x.consent();
    x.crash(Step::credited);
    x.on[Step::closing] = [](auto *) { throw Crash{}; };
    require(value(x.decide(old)) == rv::Decided{D::needs_resume, {}, {}}, "cut off");
    x.restart();
    auto shows = [&](const char *unit) {
        const auto rows = x.list();
        const auto p = x.preview();
        require(rows.size() == 1 && rows[0].subject.cid.value == 0 && rows[0].resume_unit == unit &&
                    p.status == S::needs_resume && !p.basis,
                "the open unit");
    };
    shows("U1");
    fails(x.quiet([&] { return x.resume("U2", one); }), F::conflict);
    const auto n = x.r.changes();
    (void)value(x.resume("U1", one));
    require(x.r.changes() == n + 1 && !x.list().at(0).resume_unit, "one closure");
    fails(x.reads(old), F::conflict);
    orphan(x.c, 2);
    (void)value(x.quiet([&] { return x.resume("U1", one); }));
    fails(x.quiet([&] { return x.resume("U1", two); }), F::conflict);
    shows("U2");
    (void)value(x.resume("U2", three));
    x.uncredited();
    const auto d = x.consent();
    x.expect(d);
    require(value(x.decide(d)) == applied, "a new consent");
    x.credited(3);
}
// Q, R. The first decision meets `event`. The same request then resolves it.
enum class Then { retry, restart, copy };
void ending(F failure, Then then, const Change &event) {
    Desk x;
    const auto d = x.consent();
    x.expect(d);
    event(x);
    fails(x.decide(d), failure);
    if (then == Then::retry) {
        require(value(x.decide(d)) == applied, "the same operation again");
        return x.credited(2);
    }
    fails(x.service->preview(x.who, d.subject, d.intent), F::unavailable);
    x.restart(then == Then::copy);
    x.credited();
    require(value(x.reads(d)) == applied, "the stored result");
}
void unknownResume() {
    Desk x;
    orphan(x.c);
    require(x.list().at(0).resume_unit == "U1", "open");
    x.lost(Fault::lose_next_commit_ack);
    fails(x.resume("U1", one), F::outcome_unknown);
    x.restart(true);
    (void)value(x.quiet([&] { return x.resume("U1", one); }));
}

// The rereads. A wake that was armed on an older head only reads the new one, so it saves nothing.
bool saves(Desk &x) {
    require(QTest::qWaitFor([&] { return bool(x.c.r.wake); }, 5000), "armed");
    QTest::qWait(200);
    x.c.r.fire({5000, 6000});
    const auto slot = awaitResult<sd::LiveReadOutcome>([&](auto done) {
        require(sd::LiveClockStore::read(*x.c.r.writer, done) == StorageError::none, "heartbeat");
    });
    return slot.cut && slot.cut->heartbeat && slot.cut->heartbeat->elapsed_ms == 5000;
}
void rearms(const std::function<void(Desk &, const rv::Decide &)> &decide) {
    Desk direct(fileFor()), x(fileFor());
    direct.c.manual(false);
    direct.Rig::consent();
    (void)direct.ask(D::applied);
    require(!saves(direct), "without the reread");
    x.c.manual(false);
    const auto d = x.consent();
    x.expect(d, {time(5000, 5000, 0, 0), 85000});
    decide(x, d);
    require(saves(x), "the next wake uses the new head");
    require(x.c.r.count("subathon_app_claims") == 1, "one credit");
}
// The credit stays, and the same request answers once both reads work again.
void unread(bool milestones) {
    Desk x;
    x.c.manual(false);
    const auto d = x.consent();
    x.expect(d);
    if (milestones)
        (void)x.reader.close();
    else
        x.on[Step::finishing] = [&](auto *) { x.c.r.qualified = false; };
    fails(x.decide(d), F::unavailable);
    x.credited();
    x.c.r.qualified = true;
    milestones ? x.open() : x.restart();
    require(value(x.reads(d)) == applied, "the stored result");
}
void stopsMeanwhile() {
    Desk x;
    const auto d = x.consent();
    const auto a = decided([&](auto done) {
        x.service->decide(d, done);
        x.service.reset();
        x.lane.reset();
        x.c.rules.reset();
        x.c.r.stop();
    });
    require(a == Answer(applied) || a == Answer(F::unavailable), "answered");
    x.c.launch();
    x.enter();
    x.open();
    require(value(x.reads(d)) == applied, "credited once");
}

// The host that the shipped Intake runs, beside its scripted Twitch transport.
struct Borrowed {
    Providers p;
    OwnerClock clock;
    SqliteReader reader;
    const SessionLookupRequest who = StartRig::lookup('A');
    explicit Borrowed(bool setup = true, bool twitch = true) : p(twitch, !twitch, {}, !setup) {}
    rv::Service service() {
        (void)reader.close();
        require(reader.open(p.c.r.db) == StorageError::none, "reader");
        return rv::Service({*p.c.r.writer, clock, reader, [] { return true; },
                            [this] { return p.intake->idle_rules(); }});
    }
    // Every call without a host. With one but without support, only the list answers.
    void refuses(bool empty = false) {
        auto s = service();
        const auto image = p.c.r.image();
        const auto listed = s.list(who);
        if (empty)
            require(value(listed).items.empty() && !value(listed).next, "an empty list");
        else
            fails(listed, F::unavailable);
        fails(s.preview(who, pair1, I::accept), F::unavailable);
        s.decide({who, pair1, I::accept, one, {}, "x"}, [](auto a) { fails(a, F::unavailable); });
        fails(s.resume(who, pair1, "U1", one), F::unavailable);
        require(p.c.r.image() == image, "no write");
    }
};
void unconnected() {
    Borrowed x;
    auto &p = x.p;
    p.c.manual(true);
    require(p.welcome(), "connected");
    p.event(ws::Text{1, R"({"metadata":{"message_id":"m1","message_type":"notification",
"subscription_type":"channel.cheer","subscription_version":"1"},"payload":{"subscription":{
"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{
"broadcaster_user_id":"1001","user_id":"2001","user_name":"Ada","is_anonymous":false,"bits":250}}})"});
    p.drive();
    require(p.c.r.count("subathon_rule_intake WHERE phase=3") == 1, "held");
    p.detach();
    p.c.reopen();
    p.opens = p.creates = 0;
    p.attach();
    x.refuses(); // before the host started
    p.drive();
    auto s = x.service();
    require(value(s.list(x.who)).items.size() == 1, "listed before a connection");
    fails(s.resume(x.who, pair1, "U1", one), F::conflict);
    const auto basis = value(s.preview(x.who, pair1, I::accept)).basis.value();
    bool ended = false, met = false;
    std::exception_ptr error;
    p.intake->drive([&](auto) { ended = true; });
    x.refuses(); // a turn is scheduled
    QObject here;
    QTimer::singleShot(0, &here, [&] { // the turn has begun, still without work at the writer
        met = true;
        try {
            require(!ended, "the turn has not ended yet");
            require(!p.intake->idle_rules(), "no rule host during a turn");
            x.refuses();
        } catch (...) {
            error = std::current_exception();
        }
    });
    p.drive();
    if (error)
        std::rethrow_exception(error);
    require(met && ended, "the step and the callback ran");
    require(value(s.list(x.who)).items.size() == 1, "listed after the turn");
    require(value(decided([&](auto done) {
                s.decide({x.who, pair1, I::accept, one, basis, "x"}, done);
            })) == uncapped &&
                p.c.follows(85000) && !p.creates,
            "credited before a connection");
    p.intake->stop([] {});
    x.refuses();
}
void withoutSetup() {
    Borrowed x(false);
    x.p.drive();
    x.refuses();
    require(!x.p.opens, "no provider call");
}
void withoutTwitch() {
    Borrowed x(true, false);
    require(x.p.activate() && x.p.ack(), "the host runs for StreamElements alone");
    x.refuses(true);
}
// A Cheer waits in the event loop while an Accept is decided. The lane of StreamElements asks the
// same clock state.
void deliveredMeanwhile() {
    Borrowed x;
    auto &p = x.p;
    const auto cheer = [&](const std::string &id) {
        p.event(
            ws::Text{1, R"({"metadata":{"message_type":"notification","message_id":")" + id +
                            R"(","subscription_type":"channel.cheer","subscription_version":"1"},
"payload":{"subscription":{"type":"channel.cheer","version":"1","condition":{
"broadcaster_user_id":"1001"}},"event":{"broadcaster_user_id":"1001","user_id":"2001",
"user_name":"Ada","is_anonymous":false,"bits":250}}})"});
    };
    p.c.manual(true);
    require(p.welcome(), "connected");
    cheer("m1");
    p.drive();
    auto s = x.service();
    const auto basis = value(s.preview(x.who, pair1, I::accept)).basis.value();
    std::vector<Answer> got;
    p.now = 500;
    cheer("m2");
    s.decide({x.who, pair1, I::accept, one, basis, "x"}, [&](auto a) { got.push_back(a); });
    const auto gap = p.c.r.program->unavailable();
    p.drive();
    const auto rows = value(s.list(x.who)).items;
    require(rows.size() == 1 && rows[0].subject.receipt.value == 2 &&
                rows[0].arrival_utc_ms == 1500 && p.c.r.count("subathon_receipts") == 2,
            "the waiting Cheer is held once, as it arrived");
    require(!gap, "the clock has its cut when decide returns");
    require(got.size() == 1 && value(got[0]) == uncapped && p.c.follows(85000), "credited");
}

struct Row {
    std::string name;
    std::function<void()> run;
};
const std::vector<Row> cases = [] {
    std::vector<Row> out{{"accept", accepts},
                         {"reject", rejects},
                         {"other account", otherAccount},
                         {"expires meanwhile", expiresMeanwhile},
                         {"missing pair", missingPair},
                         {"pages", pages},
                         {"kinds", kinds},
                         {"body", encoded},
                         {"page size", sizes},
                         {"damaged Reject", damagedReject},
                         {"many Rejects", manyRejects},
                         {"another provider", otherProvider},
                         {"bounds", bounds},
                         {"unsupported", unsupported},
                         {"clock alone", clockAlone},
                         {"race of Accepts", [] { race(I::accept, I::accept); }},
                         {"race lost by Reject", [] { race(I::accept, I::reject); }},
                         {"race won by Reject", [] { race(I::reject, I::accept); }},
                         {"interrupted", interrupted},
                         {"unknown Resume", unknownResume},
                         {"milestones unread", [] { unread(true); }},
                         {"clock unread", [] { unread(false); }},
                         {"stops meanwhile", stopsMeanwhile},
                         {"before a connection", unconnected},
                         {"without setup", withoutSetup},
                         {"only StreamElements", withoutTwitch},
                         {"delivered meanwhile", deliveredMeanwhile}};
    auto closed = [&](const char *name, F failure, const Change &change) {
        out.push_back({name, [=] { access(failure, change); }});
    };
    closed("no session", F::unauthorized, [](auto &x) { x.who.digest.fill(0x77); });
    closed("expired session", F::unauthorized, [](auto &x) { x.clock.now = expiry; });
    closed("revoked session", F::unauthorized, [](auto &x) { x.r.change(revoke); });
    closed("unreadable time", F::unavailable, [](auto &x) { x.clock.now = -1; });
    closed("unreadable graph", F::unavailable,
           [](auto &x) { x.r.change("UPDATE subathon_permission_head SET catalog=X'00'"); });
    closed("changed policy", F::unavailable, [](auto &x) { x.pinned = false; });
    closed("no rule host", F::unavailable, [](auto &x) { x.hosted = false; });

    auto broken = [&](const char *name, const std::function<QString(Desk &)> &damage,
                      bool decision = false) {
        out.push_back({name, [=] { damaged(damage, decision); }});
    };
    broken("damaged input", [](auto &x) {
        return cut(x, "subathon_intake_entries", "input") + " WHERE receipt_id=X'0000000000000001'";
    });
    broken("contradicting type", [](auto &) {
        return "UPDATE subathon_receipts SET event_type=CAST('twitch.channel.subscribe' AS BLOB) "
               "WHERE receipt_id=X'0000000000000002'";
    });
    broken("damaged attempts", [](auto &x) {
        orphan(x.c);
        return "UPDATE " + attempts + " SET unit_ref=X'5532'";
    });
    const auto review = [](int state) {
        return [=](auto &) {
            return "UPDATE subathon_contributions SET review=" + QString::number(state) +
                   " WHERE contribution_id=X'0000000000000000'";
        };
    };
    broken("Reject of a pending one", review(0), true);
    broken("rejected without a decision", review(3));

    auto block = [&](const char *name, R reason, bool both, const Change &change) {
        out.push_back({name, [=] {
                           blocked(reason, both, change,
                                   reason == R::finished ? decision::ending() : goals());
                       }});
    };
    auto facts = [](const char *set) {
        return [=](Desk &x) { x.r.change(QString("UPDATE subathon_contributions SET ") + set); };
    };
    block("evidence", R::evidence, false, facts("payment_evidence=0"));
    block("valuation", R::valuation, false, facts("monetary=1,missing_rate=1"));
    block("settlement", R::settlement, false, facts("settlement=0"));
    block("recovery", R::recovery, false, [](auto &x) { x.extra().recovery = true; });
    block("ordinary hold", R::ordinary, false, [](auto &x) { x.extra().ordinary_version = "one"; });
    block("author grant", R::author_grant, false, [](auto &x) { grant(x.c, true); });
    block("repeated payment", R::repeated_payment, true,
          [](auto &x) { x.extra().repeated = true; });
    block("financial hold", R::financial, true, [](auto &x) { x.extra().financial = true; });
    block("hard end", R::finished, false, later);

    auto old = [&](const char *name, const std::function<void(Desk &, rv::Decide &)> &change) {
        out.push_back({name, [=] { stale(change); }});
    };
    old("stale grant", [](auto &x, auto &) { grant(x.c, false); });
    old("stale pause", [](auto &x, auto &) { x.c.manual(false); });
    old("stale verb", [](auto &, auto &d) { d.intent = I::reject; });
    old("stale target", [](auto &, auto &d) {
        d.expected_revision = Desk(goals(3, 5)).consent().expected_revision;
    });

    auto ends = [&](const char *name, F failure, Then then, const Change &event) {
        out.push_back({name, [=] { ending(failure, then, event); }});
    };
    ends("known rollback", F::unavailable, Then::retry, [](auto &x) { x.crash(Step::prepared); });
    ends("unknown COMMIT", F::outcome_unknown, Then::copy, [](auto &x) {
        x.on[Step::between] = [&](auto *) { x.lost(Fault::lose_next_commit_ack); };
    });
    ends("abnormal COMMIT", F::unavailable, Then::restart,
         [](auto &x) { x.crash(Step::published); });
    ends("abnormal finish", F::unavailable, Then::restart,
         [](auto &x) { x.crash(Step::finishing); });

    auto arms = [&](const char *name, const std::function<void(Desk &, const rv::Decide &)> &by) {
        out.push_back({name, [=] { rearms(by); }});
    };
    arms("rearms", [](auto &x, auto &d) { require(value(x.decide(d)) == uncapped, "applied"); });
    arms("rearms without a caller", [](auto &x, auto &d) {
        x.service->decide(d, {});
        x.service.reset();
    });
    arms("rearms after an abnormal COMMIT", [](auto &x, auto &d) {
        x.crash(Step::published);
        fails(x.decide(d), F::unavailable);
    });
    return out;
}();
} // namespace

class ReviewServiceTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void review_data() {
        QTest::addColumn<int>("index");
        for (std::size_t i = 0; i < cases.size(); ++i)
            QTest::newRow(cases[i].name.c_str()) << int(i);
    }
    void review() {
        QFETCH(int, index);
        api009a4::row(cases[std::size_t(index)].run);
    }
};
QTEST_GUILESS_MAIN(ReviewServiceTests)
#include "review_service_tests.moc"
