// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdexcept>
#include <subathon/core/historical_display.hpp>

namespace subathon::core {
DisplayReport convert_historical_display(std::string_view, DisplayDay,
                                         std::span<const DisplayInput>) {
    throw std::logic_error("RATES-008 historical display conversion is not implemented");
}
} // namespace subathon::core
