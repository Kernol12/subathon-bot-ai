// SPDX-License-Identifier: GPL-3.0-or-later
#include "reserved_origin_paths.hpp"

#include "../support/reference_intake_fixture.hpp"

namespace rules_007 {
ReferenceReceiptOutcome reference_receipt_with_origin(const char *provider) {
    using namespace reference_intake_fixture;
    const subathon::core::ReceiptOrigin reserved{provider, "A"};
    auto c = facts("C"), d = facts("D", 3600000);
    c.projection.synthetic_origin = d.projection.synthetic_origin = reserved;
    ReferenceConfigurationArchive configuration{{{"C", c}, {"D", d}}};
    File file; // API-011's standard store, head D installed.
    Sampler sampler;
    Entropy entropy;
    SqliteReferenceAuthoritySource authority;
    ReferenceApplicationAdapters runtime(configuration, authority, sampler, entropy,
                                         ReferenceClockAnchor{committed(), {100, 1000}});
    ReferenceIntake intake(configuration, sampler, entropy, file.db.clock, {"Q", reserved, "N"},
                           &runtime);
    Completion<ReferenceReceiptCompletion> out;
    out.run(file.db.writer,
            intake.make_receipt_work("D", {"Q", "reserved-event", {}, QByteArray("", 0)},
                                     out.callback()));
    const auto rows = file.observer->rows(
        "SELECT count(*) FROM subathon_receipts WHERE provider=CAST('subathon.internal' AS BLOB)");
    require(rows.size() == 1, "Reserved-row count");
    return {out.result->refusal.has_value(), out.result->receipt.has_value(),
            rows[0][0].toLongLong()};
}
} // namespace rules_007
