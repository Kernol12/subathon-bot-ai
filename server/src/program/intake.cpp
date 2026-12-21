// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
namespace {
class LaneRegistry final : public connector_intake::StartupProfileRegistry {
  public:
    std::shared_ptr<const connector_intake::StartupProfile>
    select(const connector_intake::Scope &, const QByteArray &, const QByteArray &) override {
        throw Inert{};
    }
};
} // namespace

struct IntakeAuthority::State {};
IntakeAuthority::IntakeAuthority(QString, IntakePolicy, ServerFileConfiguration, const LaneSet &) {}
IntakeAuthority::~IntakeAuthority() = default;
connector_intake::StartupDecision
IntakeAuthority::resolve(const SqliteWorkSession &,
                         const connector_intake::StartupAuthorityRequest &) {
    // The inherited decision type has no tests-stage alternative.
    throw Inert{};
}
std::variant<Inert, connector_intake::Authorization>
IntakeAuthority::current(connector_intake::Action, const connector_intake::Scope &) const {
    return Inert{};
}

struct Intake::State {};
Intake::Intake(Program &, ProviderIO, IntakePolicy) {}
Intake::~Intake() = default;
void Intake::enroll() {}
void Intake::drive(Completion done) { done({}); }
void Intake::stop(Drained done) { done(); }
IntakeResult Intake::status() const { return {}; }
void Intake::receive(connector_intake::Selection, connector_intake::Item, core::ReceiptArrival,
                     Completion done) {
    done({});
}
std::variant<Inert, connector_intake::DisjointnessVerdict>
Intake::validate(const connector_intake::Selection &, const connector_intake::Item &) const {
    return Inert{};
}
Answer<connector_intake::CapturedSupport>
Intake::capture(const streamelements_intake::DeliveryContext &,
                const connector_intake::Item &) const {
    return Inert{};
}
} // namespace subathon::server::program
