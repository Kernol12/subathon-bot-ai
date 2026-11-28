// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../api_029/startup_fixture.hpp"

namespace api_034_fixture {
using namespace api_029_fixture;

enum class EnrollmentAction { enroll_source, inspect };

struct EnrollmentRequest {
    Scope existing;
    Fence expected;
    qint64 expected_policy;
    StartupLane incoming;
    QByteArray configuration;
};

struct EnrollmentPermit {
    QByteArray decision;
};
using EnrollmentAuthority =
    std::function<std::variant<StartupDenied, StartupUnavailable, EnrollmentPermit>(
        const SqliteWorkSession &, EnrollmentAction, const Scope &, qint64)>;

// The implementation binds this adapter by forwarding request, action and authority
// to the production entry. Setup and current configuration belong to the fixture.
// Installation authority uses the installation-only scope and next policy revision.
inline StartupResult enroll(Fixture &fixture, const EnrollmentRequest &request,
                            EnrollmentAction action, const EnrollmentAuthority &resolve) {
    class AuthorityAdapter final : public StartupAuthority {
      public:
        explicit AuthorityAdapter(const EnrollmentAuthority &resolve) : resolve_(resolve) {}

        StartupDecision resolve(const SqliteWorkSession &session,
                                const StartupAuthorityRequest &request) override {
            if (!request.policy_revision || (request.action != StartupAction::enroll_source &&
                                             request.action != StartupAction::inspect))
                return StartupUnavailable{};
            const auto action = request.action == StartupAction::inspect
                                    ? EnrollmentAction::inspect
                                    : EnrollmentAction::enroll_source;
            return std::visit(
                [&](auto decision) -> StartupDecision {
                    if constexpr (std::is_same_v<decltype(decision), EnrollmentPermit>)
                        return StartupPermit{request.action,
                                             request.scope,
                                             "fixture-principal",
                                             "fixture-account",
                                             "fixture-permissions",
                                             "fixture-actor",
                                             std::move(decision.decision),
                                             request.policy_revision};
                    else
                        return decision;
                },
                resolve_(session, action, request.scope, *request.policy_revision));
        }

      private:
        const EnrollmentAuthority resolve_;
    };

    LaterEnrollmentRequest intent{request.existing, request.expected, request.expected_policy,
                                  request.incoming, request.configuration};
    auto authority = std::make_shared<AuthorityAdapter>(resolve);
    StartupOwner owner(fixture.store.writer(), fixture.configuration, fixture.registry, *authority,
                       session_lookup);
    auto outcome = std::make_shared<std::optional<StartupOutcome>>();
    auto complete = [outcome, authority](StartupOutcome result) {
        outcome->emplace(std::move(result));
    };
    const auto admission = action == EnrollmentAction::inspect
                               ? inspect_enrollment(owner, std::move(intent), std::move(complete))
                               : enroll_source(owner, std::move(intent), std::move(complete));
    require(admission == StorageError::none && !outcome->has_value(),
            "Enrollment is admitted and completes asynchronously");
    require(QTest::qWaitFor([outcome] { return outcome->has_value(); }, 10000) &&
                (*outcome)->work && (*outcome)->result,
            "Enrollment's writer decision is acknowledged");
    catalog::finance::normal(*(*outcome)->work);
    return std::move(*(*outcome)->result);
}
} // namespace api_034_fixture
