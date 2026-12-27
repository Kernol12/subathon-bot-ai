// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop_provider_fixture.hpp"
#include "subathon/desktop/integration_policy_preview_model.hpp"
#include "subathon/desktop/language_model.hpp"

#include <QSignalSpy>
#include <QTest>

namespace {

using namespace subathon::desktop;
using namespace Qt::StringLiterals;
using Provider = IntegrationProvider;
using Support = IntegrationSupport;
using Field = IntegrationEventField;
using Health = IntegrationHealth;
using Gap = IntegrationGap;
using Evidence = IntegrationEvidencePolicy;
using CatchUp = IntegrationCatchUpPolicy;
using Outcome = IntegrationSaveOutcome;

const IntegrationFirstConnection newOnly{IntegrationFirstConnectionMode::NewSupportOnly, {}};
const IntegrationFirstConnection importDate{IntegrationFirstConnectionMode::ImportFromDate,
                                            u" 2026-03-07 "_s};

// Candidate order, selected order and the order of the status records vary independently.
const IntegrationSourceSelection savedSources{{
    {u" Tips 7 "_s, {Provider::Twitch, Provider::StreamElements}, {Provider::StreamElements}},
    {u"Beiträge 12"_s,
     {Provider::StreamElements, Provider::Twitch},
     {Provider::Twitch, Provider::StreamElements}},
    {u"Subs 2"_s, {Provider::Twitch, Provider::StreamElements}, {Provider::Twitch}},
}};

const IntegrationSourceSelection editedSources{{
    {u"Subs 2"_s, {Provider::StreamElements, Provider::Twitch}, {Provider::StreamElements}},
    {u" Tips 7 "_s,
     {Provider::Twitch, Provider::StreamElements},
     {Provider::StreamElements, Provider::Twitch}},
    {u"Beiträge 12"_s, {Provider::StreamElements, Provider::Twitch}, {Provider::Twitch}},
}};

IntegrationStatusSnapshot snapshot() {
    const IntegrationProviderStatus elements{
        Provider::StreamElements,
        {{u"Tip 7"_s,
          Support::Supported,
          {{Field::PaymentId, Support::Supported},
           {Field::ActorId, Support::Unknown},
           {Field::Money, Support::Unsupported},
           {Field::SourceTimestamp, Support::Supported},
           {Field::ActivityId, Support::Unknown},
           {Field::DeliveryId, Support::Unsupported},
           {Field::RefundTarget, Support::Unknown},
           {Field::PaymentEvidence, Support::Supported},
           {Field::ActorDisplayName, Support::Unsupported},
           {Field::EventId, Support::Supported}}},
         {u"  Bonus 12 Ω "_s, Support::Unknown, {}},
         {u"Zugabe 2"_s, Support::Unsupported, {{Field::Money, Support::Unknown}}}},
        {Support::Unknown, Support::Supported, Support::Unsupported, Support::Supported},
        Health::Connecting,
        Gap::Recovered,
        Evidence::RequireReview,
        CatchUp::RecordWithoutCredit,
        importDate};
    const IntegrationProviderStatus twitch{
        Provider::Twitch,
        {{u"Gift"_s, Support::Unknown, {}},
         {u"Chat"_s, Support::Supported, {}},
         {u"Renewal"_s, Support::Unsupported, {}}},
        {Support::Unsupported, Support::Unknown, Support::Supported, Support::Unknown},
        Health::Connected,
        Gap::Open,
        Evidence::AcceptWithEvidenceLabel,
        CatchUp::Review,
        newOnly};
    return {u"revision 009"_s, {elements, twitch}, savedSources};
}

struct Example {
    IntegrationPolicyRequest request;
    IntegrationPolicyPreview reply;
    IntegrationSaveResult result;
};

const Example evidence{
    {u"change evidence"_s, u"revision 009"_s,
     IntegrationEvidenceDraft{Provider::StreamElements, Evidence::RecordWithoutProgression}},
    {IntegrationEvidenceDraft{Provider::StreamElements, Evidence::RecordWithoutProgression}, {}},
    {Outcome::Accepted, 200, u"Evidence changed"_s, u"revision 010"_s, {}}};

const Example sources{{u"choose sources"_s, u"revision 009"_s, editedSources},
                      {editedSources, {{u"Subs 2"_s, u"Source changed"_s}}},
                      {Outcome::Accepted, {}, u"Sources saved"_s, u"revision 014"_s, {}}};

const Example catchUp{{u"automatic catch-up"_s, u"revision 009"_s,
                       IntegrationCatchUpDraft{Provider::Twitch, CatchUp::ApplyAutomatically}},
                      {IntegrationCatchUpDraft{Provider::Twitch, CatchUp::ApplyAutomatically},
                       {{u"Replay 7"_s, u"Gap replay unknown"_s},
                        {u"History 12"_s, u"History unsupported"_s},
                        {u"Twitch 2"_s, u"Check the gap"_s}}},
                      {Outcome::Accepted, 200, u"Catch-up policy saved"_s, u"revision 012"_s, {}}};

// The server shows a different date. A save must still send the original text.
const Example firstConnection{
    {u"import support"_s, u"revision 009"_s,
     IntegrationFirstConnectionDraft{Provider::Twitch, importDate}},
    {IntegrationFirstConnectionDraft{
         Provider::Twitch, {IntegrationFirstConnectionMode::ImportFromDate, u"2026-03-07"_s}},
     {{u"Start date"_s, u"Spaces removed"_s}}},
    {Outcome::Accepted, 200, u"Start date saved"_s, u"revision 011"_s, {}}};

const Example stale{
    sources.request,
    sources.reply,
    {Outcome::StaleConflict,
     409,
     u"Quellen geändert"_s,
     {},
     IntegrationSaveConflict{
         u"revision 021"_s,
         IntegrationSourceSelection{{
             {u"Beiträge 12"_s,
              {Provider::Twitch, Provider::StreamElements},
              {Provider::StreamElements}},
             {u"Subs 2"_s, {Provider::StreamElements, Provider::Twitch}, {Provider::Twitch}},
             {u" Tips 7 "_s, {Provider::Twitch, Provider::StreamElements}, {Provider::Twitch}},
         }}}}};

class ScriptedSource final : public IntegrationPolicySource {
  public:
    explicit ScriptedSource(const Example &example) : script(example) {}

    IntegrationPolicyPreview preview(const IntegrationPolicyRequest &request) override {
        previews.append(request);
        return script.reply;
    }

    IntegrationSaveResult save(const IntegrationPolicyRequest &request) override {
        saves.append(request);
        return script.result;
    }

    Example script;
    QList<IntegrationPolicyRequest> previews;
    QList<IntegrationPolicyRequest> saves;
};

void checkSave(const Example &example, const std::optional<IntegrationStatusSnapshot> &next = {}) {
    const auto saved = snapshot();
    IntegrationStatusModel status;
    status.acceptSnapshot(saved);
    ScriptedSource source(example);
    IntegrationPolicyPreviewModel model(source);
    QSignalSpy changes(&model, &IntegrationPolicyPreviewModel::changed);

    model.showPreview(example.request);
    QCOMPARE(model.preview(), std::optional{example.reply});
    QVERIFY(source.saves.isEmpty());
    QVERIFY(!model.result());
    QCOMPARE(status.view(), std::optional{saved});
    model.requestSave();

    QCOMPARE(changes.size(), 2);
    QCOMPARE(source.previews, QList{example.request});
    QCOMPARE(source.saves, QList{example.request});
    QCOMPARE(model.result(), std::optional{example.result});
    QCOMPARE(model.preview(), std::optional{example.reply});
    QCOMPARE(status.view(), std::optional{saved});
    if (next) {
        status.acceptSnapshot(*next);
        QCOMPARE(status.view(), next);
    }
}

QJsonArray providerPair() {
    return QJsonDocument::fromJson(test::providers().body).object().value("providers").toArray();
}

HttpReply sample(const QJsonArray &rows) {
    return test::reply(200, QJsonDocument(QJsonObject{{"providers", rows}}).toJson());
}

// #1801: an example whose provider at `at` has these members instead.
HttpReply changed(const QJsonObject &members, int at = 1, bool known = true) {
    auto pair = QJsonDocument::fromJson(test::providers(known).body)["providers"].toArray();
    auto row = pair[at].toObject();
    for (const auto &key : members.keys())
        row[key] = members[key];
    pair[at] = row;
    return sample(pair);
}
const QJsonObject refused{{"linked", true}, {"health", "disconnected"}, {"refusal", "internal"}};

// #1813: StreamElements named this channel instead.
QJsonObject mismatch(const QJsonValue &id = "other-room") {
    auto members = refused;
    members["refusal"] = "channel_mismatch";
    members["reported_channel_id"] = id;
    return members;
}

// The rows that name a refusal (or the channel): position and text ID.
QStringList refusals(const ProviderStatusModel &model, const QString &key = "refusalId") {
    QStringList found;
    const auto rows = model.rows();
    for (qsizetype i = 0; i < rows.size(); ++i)
        if (const auto id = rows[i].toMap().value(key); id.isValid())
            found << QString::number(i) + ' ' + id.toString();
    return found;
}
QStringList channels(const ProviderStatusModel &model) {
    return refusals(model, "reportedChannelId");
}

class DesktopIntegrationTests : public QObject {
    Q_OBJECT

  private slots:
    void A_providerCapability() {
        test::ProviderRig near(test::negotiatedWith({"api.login.v1", "api.provider-status.v10"}));
        near.signIn();
        QCOMPARE(near.peer.reads, 0);
        QVERIFY(near.model.rows().isEmpty() && !near.model.showSteps());
        QCOMPARE(near.model.statusId(), "provider.absent");

        test::ProviderRig rig;
        QVERIFY(rig.model.statusId().isEmpty() && rig.model.rows().isEmpty());
        QCOMPARE(rig.peer.reads, 0);
        const auto body = QJsonDocument::fromJson(rig.server.calls.first().body).object();
        QCOMPARE(body.value("required_capabilities"), QJsonValue(QJsonArray{}));
        rig.signIn();
        QCOMPARE(rig.peer.reads, 1);
        QVERIFY(rig.peer.valid && !rig.model.showSteps());
        QCOMPARE(rig.model.statusId(), "provider.loading");
    }

    void C_providerExamples() {
        test::ProviderRig rig;
        QVERIFY(rig.first());
        const QString unknown = "provider.unknown";
        QStringList expected{"provider.twitch",
                             "provider.yes",
                             "provider.yes",
                             "connection.status.connected",
                             "provider.complete",
                             unknown,
                             "provider.unsupported",
                             unknown,
                             "provider.supported",
                             unknown,
                             unknown,
                             "provider.supported",
                             "provider.unsupported",
                             unknown,
                             "provider.unrecoverable",
                             "1",
                             "provider.closed",
                             unknown,
                             "1000",
                             "provider.streamelements",
                             "provider.yes",
                             "provider.no",
                             "provider.not_set_up"};
        expected.append(QStringList(12, unknown));
        QCOMPARE(rig.values(), expected);
        QCOMPARE(rig.model.rows()[16].toMap().value("label").toString(), "provider.restart");
        QVERIFY(rig.next(test::providers(false)));
        expected.clear();
        for (auto name : {"provider.twitch", "provider.streamelements"}) {
            expected << name << "provider.no";
            expected.append(QStringList(14, unknown));
        }
        QCOMPARE(rig.values(), expected);
        QVERIFY(rig.model.showSteps());
    }

    // #1817: only StreamElements is optional. Twitch without its link still needs a setup.
    void C_twitchSetup() {
        test::ProviderRig rig;
        rig.signIn();
        const QJsonArray both{"bits:read", "channel:read:subscriptions"};
        QVERIFY(rig.peer.deliver(changed(
            {{"linked", false}, {"health", "setup_required"}, {"missing_grants", both}}, 0)));
        QCOMPARE(rig.values().mid(2, 3), QStringList({"provider.no", "provider.setup_required",
                                                      "bits:read, channel:read:subscriptions"}));
        QCOMPARE(rig.values().value(22), "provider.not_set_up");
    }

    void D_grantsAndItemLoss() {
        test::ProviderRig rig;
        rig.signIn();
        auto data = providerPair();
        auto se = data[1].toObject();
        se["linked"] = true;
        se["health"] = "disconnected";
        se["gap"] = "unrecoverable";
        se["gap_count"] = "3";
        data[1] = se;
        auto twitch = data[0].toObject();
        twitch["linked"] = false;
        twitch["missing_grants"] = QJsonArray{"bits:read", "channel:read:subscriptions"};
        data[0] = twitch;
        QVERIFY(rig.peer.deliver(sample(data)));
        QCOMPARE(rig.values().mid(2, 3), QStringList({"provider.no", "connection.status.connected",
                                                      "bits:read, channel:read:subscriptions"}));
        QCOMPARE(
            rig.values().mid(21, 3),
            QStringList({"provider.yes", "connection.status.disconnected", "provider.unknown"}));
        QCOMPARE(rig.values().last(), "3");
        twitch["linked"] = true;
        twitch["missing_grants"] = QJsonArray{"bits:read"};
        data[0] = twitch;
        QVERIFY(rig.next(sample(data)));
        QCOMPARE(rig.values().value(4), "bits:read");
        twitch["linked"] = QJsonValue::Null;
        twitch["missing_grants"] = QJsonValue::Null;
        data[0] = twitch;
        QVERIFY(rig.next(sample(data)));
        QCOMPARE(rig.values().value(4), "provider.unknown");
    }

    void E_recentIntervals() {
        test::ProviderRig rig;
        rig.signIn();
        auto data = providerPair();
        auto twitch = data[0].toObject();
        twitch["gap"] = "open";
        twitch["gap_count"] = "18446744073709551616";
        QJsonArray gaps;
        gaps.append(QJsonObject{{"reason", "revoked"},
                                {"open", true},
                                {"started_at_ms", "9223372036854775807"},
                                {"ended_at_ms", QJsonValue::Null}});
        for (int i = 14; i >= 1; --i)
            gaps.append(QJsonObject{{"reason", "closed"},
                                    {"open", false},
                                    {"started_at_ms", QJsonValue::Null},
                                    {"ended_at_ms", QString::number(i)}});
        gaps.append(QJsonObject{{"reason", "protocol_error"},
                                {"open", false},
                                {"started_at_ms", "-9223372036854775808"},
                                {"ended_at_ms", QJsonValue::Null}});
        twitch["recent_gaps"] = gaps;
        data[0] = twitch;
        QVERIFY(rig.peer.deliver(sample(data)));
        const auto values = rig.values();
        QCOMPARE(values.size(), 80);
        QCOMPARE(values.mid(14, 5),
                 QStringList({"provider.open", "18446744073709551616", "provider.open",
                              "9223372036854775807", "provider.unknown"}));
        for (int i = 0; i < 14; ++i)
            QCOMPARE(values.mid(19 + 3 * i, 3),
                     QStringList({"provider.closed", "provider.unknown", QString::number(14 - i)}));
        QCOMPARE(values.mid(61, 3),
                 QStringList({"provider.closed", "-9223372036854775808", "provider.unknown"}));
        QCOMPARE(rig.model.rows()[16].toMap().value("label").toString(), "provider.revoked");
        QCOMPARE(rig.model.rows()[61].toMap().value("label").toString(), "provider.protocol_error");
    }

    void F_invalidProvider_data() {
        QTest::addColumn<QByteArray>("body");
        auto pair = providerPair();
        const auto twitch = pair[0].toObject();
        auto invalid = [&](const char *name, const char *key, QJsonValue value) {
            auto row = twitch;
            row[key] = value;
            QTest::newRow(name) << sample({row, pair.at(1)}).body;
        };
        invalid("extra", "private", QString(12, 'x'));
        invalid("enum", "health", "ready");
        invalid("grant-type", "missing_grants", false);
        invalid("count", "gap_count", "0");
        QTest::newRow("order") << sample({pair.at(1), twitch}).body;
        auto record = twitch.value("recent_gaps").toArray().first().toObject();
        auto bad = record;
        bad["reason"] = "deadline";
        invalid("reason", "recent_gaps", QJsonArray{bad});
        bad = record;
        bad["started_at_ms"] = "9223372036854775808";
        invalid("timestamp", "recent_gaps", QJsonArray{bad});
        QJsonArray excess;
        for (int i = 0; i < 17; ++i)
            excess.append(record);
        auto many = twitch;
        many["gap_count"] = "17";
        many["recent_gaps"] = excess;
        QTest::newRow("limit") << sample({many, pair.at(1)}).body;
    }

    void F_invalidProvider() {
        QFETCH(QByteArray, body);
        test::ProviderRig rig;
        QVERIFY(rig.first());
        QVERIFY(rig.next(test::reply(200, body)));
        QVERIFY(rig.model.rows().isEmpty() && rig.model.showSteps());
        QCOMPARE(rig.model.statusId(), "provider.protocol");
    }

    // #1801 M1: the reason stands on the row of the connection, and the other rows stay.
    void M1_refusal() {
        test::ProviderRig rig;
        rig.signIn();
        QVERIFY(rig.peer.deliver(changed(refused)));
        QCOMPARE(refusals(rig.model), QStringList{"22 provider.refusal.internal"});
        QCOMPARE(rig.values().mid(21, 2),
                 QStringList({"provider.yes", "connection.status.disconnected"}));
        QVERIFY(rig.values().size() == 35 && rig.model.showSteps());
        QVERIFY(rig.next(changed({{"linked", QJsonValue::Null}, {"health", "disconnected"}})));
        QCOMPARE(refusals(rig.model), QStringList{});
        QCOMPARE(rig.values().mid(21, 2),
                 QStringList({"provider.unknown", "connection.status.disconnected"}));
        QVERIFY(rig.values().size() == 35 && rig.model.showSteps());
    }

    void M2_invalidRefusal_data() {
        QTest::addColumn<QByteArray>("body");
        const auto change = [](const char *name, const char *key, QJsonValue value) {
            auto members = refused;
            members[key] = value;
            QTest::newRow(name) << changed(members).body;
        };
        for (auto word : {"future", "Internal", ""})
            change(qPrintable(QString("word-%1").arg(word)), "refusal", word);
        change("null", "refusal", QJsonValue::Null);
        change("number", "refusal", 1);
        change("boolean", "refusal", false);
        change("array", "refusal", QJsonArray{});
        change("object", "refusal", QJsonObject{});
        change("not-configured", "configured", false);
        change("link-unknown", "linked", QJsonValue::Null);
        change("not-linked", "linked", false);
        for (auto health : {"unknown", "setup_required", "connecting", "connected"})
            change(health, "health", health);
        change("extra", "private", "internal");
        QTest::newRow("twitch") << changed(refused, 0).body;
        // Valid without the reason: no stored token, and no entry in the server file.
        const QJsonObject alone{{"refusal", "internal"}};
        QTest::newRow("no-token") << changed(alone).body;
        QTest::newRow("no-entry") << changed(alone, 1, false).body;
        const QByteArray member = R"("refusal": "internal")", list = R"("providers")";
        QTest::newRow("root") << changed(refused).body.replace(list, member + "," + list);
        QTest::newRow("twice") << changed(refused).body.replace(member, member + "," + member);
    }
    void M2_invalidRefusal() { F_invalidProvider(); }

    // M3: the reason goes with the facts it came with.
    void M3_refusalEnds() {
        using namespace std::chrono_literals;
        for (auto [status, id] : {std::pair{0, "provider.unavailable"},
                                  {403, "provider.denied"},
                                  {401, ""},
                                  {503, "provider.unavailable"}}) {
            test::ProviderRig rig;
            rig.signIn();
            QVERIFY(rig.peer.deliver(changed(refused)));
            if (!status) {
                rig.poll.advance(1s);
                rig.poll.advance(2s);
            }
            QCOMPARE(refusals(rig.model), QStringList{"22 provider.refusal.internal"});
            if (!status)
                rig.poll.advance(1ms);
            else
                QVERIFY(rig.next(status == 503 ? test::unavailable() : test::reply(status, {})));
            QVERIFY(rig.model.rows().isEmpty());
            QCOMPARE(rig.model.statusId(), id);
            QCOMPARE(rig.login.state() == LoginModel::State::SignedOut, status == 401);
        }
    }

    // #1813: the channel StreamElements named stands beside its reason, as data.
    void M4_channel_data() {
        QTest::addColumn<QString>("id");
        for (const auto &id : {QString(), QString("a"), QString("a_z-9"), QString(64, 'a')})
            QTest::addRow("%lld", id.size()) << id;
    }
    void M4_channel() {
        QFETCH(QString, id);
        auto members = mismatch(id);
        if (id.isEmpty())
            members.remove("reported_channel_id");
        test::ProviderRig rig;
        rig.signIn();
        QVERIFY(rig.peer.deliver(changed(members)));
        QCOMPARE(refusals(rig.model), QStringList{"22 provider.refusal.channel_mismatch"});
        QCOMPARE(channels(rig.model), id.isEmpty() ? QStringList{} : QStringList{"22 " + id});
        QCOMPARE(rig.values().size(), 35);
    }

    void M5_invalidChannel_data() {
        QTest::addColumn<QByteArray>("body");
        const auto row = [](const char *name, const QJsonValue &id, const QJsonObject &other = {}) {
            auto members = mismatch(id);
            for (const auto &key : other.keys())
                members[key] = other[key];
            QTest::newRow(name) << changed(members).body;
        };
        row("empty", "");
        row("long", QString(65, 'a'));
        row("space", "a b");
        row("letter", QStringLiteral("\u00e9"));
        row("line-end", "a\n");
        row("markup", "<b>a</b>");
        row("null", QJsonValue::Null);
        row("number", 1);
        row("array", QJsonArray{"a"});
        row("other-word", "a", {{"refusal", "internal"}});
        row("not-configured", "a", {{"configured", false}});
        row("link-unknown", "a", {{"linked", QJsonValue::Null}});
        row("connecting", "a", {{"health", "connecting"}});
        row("extra", "a", {{"private", "a"}});
        auto alone = mismatch();
        alone.remove("refusal");
        QTest::newRow("alone") << changed(alone).body;
        QTest::newRow("twitch") << changed(mismatch(), 0).body;
        const QByteArray member = R"("reported_channel_id": "other-room")";
        QTest::newRow("twice") << changed(mismatch()).body.replace(member, member + "," + member);
    }
    void M5_invalidChannel() { F_invalidProvider(); }

    // The reason and the channel go together with the facts they came with.
    void M6_channelEnds_data() {
        QTest::addColumn<QString>("end");
        for (auto end : {"expiry", "401", "403", "503", "malformed", "connecting", "lost", "detach",
                         "sign-out"})
            QTest::newRow(end) << QString(end);
    }
    void M6_channelEnds() {
        using namespace std::chrono_literals;
        QFETCH(QString, end);
        test::ProviderRig rig;
        rig.signIn();
        QVERIFY(rig.peer.deliver(changed(mismatch())));
        rig.poll.advance(1s); // the next read is on its way
        QCOMPARE(channels(rig.model), QStringList{"22 other-room"});
        if (end == "expiry") {
            rig.poll.advance(2s);
            QCOMPARE(channels(rig.model), QStringList{"22 other-room"});
            rig.poll.advance(1ms);
        } else if (end == "lost") {
            rig.server.replies = {TransportFailure{}};
            rig.connection.transportLost();
            QCOMPARE(rig.values().size(), 35); // the other facts stay until they expire
        } else if (end == "detach") {
            rig.model.detach();
        } else if (end == "sign-out") {
            rig.login.invalidateSession();
        } else {
            QVERIFY(rig.peer.deliver(end == "503"         ? test::unavailable()
                                     : end == "malformed" ? test::reply(200, "{}")
                                     : end == "connecting"
                                         ? changed({{"linked", true}, {"health", "connecting"}})
                                         : test::reply(end.toInt(), {})));
        }
        QCOMPARE(refusals(rig.model) + channels(rig.model), QStringList{});
        if (rig.peer.stale) {
            rig.peer.stale(changed(mismatch()));
            QCOMPARE(refusals(rig.model) + channels(rig.model), QStringList{});
        }
    }

    void G_providerAccess() {
        test::ProviderRig rig;
        QVERIFY(rig.first());
        QVERIFY(rig.next(test::reply(403, {})));
        QCOMPARE(rig.model.statusId(), "provider.denied");
        QVERIFY(rig.model.rows().isEmpty() && !rig.model.showSteps());
        QVERIFY(rig.next(test::providers()));
        QVERIFY(!rig.model.rows().isEmpty() && rig.model.showSteps());
        QVERIFY(rig.next(test::unavailable()));
        QCOMPARE(rig.model.statusId(), "provider.unavailable");
        QVERIFY(rig.model.rows().isEmpty() && rig.model.showSteps());
        QVERIFY(rig.next(test::providers()));
        QVERIFY(rig.next(test::reply(401, {})));
        QCOMPARE(rig.login.state(), LoginModel::State::SignedOut);
        QVERIFY(rig.model.rows().isEmpty() && !rig.model.showSteps() &&
                rig.model.statusId().isEmpty());
    }

    void H_providerExpiry() {
        using namespace std::chrono_literals;
        test::ProviderRig rig;
        QVERIFY(rig.first());
        rig.poll.advance(999ms);
        QCOMPARE(rig.peer.reads, 1);
        rig.poll.advance(1ms);
        QCOMPARE(rig.peer.reads, 2);
        rig.poll.advance(2s);
        QVERIFY(!rig.model.rows().isEmpty());
        rig.poll.advance(1ms);
        QVERIFY(rig.model.rows().isEmpty() && rig.model.showSteps());
        QCOMPARE(rig.model.statusId(), "provider.unavailable");
        QCOMPARE(rig.peer.reads, 2);
        rig.server.replies = {TransportFailure{}, test::negotiatedLogin()};
        rig.connection.transportLost();
        QVERIFY(rig.model.showSteps() && rig.peer.stale);
        rig.reconnect.advance(2s);
        QVERIFY(!rig.model.showSteps());
        rig.peer.stale(test::providers());
        rig.poll.advance(5s);
        QCOMPARE(rig.peer.reads, 2);
        QVERIFY(rig.model.rows().isEmpty() && !rig.model.showSteps());
        QCOMPARE(rig.model.statusId(), "provider.absent");
    }

    void orderedSnapshot() {
        IntegrationStatusModel model;
        QSignalSpy changes(&model, &IntegrationStatusModel::changed);
        QVERIFY(!model.view());
        const auto saved = snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
        QCOMPARE(changes.size(), 1);
    }

    void capabilityValues() {
        auto saved = snapshot();
        auto &elements = saved.providers[0];
        elements.events = {{u"New server event"_s,
                            Support::Supported,
                            {{Field::ActorId, Support::Unsupported},
                             {Field::PaymentId, Support::Supported},
                             {Field::Money, Support::Unknown}}},
                           {u"Zugabe"_s, Support::Unsupported, {}},
                           {u"Bonus"_s, Support::Unknown, {}}};
        elements.features = {Support::Supported, Support::Unsupported, Support::Unknown,
                             Support::Unsupported};
        IntegrationStatusModel model;
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
    }

    void unknownDefaults() {
        const IntegrationProviderStatus provider;
        const IntegrationEventCapability event;
        const IntegrationFieldCapability field;
        QCOMPARE(event.support, Support::Unknown);
        QCOMPARE(field.support, Support::Unknown);
        const IntegrationFeatures unknown{Support::Unknown, Support::Unknown, Support::Unknown,
                                          Support::Unknown};
        QCOMPARE(provider.features, unknown);
        QCOMPARE(provider.health, Health::Unknown);
        QCOMPARE(provider.gap, Gap::Unknown);
        QVERIFY(!provider.evidence);
        QVERIFY(!provider.catchUp);
        QVERIFY(!provider.firstConnection);
        QVERIFY(!IntegrationStatusSnapshot{}.sourceSelection);
    }

    void independentHealthAndGap() {
        IntegrationStatusModel model;
        auto saved = snapshot();
        for (const auto health :
             {Health::Connected, Health::Unknown, Health::Disconnected, Health::Connecting}) {
            for (const auto gap :
                 {Gap::Open, Gap::Unrecoverable, Gap::None, Gap::Unknown, Gap::Recovered}) {
                saved.providers[1].health = health;
                saved.providers[1].gap = gap;
                model.acceptSnapshot(saved);
                QCOMPARE(model.view(), std::optional{saved});
            }
        }
    }

    void replaceSnapshot() {
        IntegrationStatusModel model;
        model.acceptSnapshot(snapshot());
        const IntegrationStatusSnapshot next{u"revision 003"_s,
                                             {{Provider::Twitch,
                                               {},
                                               {},
                                               Health::Disconnected,
                                               Gap::Unrecoverable,
                                               Evidence::RecordWithoutProgression,
                                               {},
                                               importDate}},
                                             editedSources};
        model.acceptSnapshot(next);
        QCOMPARE(model.view(), std::optional{next});
        QVERIFY(!model.view()->providers.at(0).catchUp);
    }

    void savedPolicies() {
        IntegrationStatusModel model;
        auto saved = snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
        saved.providers[0].evidence = Evidence::RecordWithoutProgression;
        saved.providers[1].catchUp = CatchUp::ApplyAutomatically;
        saved.sourceSelection = editedSources;
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
        saved.sourceSelection.reset();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
    }

    void previewInputs() {
        const auto saved = snapshot();
        IntegrationStatusModel status;
        status.acceptSnapshot(saved);
        for (const auto &example : {evidence, sources, catchUp, firstConnection}) {
            ScriptedSource source(example);
            IntegrationPolicyPreviewModel model(source);
            QSignalSpy changes(&model, &IntegrationPolicyPreviewModel::changed);
            model.showPreview(example.request);
            QCOMPARE(changes.size(), 1);
            QCOMPARE(model.preview(), std::optional{example.reply});
            QCOMPARE(source.previews, QList{example.request});
            QVERIFY(source.saves.isEmpty());
            QVERIFY(!model.result());
            QCOMPARE(status.view(), std::optional{saved});
        }
    }

    void acceptedSaves() {
        auto afterEvidence = snapshot();
        afterEvidence.version = u"revision 010"_s;
        afterEvidence.providers[0].evidence = Evidence::RecordWithoutProgression;
        checkSave(evidence, afterEvidence);

        auto afterSources = snapshot();
        afterSources.version = u"revision 014"_s;
        afterSources.sourceSelection = editedSources;
        checkSave(sources, afterSources);

        auto afterCatchUp = snapshot();
        afterCatchUp.version = u"revision 012"_s;
        afterCatchUp.providers[1].catchUp = CatchUp::ApplyAutomatically;
        checkSave(catchUp, afterCatchUp);

        auto afterImport = snapshot();
        afterImport.version = u"revision 011"_s;
        afterImport.providers[1].firstConnection = IntegrationFirstConnection{
            IntegrationFirstConnectionMode::ImportFromDate, u"2026-03-07"_s};
        checkSave(firstConnection, afterImport);
    }

    void failedSaves() {
        checkSave({firstConnection.request,
                   firstConnection.reply,
                   {Outcome::ValidationRejected, {}, u"Date outside history"_s, {}, {}}});
        checkSave({evidence.request,
                   evidence.reply,
                   {Outcome::Forbidden, 403, u"Change refused"_s, {}, {}}});
        checkSave(stale);
    }

    void previewLifecycle() {
        ScriptedSource source(catchUp);
        IntegrationPolicyPreviewModel model(source);
        QSignalSpy changes(&model, &IntegrationPolicyPreviewModel::changed);
        model.requestSave();
        QVERIFY(source.previews.isEmpty());
        QVERIFY(source.saves.isEmpty());
        QVERIFY(!model.preview());
        QVERIFY(!model.result());
        QVERIFY(changes.isEmpty());

        model.showPreview(catchUp.request);
        model.requestSave();
        QCOMPARE(model.result(), std::optional{catchUp.result});
        source.script = sources;
        model.showPreview(sources.request);
        QVERIFY(!model.result());
        QCOMPARE(model.preview(), std::optional{sources.reply});
        QCOMPARE(source.saves, QList{catchUp.request});
        model.requestSave();
        const QList requests{catchUp.request, sources.request};
        QCOMPARE(source.previews, requests);
        QCOMPARE(source.saves, requests);
        QCOMPARE(model.result(), std::optional{sources.result});
    }

    void authoredText() {
        LanguageModel language(u"en_US"_s, {});
        IntegrationStatusModel status;
        const auto saved = snapshot();
        status.acceptSnapshot(saved);
        ScriptedSource source(stale);
        IntegrationPolicyPreviewModel model(source);
        model.showPreview(stale.request);
        model.requestSave();
        QCOMPARE(language.language(), u"en"_s);
        QCOMPARE(status.view(), std::optional{saved});
        QCOMPARE(model.preview(), std::optional{stale.reply});
        QCOMPARE(model.result(), std::optional{stale.result});

        QVERIFY(language.setLanguage(u"de"_s));
        QCOMPARE(language.language(), u"de"_s);
        QCOMPARE(status.view(), std::optional{saved});
        QCOMPARE(model.preview(), std::optional{stale.reply});
        QCOMPARE(model.result(), std::optional{stale.result});
    }
};

} // namespace

QTEST_GUILESS_MAIN(DesktopIntegrationTests)
#include "desktop_integration_tests.moc"
