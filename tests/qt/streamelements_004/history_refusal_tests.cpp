// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374) row E32 of tests/streamelements_004/EXAMPLES.md: the cut import and
// catch-up refuse visibly (#1303, advisor decisions 374.2 Q6 and 374.3 S1). Every call answers
// exactly HistoryFailure::temporarily_unavailable, which the merged intake mapping shows as
// `unavailable` (connector_intake_start.cpp history_failure). Synthetic requests only.
#include <QtTest>
#include <subathon/server/streamelements_history_refusal.hpp>

namespace intake = subathon::server::connector_intake;
using subathon::server::streamelements_history::HistoryRefusal;

namespace {
// An empty selection, and one with synthetic values in every field.
std::vector<intake::Selection> selections() {
    intake::Selection filled;
    filled.scope = {"installation-1", "streamelements", "synthetic-room", "stream-1"};
    filled.fence = {1, 2, 3, "generation-1"};
    filled.profile = "profile-1";
    return {intake::Selection{}, filled};
}

bool refused(const intake::CutResult &result) {
    const auto *failure = std::get_if<intake::HistoryFailure>(&result);
    return failure && *failure == intake::HistoryFailure::temporarily_unavailable;
}

bool refused(const std::variant<intake::Page, intake::HistoryFailure> &result) {
    const auto *failure = std::get_if<intake::HistoryFailure>(&result);
    return failure && *failure == intake::HistoryFailure::temporarily_unavailable;
}
} // namespace

class StreamElements004HistoryTests final : public QObject {
    Q_OBJECT
  private slots:
    // E32: observe_cut refuses for every cut purpose, with and without a prior frontier.
    void observeCutRefusesEveryPurpose() {
        HistoryRefusal adapter;
        for (const auto &source : selections())
            for (const auto purpose :
                 {intake::CutPurpose::first_connect, intake::CutPurpose::import_upper,
                  intake::CutPurpose::gap_upper, intake::CutPurpose::new_only_handoff,
                  intake::CutPurpose::legacy_adoption})
                for (const auto &frontier :
                     {std::optional<QByteArray>{}, std::optional<QByteArray>{"frontier-1"}}) {
                    const intake::CutRequest request{source, purpose, frontier};
                    QVERIFY2(refused(adapter.observe_cut(request)),
                             "observe_cut answers exactly temporarily_unavailable");
                }
    }

    // E32: fetch_page refuses catch-up and import requests, empty and filled.
    void fetchPageRefusesEveryRequest() {
        HistoryRefusal adapter;
        for (const auto &source : selections())
            for (const auto &operation :
                 {QByteArray{}, QByteArray{"catch-up-1"}, QByteArray{"import-1"}}) {
                intake::HistoryRequest request{};
                request.source = source;
                request.operation = operation;
                request.ordinal = operation.isEmpty() ? 0 : 1;
                if (!operation.isEmpty()) {
                    request.continuation = QByteArray{"continuation-1"};
                    request.frontier = QByteArray{"frontier-1"};
                    request.resolved_start_ms = 1800000000000;
                }
                QVERIFY2(refused(adapter.fetch_page(request)),
                         "fetch_page answers exactly temporarily_unavailable");
            }
    }
};

QTEST_GUILESS_MAIN(StreamElements004HistoryTests)
#include "history_refusal_tests.moc"
