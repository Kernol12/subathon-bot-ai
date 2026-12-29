// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore_review.hpp"

#include "live_clock_store.hpp"
#include "restore.hpp"
#include "setup_status.hpp"

#include <QCryptographicHash>
#include <QtEndian>
#include <sodium.h>
#include <stdexcept>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>

namespace subathon::server::program::restore_review {
namespace {
// Absent for the current owner, whose account it gives.
std::optional<Failure> refused(const Ports &ports, const SessionLookupRequest &proof,
                               const SqliteWorkSession &session, std::string &account) {
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    SqliteAccountSessionUnit accounts(session, scope);
    using enum milestone::Access;
    switch (milestone::authorize(
        ports.current(), proof, accounts, ports.clock, [&](const ResolvedAccountSession &actor) {
            if (actor.installation_ref != ports.copy.installation)
                return unavailable;
            account = actor.account_ref;
            const auto trust = combined_permission_graph_trust();
            const auto graph =
                SqlitePermissionGraphUnit(session, actor.installation_ref, trust).load();
            return setup::owner(std::get_if<StoredPermissionGraph>(&graph), account);
        })) {
    case permit:
        return {};
    case unauthorized:
        return Failure::unauthorized;
    case denied:
        return Failure::denied;
    case unavailable:
        break;
    }
    return Failure::unavailable;
}

// Every member with its length. The current time is only in it as `hard_end_reached`.
QByteArray revision_of(const Ports &ports, const Review &review, const std::string &head) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto add = [&](const QByteArray &member) {
        char size[8];
        qToBigEndian<quint64>(quint64(member.size()), size);
        hash.addData(QByteArrayView(size, 8));
        hash.addData(member);
    };
    const auto number = [&](qint64 value) { add(QByteArray::number(value)); };
    add("subathon.restore-review.v1");
    add(ports.copy.restore_ref);
    number(review.continued);
    number(review.restored_utc_ms);
    number(review.timer.has_value());
    if (const auto &timer = review.timer) {
        add(QByteArray::fromStdString(head));
        for (const qint64 value :
             {qint64(timer->state.lifecycle), qint64(timer->state.phase),
              qint64(timer->state.main_remaining_ms), qint64(timer->state.grace_remaining_ms),
              qint64(timer->state.awaiting_confirmation), qint64(timer->saved_utc_ms),
              qint64(timer->hard_end_reached), qint64(timer->pauses.size())})
            number(value);
        for (const auto pause : timer->pauses)
            number(qint64(pause));
        add(timer->hard_end_utc_ms ? QByteArray::number(qint64(*timer->hard_end_utc_ms))
                                   : QByteArray());
    }
    return hash.result();
}

std::int64_t time(const Ports &ports) {
    const auto now = ports.clock.sample_current();
    if (const auto *sample = std::get_if<SessionClockSample>(&now))
        return sample->now_utc_ms;
    throw std::runtime_error("The time is unavailable");
}

// It throws on damaged or contradictory data.
Review facts(const Ports &ports, const SqliteWorkSession &session, std::int64_t now) {
    const auto newest = newest_restore(session);
    const bool continued = restore_decided(session, ports.copy.restore_ref);
    if (!newest || newest->restore_ref != ports.copy.restore_ref || newest->decided != continued ||
        newest->contradicts_itself())
        throw std::runtime_error("The copy neither waits nor is continued");
    Review review{continued, newest->restored_utc_ms, {}, {}};
    const auto &file = ports.copy.configuration;
    const auto saved =
        detail::LiveClockStore::saved(session, ports.copy.installation, file.timer.timer_ref,
                                      {file.configuration_ref, file.timer.config});
    if (saved) {
        const auto &end = file.timer.config.hard_end_utc_ms;
        review.timer = {saved->timer, saved->pause.reasons, saved->utc_ms, end, end && now >= *end};
    }
    review.revision = revision_of(ports, review, saved ? saved->head_token : std::string());
    return review;
}

bool rolled_back(const SqliteWorkResult &work) {
    return work.transaction == TransactionOutcome::rolled_back &&
           work.error == WorkError::not_committed;
}
} // namespace

std::variant<Failure, Review> read(const Ports &ports, const SessionLookupRequest &proof) {
    std::optional<Failure> refusal;
    Review review;
    const auto work =
        ports.copy.writer.run_idle_owner_work([&](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            std::string account;
            refusal = refused(ports, proof, session, account);
            if (!refusal)
                review = facts(ports, session, time(ports));
            session.rollback();
            return {};
        });
    if (!rolled_back(work))
        return Failure::unavailable;
    if (refusal)
        return *refusal;
    return review;
}

std::optional<Failure> proceed(const Ports &ports, const SessionLookupRequest &proof,
                               const QByteArray &expected) {
    std::optional<Failure> refusal;
    bool settled = false; // Without a write: refused, or continued before.
    QByteArray decision;
    const auto work =
        ports.copy.writer.run_idle_owner_work([&](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            std::string account;
            refusal = refused(ports, proof, session, account);
            settled = refusal.has_value();
            const auto now = settled ? 0 : time(ports);
            if (!settled) {
                const auto review = facts(ports, session, now);
                if (!review.continued && review.revision != expected)
                    refusal = Failure::conflict;
                settled = review.continued || refusal;
            }
            if (settled) {
                session.rollback();
                return {};
            }
            decision = decide_restore(session, ports.copy.restore_ref, expected, account, now);
            session.commit();
            return decision;
        });
    if (settled && rolled_back(work))
        return refusal;
    if (work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
        work.value == QVariant(decision))
        return {};
    return work.transaction == TransactionOutcome::rolled_back ||
                   work.transaction == TransactionOutcome::not_started
               ? Failure::unavailable
               : Failure::unknown;
}
} // namespace subathon::server::program::restore_review
