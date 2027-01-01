// SPDX-License-Identifier: GPL-3.0-or-later
// #1944 part 2: what a new arrival records while the rules of a running event change, by
// sqlite-setup-sections-v1.md §5. Shared by L25 to L30, L33, L34 and L36 to L38 of intake_tests.cpp
// and by L31 and L32 of credit_tests.cpp. The rows queue the real save, because no route calls it
// yet. The reference and the context that an arrival has to name come from the bytes of the file.
#pragma once
#include "connector_intake_owner_p.hpp"
#include "credit_fixture.hpp"
#include "live_rules_cases.hpp"

namespace live_arrival {
using namespace api009a4;
using live_rules::Live;

// The save with this revision of the rules in `start`, in the compact form and with new versions.
// Each text occurs once.
inline Live changed(const QByteArray &start, qint64 revision,
                    const std::vector<std::pair<QByteArray, QByteArray>> &edits) {
    auto rules =
        QJsonDocument::fromJson(live_rules::rules_of(start)).toJson(QJsonDocument::Compact);
    rules.replace(R"("version_ref":"1")",
                  R"("version_ref":"setup/)" + QByteArray::number(revision) + "/0\"");
    for (const auto &[from, to] : edits)
        rules = edit(rules, from, to);
    return live_rules::live(start, revision, rules);
}
// A Cheer of 250 bits adds 7,000 ms instead of 5,000.
inline Live more_time(const Credit &c) {
    return changed(c.r.bytes, 1, {{R"("fixed":"5000")", R"("fixed":"7000")"}});
}
// A tip adds 1,000 ms instead of 5,000 and 1 point instead of 2.5.
inline Live less(const QByteArray &start,
                 const std::vector<std::pair<QByteArray, QByteArray>> &more = {}) {
    std::vector<std::pair<QByteArray, QByteArray>> edits{
        {R"("fixed":"5000")", R"("fixed":"1000")"},
        {R"("fixed":"2500000")", R"("fixed":"1000000")"}};
    edits.insert(edits.end(), more.begin(), more.end());
    return changed(start, 1, edits);
}
// The rules of the Start, before any save.
inline Live at_start(const Credit &c) {
    return live_rules::live(c.r.bytes, 0, live_rules::rules_of(c.r.bytes));
}

// The save of `x` by A, from the rules that are in force at this call.
inline live_rules::Ask asking(const Credit &c, const Live &x) {
    return {x, live_rules::view_of(*c.r.program).ref, x.revision - 1};
}
// `x` is in force, and the settings of the Start stay.
inline void in_force(const Credit &c, const Live &x) {
    const auto *live = c.r.program->live_rules();
    require(live && live->file.configuration_ref == x.ref.toStdString() &&
                live->context_ref == x.context.toStdString() && live->revision == x.revision,
            "the saved rules are in force");
    require(c.r.program->configuration()->file_document == c.r.bytes, "the Start stays");
}
inline Live saves(Credit &c, const Live &x) {
    live_rules::ends(live_rules::queue(c.r, asking(c, x)), "staged committed", 1);
    in_force(c, x);
    return x;
}

// Where and when support came in, which no save changes.
struct Source {
    QByteArray connection;
    qint64 utc = 1000;
};
// This attempt of the receipt names the rules `x` in its row and in its entry with the capture, and
// so do the receipt and the link of its custody if it is the first one.
inline void arrived(Credit &c, const Live &x, const Source &source, int receipt = 1,
                    int attempt = 1) {
    const auto id = "X'" + encode_receipt_uint64(std::uint64_t(receipt)).toHex() + '\'';
    const auto what = "receipt " + std::to_string(receipt) + ", attempt " + std::to_string(attempt);
    const QString arrival =
        "SELECT server_timestamp_utc_ms,connection_ref,configuration_ref,modifier_context_ref FROM "
        "subathon_receipt";
    const SqlRows expected{{source.utc, source.connection, x.ref, x.context}};
    const QString number = QString::number(attempt);
    require(c.r.inspect(arrival + "_attempts WHERE receipt_id=" + id + " AND ordinal=" + number) ==
                expected,
            what + ": the rules, the time and the connection of the attempt");
    const auto entry = c.r.inspect("SELECT arrival_ms,configuration_ref,modifier_context_ref,"
                                   "provenance FROM subathon_intake_entries WHERE receipt_id=" +
                                   id + " AND attempt_ordinal=" + number);
    require(entry.size() == 1 && entry[0].first(3) == SqlRow{source.utc, x.ref, x.context},
            what + ": its entry");
    c.work([&](auto &s) {
        const auto kept = ci::owner::load_capture(s, entry[0][3].toByteArray());
        require(kept && kept->support.arrival ==
                            core::ReceiptArrival{source.utc, source.connection.toStdString(),
                                                 x.ref.toStdString(), x.context.toStdString()},
                what + ": its capture");
        const SqliteRetainedContextStore store(s);
        const auto context = store.find({RetainedKind::arrival_context, x.context.toStdString()});
        require(context && context->document == x.text && context->configuration &&
                    context->configuration->reference == x.ref.toStdString(),
                what + ": the context with its link");
    });
    if (attempt > 1)
        return;
    require(c.r.inspect(arrival + "s WHERE receipt_id=" + id) == expected, what + ": the receipt");
    for (const auto &row : c.r.inspect("SELECT configuration_ref FROM subathon_rule_intake JOIN "
                                       "subathon_retained_contexts ON reference=capture_ref WHERE "
                                       "receipt_id=" +
                                       id))
        require(row == SqlRow{x.ref}, what + ": the link of its custody");
}
// The one hold of an amount of 600 digits names the rules `x`, and nothing else is stored.
inline void overflowed(Credit &c, const Live &x, const Source &source, const QByteArray &amount) {
    require(c.r.inspect("SELECT arrival_ms,connection_ref,configuration_ref,modifier_context_ref,"
                        "amount_length,amount_sha256 FROM subathon_intake_holds") ==
                SqlRows{{source.utc, source.connection, x.ref, x.context, 600,
                         QCryptographicHash::hash(amount, QCryptographicHash::Sha256)}},
            "one hold with its rules and all 600 digits");
    require(!c.r.count("subathon_receipts") && !c.r.count("subathon_intake_entries") &&
                !c.r.count("subathon_app_effects") && c.follows(80000),
            "no receipt and no effect");
}

// TEMPORARY, only while the program does not bind an arrival: uses its binder as soon as there is
// one, and else the owner as it is today.
template <class Inputs, class P> void bind(Inputs &inputs, const P &program) {
    if constexpr (requires { inputs.bind_arrival; })
        inputs.bind_arrival = [&program](auto &arrival) { bind_arrival(program, arrival); };
}
// TEMPORARY, the same for the source of new children: else the frozen rules of today.
template <class P> auto children(P &program, const rs::RootCapture &frozen) {
    if constexpr (requires { make_rule_arrivals(program, std::string("I"), std::string("A")); })
        return make_rule_arrivals(program, std::string("I"), std::string("A"));
    else
        return rule_intake::Arrivals("I", frozen, 1);
}
} // namespace live_arrival
