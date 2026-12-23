// SPDX-License-Identifier: GPL-3.0-or-later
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

class DesktopIntegrationTests : public QObject {
    Q_OBJECT

  private slots:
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
