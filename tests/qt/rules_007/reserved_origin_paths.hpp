// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// C21's reference intake path (reference_intake.cpp:280), driven in its own translation unit so
// the API-011 fixture headers stay apart from the RULES-007 fixture (tests PR 2a, 776.68).
#include <QtGlobal>

namespace rules_007 {
struct ReferenceReceiptOutcome {
    bool refused;          // ReferenceReceiptCompletion::refusal is present
    bool receipt_returned; // ReferenceReceiptCompletion::receipt is present
    qint64 reserved_rows;  // subathon_receipts rows whose provider is subathon.internal
};
// On API-011's standard reference store (head D): configurations C and D name `provider` as
// their synthetic origin, the connector registers that origin, and a fresh receipt is submitted
// under D through make_receipt_work, whose ingest is reference_intake.cpp:280. The default
// origin synthetic.reference.v1 is the positive control (776.70, I776P2a-1).
ReferenceReceiptOutcome reference_receipt_with_origin(const char *provider);
} // namespace rules_007
