// SPDX-License-Identifier: GPL-3.0-or-later
// #1944, sqlite-setup-sections-v1.md §5: the rules of a running event. Their newest save is read at
// a start and in a backup, and one change is saved on the writer.
#include "live_clock_store.hpp"
#include "program.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QCryptographicHash>
#include <limits>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

namespace subathon::server::program {
namespace {
// The context that an arrival under these rules names, as the intake retains one for the Start.
RetainedDocument context_of(const LiveRules &live) {
    return {{RetainedKind::arrival_context, live.context_ref},
            "empty.v1",
            ConfigurationReference{live.file.configuration_ref}};
}

// The file of the Start with only this value of `rules`. Null: the rules are damaged, do not fit
// that file or have another generation limit.
std::unique_ptr<const LiveRules> build(const ServerFileConfiguration &start, std::int64_t revision,
                                       const QByteArray &rules) {
    // Empty would mean the rules of the Start. The size limit of §5 holds before any parsing.
    if (rules.isEmpty() || rules.size() > 262144)
        return {};
    auto applied = apply_saved_sections(start, {}, rules, {});
    auto *file = std::get_if<ServerFileConfiguration>(&applied);
    if (!file)
        return {};
    const auto &fixed = start.rules.data().generation, &limits = file->rules.data().generation;
    if (limits.maximum_depth != fixed.maximum_depth ||
        limits.maximum_generated_events != fixed.maximum_generated_events)
        return {};
    const auto digest = QCryptographicHash::hash(QByteArrayView(file->configuration_ref),
                                                 QCryptographicHash::Sha256);
    return std::make_unique<const LiveRules>(
        LiveRules{revision, std::move(*file), "empty-" + digest.toHex().toStdString()});
}

bool same(const LiveRules *stored, const LiveRules *shown) {
    return stored && shown ? stored->revision == shown->revision &&
                                 stored->file.file_document == shown->file.file_document
                           : stored == shown;
}
} // namespace

bool retains(const SqliteWorkSession &session, const ServerFileConfiguration &file) {
    const SqliteRetainedContextStore store(session);
    const auto matches = [&](const std::string &ref, const QByteArray &bytes) {
        const auto doc = store.find({RetainedKind::configuration, ref});
        return doc && !doc->configuration && doc->document == bytes;
    };
    return matches(file.configuration_ref, file.rules_document) &&
           matches(file.file_ref, file.file_document);
}

std::optional<std::unique_ptr<const LiveRules>>
read_live_rules(const SqliteWorkSession &session, const std::string &installation,
                const ServerFileConfiguration *start, std::int64_t started_revision) {
    const auto row = newest_live_rules(session, installation);
    if (!row)
        return {};
    std::unique_ptr<const LiveRules> live;
    if (row->revision == 0)
        return live;
    if (start && row->revision > started_revision)
        live = build(*start, row->revision, row->document);
    if (!live || !retains(session, live->file))
        return {};
    const auto context = context_of(*live);
    if (SqliteRetainedContextStore(session).find(context.key) != context)
        return {};
    return live;
}

RulesSave Program::stage_live_rules(const SqliteWorkSession &session, const RulesChange &change,
                                    const RulesCheck &check,
                                    std::unique_ptr<const LiveRules> &next) {
    if (const auto off = unavailable()) {
        const bool ready = *off == detail::LiveUnavailable::not_started &&
                           !SqliteApplicationBundleStore(session).read_state();
        return ready ? RulesSave::conflict : RulesSave::unavailable;
    }
    // The store still holds what this run has in force.
    const auto &start = *configuration();
    const auto sections = revisions_in_force(session, installation_, start);
    if (!sections || !retains(session, start))
        return RulesSave::unavailable;
    const auto cut =
        detail::LiveClockStore::editable(session, installation_, start.timer.timer_ref,
                                         {start.configuration_ref, start.timer.config});
    const auto stored = read_live_rules(session, installation_, &start, sections->rules);
    if (!cut || !stored || !same(stored->get(), live_.get()))
        return RulesSave::unavailable;

    const auto &current = live_ ? live_->file : start;
    const auto revision = live_ ? live_->revision : sections->rules;
    if (change.configuration_ref != current.configuration_ref ||
        change.expected_revision != revision)
        return RulesSave::conflict;
    const auto projected = project(cut->head);
    const auto *now = std::get_if<detail::LiveCut>(&projected);
    if (!now || now->head_token != cut->head.token || now->clock_lineage != cut->clock_lineage ||
        now->paused == cut->pause.reasons.empty())
        return RulesSave::unavailable;
    if (now->advanced.lifecycle != core::TimerLifecycle::Active)
        return RulesSave::conflict;
    if (revision == std::numeric_limits<std::int64_t>::max() || now->utc_ms < 0 ||
        change.account_ref.empty() || change.account_ref.size() > 4096)
        return RulesSave::unavailable;

    RulesCandidate candidate;
    if (const auto checked = check(candidate); checked != RulesSave::staged)
        return checked;
    // Everything is allocated before the first write. Only the document of the candidate is used.
    auto live = build(start, revision + 1, candidate.document);
    if (!live || !candidate.settings ||
        candidate.settings->file_document != live->file.file_document)
        return RulesSave::unavailable;
    append_live_rules(session, installation_, live->revision, candidate.document,
                      change.account_ref, now->utc_ms);
    const bool conflicts = retain_server_file(session, live->file).has_value();
    const auto context = conflicts ? RetainDisposition::conflict
                                   : SqliteRetainedContextStore(session).retain(context_of(*live));
    if (context != RetainDisposition::inserted && context != RetainDisposition::already_present)
        detail::CatalogWriterAccess::refuse_closure(session); // Undoes the whole unit and throws.
    next = std::move(live);
    return RulesSave::staged;
}

void Program::publish_live_rules(const SqliteWorkResult &work,
                                 std::unique_ptr<const LiveRules> next) noexcept {
    if (next && work.transaction == TransactionOutcome::committed)
        live_ = std::move(next);
}
} // namespace subathon::server::program
