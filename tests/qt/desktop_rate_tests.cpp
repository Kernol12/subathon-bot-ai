// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/rate_command_preview_model.hpp"

#include <QSignalSpy>
#include <QTest>

namespace {

using namespace subathon::desktop;
using namespace Qt::StringLiterals;
using Sync = RateSyncState;
using Warning = RateWarning;
using Kind = RateOverrideKind;
using Outcome = RateSaveOutcome;
using Conversion = RateConversionState;
using Coverage = RateTotalCompleteness;

const RateManualOverride pin{u"pin seven"_s, Kind::Pinned, u"2026-06-07T11:00Z"_s};
const RateEntry pinned{u"USD"_s,
                       u"CHF"_s,
                       u"0.810"_s,
                       u"4/5"_s,
                       u"Frankfurter"_s,
                       u"2026-06-06"_s,
                       u"2026-06-07T09:00Z"_s,
                       pin};
const RateEntry fetched{u"EUR"_s,
                        u"JPY"_s,
                        u"176.090000000000000000000000"_s,
                        {},
                        u"Frankfurter"_s,
                        u"2026-06-06"_s,
                        u"2026-06-07T09:00Z"_s,
                        {}};

RateStatusSnapshot snapshot() {
    return {u"revision 009"_s,
            u"EUR"_s,
            {Sync::Failed, u"12 h"_s, u"2026-06-07T09:00Z"_s, u"2026-06-08T21:00Z"_s,
             RateSyncFailure{u"Update failed"_s, u"2026-06-08T09:00Z"_s, u"2026-06-08T09:01Z"_s}},
            {u"24 h"_s, u"2 days"_s, u"18 h"_s, u"90 h"_s, Warning::Due, Warning::Clear},
            {u"007"_s, u"2026-06-04T00:00Z"_s, RateQuota::NotPublished, u"Abuse rate limiting"_s},
            RateFallback::Disabled,
            QList{pinned, fetched},
            QStringList{u"NZD"_s, u"AUD"_s}};
}

struct Example {
    RateCommandRequest request;
    RateCommandPreview reply;
    RateSaveResult result;
};

const RateReportingCurrencyDraft franc{u"CHF"_s};
const RatePreviewAmount converted{u"Tip 9"_s, u"10.00"_s,           u"USD"_s,
                                  u"8.00"_s,  u"Stored snapshot"_s, Conversion::Converted};

// The total deliberately disagrees with the converted amount. Only the server supplies it.
const Example currency{
    {u"change currency"_s, u"revision 009"_s, franc},
    {franc,
     {},
     {},
     QList<RatePreviewAmount>{converted,
                              {u"Gift 2"_s, u"5.10"_s, u"AUD"_s, {}, {}, Conversion::Unconverted}},
     QList<RatePreviewTotal>{{u"Tips and gifts"_s, u"9.99"_s, u"CHF"_s, Coverage::Partial},
                             {u"Gifts"_s, {}, u"CHF"_s, Coverage::Partial}},
     {{u"Gift 2"_s, u"Historical rate missing"_s}}},
    {Outcome::Accepted, 200, u"Display currency changed"_s, u"revision 010"_s, {}}};

// A revised reply must never replace the input on save.
const Example schedule{
    {u"edit schedule"_s, u"revision 009"_s, RateScheduleDraft{u" 06 h "_s}},
    {RateScheduleDraft{u"6 h"_s}, {}, {}, {}, {}, {{u"Interval"_s, u"Whitespace removed"_s}}},
    {Outcome::Accepted, {}, u"Schedule saved"_s, u"revision 011"_s, {}}};

const Example manual{
    {u"fetch now"_s, u"revision 009"_s, RateManualSyncDraft{}},
    {RateManualSyncDraft{},
     {},
     {},
     {},
     {},
     {{u"Sync"_s, u"Manual request"_s}, {u"Automatic schedule"_s, u"Next fetch unchanged"_s}}},
    {Outcome::Accepted, 202, u"Sync requested"_s, u"revision 012"_s, {}}};

const RateOverrideDraft replacement{u"USD"_s, u"CHF"_s, u"0.7500"_s, Kind::Pinned, pin.reference};
const Example replacePin{{u"replace pin"_s, u"revision 009"_s, replacement},
                         {replacement,
                          QList<RatePairChange>{{u"USD"_s, u"CHF"_s, u"4/5"_s, u"0.7500"_s},
                                                {u"CHF"_s, u"USD"_s, u"5/4"_s, u"4/3"_s},
                                                {u"EUR"_s, u"CHF"_s, u"0.88"_s, u"0.825"_s}},
                          QList<RatePinConflict>{},
                          {},
                          {},
                          {}},
                         {Outcome::Accepted, 200, u"Pin replaced"_s, u"revision 013"_s, {}}};

const RateOverrideRemovalDraft removeDraft{u"USD"_s, u"CHF"_s, pin.reference};
const Example removal{
    {u"remove pin"_s, u"revision 009"_s, removeDraft},
    {removeDraft, QList<RatePairChange>{{u"USD"_s, u"CHF"_s, u"4/5"_s, {}}}, {}, {}, {}, {}},
    {Outcome::Accepted, 200, u"Pin removed"_s, u"revision 014"_s, {}}};

const RateHistoricalRateDraft historicalDraft{u"AUD"_s, u"CHF"_s, u"2026-02-01"_s, u"1/2"_s,
                                              u"Archiv Zürich"_s};
const Example history{
    {u"add historical rate"_s, u"revision 009"_s, historicalDraft},
    {historicalDraft,
     {},
     {},
     QList<RatePreviewAmount>{
         converted,
         {u"Gift 2"_s, u"5.10"_s, u"AUD"_s, u"2.55"_s, u"Archiv Zürich"_s, Conversion::Converted}},
     QList<RatePreviewTotal>{{u"Tips and gifts"_s, u"10.55"_s, u"CHF"_s, Coverage::Complete}},
     {}},
    {Outcome::Accepted, 200, u"Historical rate recorded"_s, u"revision 015"_s, {}}};

const Example stale{
    replacePin.request,
    replacePin.reply,
    {Outcome::StaleConflict,
     409,
     u"Kurs geändert"_s,
     {},
     RateSaveConflict{u"revision 021"_s,
                      RateOverrideDraft{u"USD"_s, u"CHF"_s, u"0.83"_s, Kind::Temporary, {}}}}};

class ScriptedSource final : public RateCommandSource {
  public:
    explicit ScriptedSource(const Example &example) : script(example) {}

    RateCommandPreview preview(const RateCommandRequest &request) override {
        previews.append(request);
        return script.reply;
    }

    RateSaveResult save(const RateCommandRequest &request) override {
        saves.append(request);
        return script.result;
    }

    Example script;
    QList<RateCommandRequest> previews;
    QList<RateCommandRequest> saves;
};

void checkSave(const Example &example, const std::optional<RateStatusSnapshot> &next = {}) {
    RateStatusModel status;
    const auto saved = snapshot();
    status.acceptSnapshot(saved);
    ScriptedSource source(example);
    RateCommandPreviewModel model(source);
    QSignalSpy changes(&model, &RateCommandPreviewModel::changed);

    model.showPreview(example.request);
    QCOMPARE(model.preview(), std::optional{example.reply});
    QVERIFY(!model.result());
    QVERIFY(source.saves.isEmpty());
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

class DesktopRateTests : public QObject {
    Q_OBJECT

  private slots:
    void orderedSnapshot() {
        RateStatusModel model;
        QSignalSpy changes(&model, &RateStatusModel::changed);
        QVERIFY(!model.view());
        const auto saved = snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
        QCOMPARE(changes.size(), 1);
    }

    void reversedPairs() {
        RateStatusModel model;
        model.acceptSnapshot(snapshot());
        auto next = snapshot();
        next.version = u"revision 010"_s;
        next.rates = QList{fetched, pinned};
        model.acceptSnapshot(next);
        QCOMPARE(model.view(), std::optional{next});
    }

    void unknownDefaults() {
        const RateStatusSnapshot empty;
        const RateStatusSnapshot expected{{},
                                          {},
                                          {Sync::Unknown, {}, {}, {}, {}},
                                          {{}, {}, {}, {}, Warning::Unknown, Warning::Unknown},
                                          {{}, {}, RateQuota::Unknown, {}},
                                          RateFallback::Unknown,
                                          {},
                                          {}};
        QCOMPARE(empty, expected);
        const RateSyncFailure failure;
        QVERIFY(!failure.failedAt);
        QVERIFY(!failure.nextRetry);
        const RateEntry entry;
        QCOMPARE(entry, (RateEntry{{}, {}, {}, {}, {}, {}, {}, {}}));
        const RateManualOverride overrideInfo;
        QCOMPARE(overrideInfo, (RateManualOverride{{}, Kind::Unknown, {}}));

        const RateReportingCurrencyDraft reporting;
        const RateScheduleDraft interval;
        const RateManualSyncDraft sync;
        const RateOverrideDraft edit;
        const RateOverrideRemovalDraft erase;
        const RateHistoricalRateDraft historical;
        QCOMPARE(reporting, RateReportingCurrencyDraft{{}});
        QCOMPARE(interval, RateScheduleDraft{{}});
        QCOMPARE(sync, RateManualSyncDraft{});
        QCOMPARE(edit, (RateOverrideDraft{{}, {}, {}, Kind::Unknown, {}}));
        QCOMPARE(erase, (RateOverrideRemovalDraft{{}, {}, {}}));
        QCOMPARE(historical, (RateHistoricalRateDraft{{}, {}, {}, {}, {}}));

        const RateCommandPreview preview;
        QCOMPARE(preview, (RateCommandPreview{reporting, {}, {}, {}, {}, {}}));
        const RatePairChange pair;
        QVERIFY(!pair.before);
        QVERIFY(!pair.after);
        const RatePreviewAmount amount;
        QCOMPARE(amount, (RatePreviewAmount{{}, {}, {}, {}, {}, Conversion::Unknown}));
        const RatePreviewTotal total;
        QCOMPARE(total, (RatePreviewTotal{{}, {}, {}, Coverage::Unknown}));
        const RateSaveResult result;
        QCOMPARE(result, (RateSaveResult{Outcome::NotReported, {}, {}, {}, {}}));
        QVERIFY(!RateSaveConflict{}.current);
    }

    void replaceSnapshot() {
        RateStatusModel model;
        model.acceptSnapshot(snapshot());
        const RateStatusSnapshot next{u"revision 010"_s,     {}, {}, {}, {},
                                      RateFallback::Unknown, {}, {}};
        model.acceptSnapshot(next);
        QCOMPARE(model.view(), std::optional{next});
    }

    void syncStates() {
        RateStatusModel model;
        for (const auto state :
             {Sync::Unknown, Sync::NeverSucceeded, Sync::Succeeded, Sync::Failed}) {
            auto saved = snapshot();
            saved.sync.state = state;
            if (state != Sync::Failed)
                saved.sync.failure.reset();
            if (state == Sync::NeverSucceeded || state == Sync::Unknown) {
                saved.sync.lastSuccessfulFetch.reset();
                saved.freshness = {};
                saved.rates.reset();
            }
            model.acceptSnapshot(saved);
            QCOMPARE(model.view(), std::optional{saved});
        }
    }

    void independentWarnings() {
        RateStatusModel model;
        auto saved = snapshot();
        const auto warnings = {Warning::Unknown, Warning::Clear, Warning::Due};
        for (const auto fetch : warnings) {
            for (const auto publication : warnings) {
                saved.freshness.fetchWarning = fetch;
                saved.freshness.publicationWarning = publication;
                model.acceptSnapshot(saved);
                QCOMPARE(model.view(), std::optional{saved});
            }
        }
    }

    void localUsage() {
        RateStatusModel model;
        auto saved = snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
        saved.usage = {u"12"_s, u"2026-06-02T12:00Z"_s, RateQuota::Unknown, {}};
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
    }

    void exactRates() {
        RateStatusModel model;
        auto saved = snapshot();
        saved.rates = QList<RateEntry>{
            fetched,
            {u"CAD"_s,
             u"EUR"_s,
             u"0.61"_s,
             u"0.63"_s,
             u"Frankfurter"_s,
             {},
             {},
             RateManualOverride{u"short adjustment"_s, Kind::Temporary, {}}},
            pinned,
            {u"CHF"_s, u"USD"_s, {}, u"5/4"_s, u"Inverse"_s, {}, {}, pin},
            {u"EUR"_s, u"GBP"_s, {}, u"0.81234567890123456789000"_s, {}, {}, {}, {}}};
        model.acceptSnapshot(saved);
        QCOMPARE(model.view(), std::optional{saved});
    }

    void emptyAndAbsentLists() {
        RateStatusModel status;
        RateStatusSnapshot saved;
        saved.rates = QList<RateEntry>{};
        saved.missingCurrencies = QStringList{};
        status.acceptSnapshot(saved);
        QCOMPARE(status.view(), std::optional{saved});
        status.acceptSnapshot({});
        QCOMPARE(status.view(), std::optional{RateStatusSnapshot{}});

        ScriptedSource source(manual);
        RateCommandPreviewModel model(source);
        const RateCommandPreview empty{RateManualSyncDraft{},     QList<RatePairChange>{},
                                       QList<RatePinConflict>{},  QList<RatePreviewAmount>{},
                                       QList<RatePreviewTotal>{}, {}};
        source.script.reply = empty;
        model.showPreview(manual.request);
        QCOMPARE(model.preview(), std::optional{empty});
        source.script = manual;
        model.showPreview(manual.request);
        QCOMPARE(model.preview(), std::optional{manual.reply});
    }

    void previewInputs() {
        RateStatusModel status;
        const auto saved = snapshot();
        status.acceptSnapshot(saved);
        for (const auto &example : {currency, schedule, manual, replacePin, removal, history}) {
            ScriptedSource source(example);
            RateCommandPreviewModel model(source);
            QSignalSpy changes(&model, &RateCommandPreviewModel::changed);
            model.showPreview(example.request);
            QCOMPARE(changes.size(), 1);
            QCOMPARE(source.previews, QList{example.request});
            QCOMPARE(model.preview(), std::optional{example.reply});
            QVERIFY(source.saves.isEmpty());
            QVERIFY(!model.result());
            QCOMPARE(status.view(), std::optional{saved});
        }
    }

    void acceptedSaves() {
        for (const auto &example : {currency, schedule, manual, replacePin, removal, history}) {
            auto next = snapshot();
            next.version = *example.result.savedVersion;
            checkSave(example, next);
        }
    }

    void unsuccessfulSaves() {
        auto conflicts = replacePin.reply;
        conflicts.conflicts =
            QList<RatePinConflict>{{u"USD"_s, u"EUR"_s, u"pin nine"_s, u"Cross rate conflicts"_s},
                                   {u"CHF"_s, u"USD"_s, u"pin three"_s, u"Inverse conflicts"_s}};
        checkSave({replacePin.request,
                   conflicts,
                   {Outcome::ValidationRejected, 422, u"Resolve both pins"_s, {}, {}}});
        checkSave({history.request, history.reply, {Outcome::Forbidden, 403, u"Denied"_s, {}, {}}});
        checkSave(stale);
        checkSave({removal.request,
                   removal.reply,
                   {Outcome::StaleConflict,
                    409,
                    u"Already removed"_s,
                    {},
                    RateSaveConflict{u"revision 022"_s, {}}}});
        checkSave({manual.request, manual.reply, {Outcome::NotReported, {}, {}, {}, {}}});
    }

    void previewLifecycle() {
        ScriptedSource source(schedule);
        RateCommandPreviewModel model(source);
        QSignalSpy changes(&model, &RateCommandPreviewModel::changed);
        model.requestSave();
        QVERIFY(source.previews.isEmpty());
        QVERIFY(source.saves.isEmpty());
        QVERIFY(!model.preview());
        QVERIFY(!model.result());
        QVERIFY(changes.isEmpty());

        model.showPreview(schedule.request);
        model.requestSave();
        QCOMPARE(model.result(), std::optional{schedule.result});
        source.script = history;
        model.showPreview(history.request);
        QVERIFY(!model.result());
        QCOMPARE(model.preview(), std::optional{history.reply});
        QCOMPARE(source.saves, QList{schedule.request});
        model.requestSave();
        const QList requests{schedule.request, history.request};
        QCOMPARE(source.previews, requests);
        QCOMPARE(source.saves, requests);
        QCOMPARE(model.result(), std::optional{history.result});
    }

    void languageChange() {
        LanguageModel language(u"en_US"_s, {});
        RateStatusModel status;
        const auto saved = snapshot();
        status.acceptSnapshot(saved);
        ScriptedSource source(stale);
        RateCommandPreviewModel model(source);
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

QTEST_GUILESS_MAIN(DesktopRateTests)
#include "desktop_rate_tests.moc"
