// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/kofi_webhook.hpp>

#include "sqlite_receipt_read.hpp"

#include <QtEndian>
#include <atomic>

namespace subathon::server::kofi_webhook {
struct Reply::State {
    Post post;
    std::function<void(int)> write;
    std::atomic_bool posted{false};
};

Reply::Reply(Post post, std::function<void(int)> write)
    : state_(std::make_shared<State>(std::move(post), std::move(write))) {}

void Reply::revoke() const {
    state_->posted = true;
    state_->write = {};
}

void Reply::finish(int status) const {
    if (state_->posted.exchange(true))
        return;
    try {
        state_->post([state = state_, status] {
            if (auto write = std::exchange(state->write, {}))
                write(status);
        });
    } catch (...) {
        // An unavailable I/O queue cannot be replaced by a write on Qt.
    }
}

namespace {
using Status = intake::IntakeStatus;

bool committed(const SqliteWorkResult &work) {
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           work.value.has_value();
}

bool recorded(const intake::IntakeOutcome &outcome) {
    if (outcome.admission != StorageError::none || !outcome.completion || !outcome.result)
        return false;
    const auto *work = std::get_if<SqliteWorkResult>(&*outcome.completion);
    const auto &result = *outcome.result;
    // Schema 1 is audit-only. Neither an application nor a contribution is expected.
    return work && committed(*work) && !result.contribution && result.attempt &&
           result.attempt->receipt.value != 0 && result.attempt->ordinal > 0 &&
           (result.status == Status::held || result.status == Status::exact_replay);
}

QByteArray frame(const QByteArray &bytes) {
    const auto length = qToBigEndian(quint32(bytes.size()));
    return QByteArray(reinterpret_cast<const char *>(&length), sizeof(length)) + bytes;
}

int response(const intake::Scope &scope, const intake::Item &item,
             const intake::IntakeOutcome &outcome, const std::optional<Proof> &proof) {
    if (outcome.result && outcome.result->status == Status::conflict)
        return 409;
    if (!recorded(outcome) || !proof || proof->locator != *outcome.result->attempt)
        return 503;
    const core::ReceiptIdentity expected{
        {scope.provider.toStdString(), scope.account.toStdString()},
        (frame(scope.stream) + frame(item.role) + frame(item.identifier_namespace)).toStdString(),
        item.identifier->toStdString()};
    if (proof->identity != expected || proof->observed.observed_facts != item.facts)
        return 503;
    if (proof->original != item.facts ||
        proof->observed.disposition == core::ReceiptDisposition::conflict)
        return 409;
    const bool first = proof->locator.ordinal == 1;
    const auto disposition =
        first ? core::ReceiptDisposition::created : core::ReceiptDisposition::retry;
    if (proof->observed.disposition != disposition ||
        (!first && outcome.result->status != Status::exact_replay))
        return 503;
    return 200;
}

// A held result may precede any write. A settled conflict may return
// exact_replay. Confirm the immutable original and just the selected ordinal
// through the existing owner, without loading all deliveries or writing state.
void confirm(intake::IntakeOwner &owner, const intake::Scope &scope, intake::IntakeOutcome outcome,
             const Completion &done) {
    if (!recorded(outcome)) {
        done(std::move(outcome), {});
        return;
    }
    const auto locator = *outcome.result->attempt;
    auto proof = std::make_shared<std::optional<Proof>>();
    const auto admission = owner.writer.enqueue_work(
        [&owner, scope, locator, proof](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            if (owner.inputs.current_authority &&
                owner.inputs.current_authority(intake::Action::live, scope) ==
                    intake::Authorization::allowed) {
                auto receipt = read_receipt_observation(session, locator.receipt, locator.ordinal);
                if (receipt)
                    proof->emplace(locator, std::move(receipt->original.identity),
                                   std::move(receipt->original.original_facts),
                                   std::move(receipt->attempt));
            }
            session.commit();
            return true;
        },
        [proof, outcome = std::move(outcome), done](SqliteWorkResult work) mutable {
            done(std::move(outcome), committed(work) ? std::move(*proof) : std::nullopt);
        });
    if (admission != StorageError::none)
        done({}, {});
}

void process(const Binding &binding, QByteArrayView type, QByteArrayView body, const Reply &reply) {
    try {
        auto delivery = adapter::receive(binding.verify, binding.source.scope, type, body);
        if (const auto *error = std::get_if<adapter::Failure>(&delivery)) {
            reply.finish(*error == adapter::Failure::malformed              ? 400
                         : *error == adapter::Failure::invalid_verification ? 403
                                                                            : 503);
            return;
        }
        auto &item = std::get<intake::Item>(delivery);
        auto done = [scope = binding.source.scope, item, reply](intake::IntakeOutcome outcome,
                                                                std::optional<Proof> proof) {
            try {
                reply.finish(response(scope, item, outcome, proof));
            } catch (...) {
                reply.finish(503);
            }
        };
        if (binding.submit(binding.source, std::move(item), std::move(done)) != StorageError::none)
            reply.finish(503);
    } catch (...) {
        // No provider input or exception detail crosses the reply boundary.
        reply.finish(503);
    }
}
} // namespace

Binding bind(QByteArray target, intake::IntakeOwner &owner, intake::Selection source,
             adapter::Verify verify) {
    return {std::move(target), owner.writer, std::move(source), std::move(verify),
            [&owner](intake::Selection selection, intake::Item item, Completion done) {
                auto completion = [&owner, scope = selection.scope,
                                   done = std::move(done)](intake::IntakeOutcome outcome) {
                    try {
                        confirm(owner, scope, std::move(outcome), done);
                    } catch (...) {
                        done({}, {});
                    }
                };
                return intake::submit(owner, std::move(selection), intake::Command{std::move(item)},
                                      std::move(completion));
            }};
}

void handle(Request request, const Binding &binding, Reply reply) {
    if (request.method != "POST")
        return reply.finish(405);
    if (binding.target.isEmpty() || request.target != binding.target)
        return reply.finish(404);
    if (request.body.size() > body_limit || request.content_type.size() > 1024)
        return reply.finish(413);
    if (request.body.isEmpty() || request.content_type.isEmpty())
        return reply.finish(400);

    // Copy even views over non-owning transport buffers before returning.
    auto run = [binding, type = request.content_type.toByteArray(),
                body = request.body.toByteArray(), reply] { process(binding, type, body, reply); };
    if (!QMetaObject::invokeMethod(&binding.qt_owner, std::move(run), Qt::QueuedConnection))
        reply.finish(503);
}
} // namespace subathon::server::kofi_webhook
