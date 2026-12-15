// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <kofi/webhook.hpp>

namespace subathon::server::kofi_webhook {
namespace adapter = integrations::kofi;
namespace intake = connector_intake;

inline constexpr qsizetype body_limit = 256 * 1024;
struct Request {
    QByteArrayView method, target, content_type, body;
};

// Keep one token per request on the I/O owner. Post must be thread-safe
// and dispatch to that owner. Revoke there on disconnect, even if a reply
// has already been queued. No transport object is accessed from Qt.
class Reply {
  public:
    using Post = std::function<void(std::function<void()>)>;
    Reply(Post, std::function<void(int)> write);
    void revoke() const;
    void finish(int status) const;

  private:
    struct State;
    std::shared_ptr<State> state_;
};

// The owner completes an admitted submission asynchronously on Qt, binding
// its key to this locator. Read only the selected attempt, since API-006
// exact_replay can also replay a settled conflict.
struct Proof {
    intake::AttemptLocator locator;
    core::ReceiptIdentity identity;
    core::ReceiptFacts original;
    core::ReceiptAttempt observed;
};
using Completion = std::function<void(intake::IntakeOutcome, std::optional<Proof>)>;
using Submit = std::function<StorageError(intake::Selection, intake::Item, Completion)>;

struct Binding {
    QByteArray target;
    QObject &qt_owner;
    intake::Selection source;
    adapter::Verify verify;
    Submit submit;
};

// The owner and its borrowed ports must remain admitted until the route
// drains. API-006 rechecks authority, active profile, fence and applicable
// cut on its Qt owner. No provider position or overlap proof is fabricated.
[[nodiscard]] Binding bind(QByteArray target, intake::IntakeOwner &, intake::Selection,
                           adapter::Verify);
void handle(Request, const Binding &, Reply);
} // namespace subathon::server::kofi_webhook
