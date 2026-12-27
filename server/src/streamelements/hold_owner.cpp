// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/streamelements_hold_owner.hpp>

#include <QThread>
#include <QtEndian>
#include <memory>
#include <stdexcept>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/connector_history_profile.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <utility>

namespace subathon::server::streamelements_intake {
namespace {
namespace astro = streamelements_astro;
using astro::Status;

// Use the same receipt namespace as connector_intake_live.cpp for an ordinary tip.
std::string stored_namespace() {
    std::string result;
    for (auto field : {stream, item_role, identifier_namespace}) {
        const auto size = qToBigEndian(quint32(field.size()));
        result.append(reinterpret_cast<const char *>(&size), sizeof(size));
        result.append(field);
    }
    return result;
}

// Ingest borrows this for one frame. Its private admission only transfers the command.
class Handoff final : public astro::HoldOwner {
  public:
    explicit Handoff(const intake::Scope &selected) : selected_(selected) {}

    Status submit(astro::Attempt attempt) override {
        if (!matches(attempt.installation, attempt.stream, attempt.receipt.identity.origin))
            return Status::source_binding_failure;
        command = to_item(attempt);
        return Status::admitted;
    }

    Status retain_overflow(astro::NumericOverflow overflow) override {
        auto &identity = overflow.identity;
        if (!matches(overflow.installation, overflow.stream, identity.origin))
            return Status::source_binding_failure;
        auto key =
            QByteArray::fromStdString(identity.identifier_namespace + ":" + identity.opaque_id);
        identity.identifier_namespace = stored_namespace();
        command = intake::AmountOverflow{std::move(key),
                                         std::move(identity),
                                         std::move(overflow.payment_reference),
                                         QByteArray::fromStdString(overflow.original_decimal),
                                         QByteArray::fromStdString(overflow.currency),
                                         std::move(overflow.arrival)};
        return Status::admitted;
    }

    std::optional<intake::Command> command;

  private:
    // Check the source before to_item drops the installation and origin.
    bool matches(const std::string &installation, const std::string &source_stream,
                 const core::ReceiptOrigin &origin) const {
        return !command && source_stream == stream && origin.provider == provider &&
               selected_ == scope(QByteArray::fromStdString(installation),
                                  QByteArray::fromStdString(origin.source_account));
    }

    const intake::Scope &selected_;
};

// Reconstruct only the #371 inputs retained by the Item and its bound delivery.
astro::Attempt capture_attempt(const DeliveryContext &context, const intake::Item &item) {
    const auto &source = context.source.scope;
    core::ReceiptIdentity identity{{source.provider.toStdString(), source.account.toStdString()},
                                   item.identifier_namespace.toStdString(),
                                   item.identifier.value_or(QByteArray{}).toStdString()};
    return {source.installation.toStdString(),
            source.stream.toStdString(),
            {std::move(identity), item.facts, context.arrival},
            item.evidence,
            context.policy,
            astro::Moderation::unknown,
            item.source_time == intake::SourceTimeQuality::reliable
                ? astro::SourceTimeQuality::reliable
                : astro::SourceTimeQuality::absent,
            {},
            {}};
}

// Intake can ask for arrival before its H4 check. Never send overflow to valuation.
bool overflows(const core::ReceiptMoney &money) {
    try {
        (void)core::parse_decimal(money.original_decimal);
    } catch (const std::length_error &) {
        return true;
    } catch (const std::invalid_argument &) {
        // H4 leaves short malformed amounts on the ordinary path.
    }
    return false;
}

// Only a normally completed writer or application turn can support an Astro verdict.
bool acknowledged(const intake::IntakeTerminal &terminal) {
    if (const auto *work = std::get_if<SqliteWorkResult>(&terminal))
        return work->transaction == TransactionOutcome::committed &&
               work->error == WorkError::none && work->value.has_value();
    const auto &service = std::get<ApplicationServiceCompletion>(terminal);
    return service.transaction == TransactionOutcome::committed &&
           service.work_error == WorkError::none && !service.failure &&
           service.response.has_value();
}

// Replay and conflict describe the delivery even when the key carries a retained hold.
std::optional<Status> verdict(HoldCall call, const intake::IntakeResult &result) {
    using Reason = intake::HoldReason;
    using State = intake::IntakeStatus;
    if (result.status == State::exact_replay)
        return Status::retry;
    if (result.status == State::conflict)
        return Status::conflict;
    if (call == HoldCall::retain_overflow) {
        if (result.status == State::held && result.hold == Reason::numeric_overflow)
            return Status::held;
        return {};
    }
    if (call == HoldCall::receive) {
        if (result.status != State::committed)
            return {};
        if (!result.custody)
            return Status::recorded;
        return result.hold == Reason::repeated_payment_reference ? Status::held : Status::admitted;
    }
    switch (result.status) {
    case State::held:
        if (result.hold == Reason::repeated_payment_reference)
            return Status::held;
        if (!result.hold && result.attempt)
            return Status::recorded;
        return {};
    case State::record_only:
        return Status::recorded;
    case State::pending_review:
        return Status::pending_review;
    case State::applied:
        return Status::admitted;
    default:
        return {};
    }
}
} // namespace

// Bind one delivery. The plan producer owns valuation and effects, #371 owns admission.
ItemCapture bind_capture(DeliveryContext context, ItemCapture plan) {
    if (!plan || context.evidence_policy_ref.empty())
        return {};
    return [context = std::move(context), plan = std::move(plan)](const intake::Item &item) {
        if (item.facts.money && overflows(*item.facts.money)) {
            intake::CapturedSupport support{};
            support.arrival = context.arrival;
            return support;
        }
        const auto attempt = capture_attempt(context, item);
        auto conditions =
            astro::capture_support(attempt, context.authority, context.evidence_policy_ref)
                .conditions;
        conditions.settlement_admission = astro::settlement_admission(attempt, context.settlement);
        auto support = plan(item);
        support.arrival = context.arrival;
        conditions.valuation.resolution_ref =
            std::move(support.conditions.valuation.resolution_ref);
        conditions.valuation.missing_rate = support.conditions.valuation.missing_rate;
        support.conditions = std::move(conditions);
        return support;
    };
}

// Keep the entire outcome even when Astro cannot represent the result.
DeliveryOutcome project(HoldCall call, intake::IntakeOutcome outcome) {
    std::optional<Status> status;
    if (outcome.admission == StorageError::none && outcome.result && outcome.completion &&
        acknowledged(*outcome.completion))
        status = verdict(call, *outcome.result);
    return {std::move(outcome), status};
}

namespace {
// Ingest synchronously, then let the selected intake owner complete its single command. A cut
// sends an ordinary tip to the rules.
DeliveryAdmission hand_over(intake::IntakeOwner &owner, DeliveryContext context,
                            std::string_view frame, std::uint64_t generation,
                            const astro::AcknowledgedRoute &route, astro::CoverageJournal &journal,
                            rule_intake::Capture cut, DeliveryCompletion completion) {
    if (!completion)
        return StorageError::invalid_work;
    if (QThread::currentThread() != owner.writer.thread())
        return StorageError::wrong_thread;

    Handoff handoff(context.source.scope);
    const auto status =
        astro::ingest(frame, generation, route, context.arrival, context.policy, handoff, journal);
    if (!handoff.command || status != Status::admitted)
        return status;
    if (!owner.inputs.current_authority)
        return StorageError::invalid_work;

    const auto selected = context.source;
    auto *item = std::get_if<intake::Item>(&*handoff.command);
    const auto call = !item ? HoldCall::retain_overflow
                      : cut ? HoldCall::receive
                            : HoldCall::submit;
    auto inputs = std::make_shared<intake::OwnerInputs>(owner.inputs);
    if (item) {
        inputs->capture = bind_capture(std::move(context), std::move(inputs->capture));
        if (!inputs->capture)
            return StorageError::invalid_work;
    }
    // The chain copies the composition but borrows its inputs through the final callback.
    intake::IntakeOwner bound{owner.writer,      owner.startup,  *inputs,   owner.history,
                              owner.successor,   owner.gap,      owner.cut, owner.handoff,
                              owner.application, owner.execution};
    auto done = [inputs, call, completion = std::move(completion)](intake::IntakeOutcome outcome) {
        completion(project(call, std::move(outcome)));
    };
    if (call == HoldCall::receive)
        return rule_intake::receive(bound, selected, live_item(std::move(*item)), std::move(cut),
                                    std::move(done));
    return intake::submit(bound, selected, std::move(*handoff.command), std::move(done));
}
} // namespace

DeliveryAdmission deliver(intake::IntakeOwner &owner, DeliveryContext context,
                          std::string_view frame, std::uint64_t generation,
                          const astro::AcknowledgedRoute &route, astro::CoverageJournal &journal,
                          DeliveryCompletion completion) {
    return hand_over(owner, std::move(context), frame, generation, route, journal, {},
                     std::move(completion));
}

DeliveryAdmission deliver_live(intake::IntakeOwner &owner, DeliveryContext context,
                               std::string_view frame, std::uint64_t generation,
                               const astro::AcknowledgedRoute &route,
                               astro::CoverageJournal &journal, rule_intake::Capture cut,
                               DeliveryCompletion completion) {
    if (!cut)
        return StorageError::invalid_work;
    return hand_over(owner, std::move(context), frame, generation, route, journal, std::move(cut),
                     std::move(completion));
}

} // namespace subathon::server::streamelements_intake
