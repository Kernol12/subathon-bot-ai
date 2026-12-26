// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules_setup_json.hpp"

// #1784, first commit: declarations that link and do nothing.
namespace subathon::desktop::rules_json {

Reading decode(const HttpReply &) { return {}; }
QVariantMap display(const Change &, const QLocale &) { return {}; }

} // namespace subathon::desktop::rules_json
