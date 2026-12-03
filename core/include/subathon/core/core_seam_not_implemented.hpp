// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdexcept>

namespace subathon::core {
// CORE-009 test-stage scaffold, shared by the split pause lanes and the keyed
// recovery v1 stubs. Thrown only by unimplemented seam stubs so the reviewed tests
// fail red. It derives from std::logic_error and never from std::invalid_argument,
// so refusal assertions cannot pass against a stub. The implementation stage
// removes every throw of it.
class CoreSeamNotImplemented final : public std::logic_error {
  public:
    CoreSeamNotImplemented()
        : std::logic_error("CORE-009 seam is intentionally unimplemented; review tests first") {}
};
} // namespace subathon::core
