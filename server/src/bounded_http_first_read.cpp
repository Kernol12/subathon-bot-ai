// SPDX-License-Identifier: GPL-3.0-or-later
// R4 correction 20 (SESSION-012, #606): interface stub of the successor foundation's
// first-read observation. Fail closed: it reports no first read and never invents a value,
// so every reader's D stays unknown. #606's implementation stage replaces it.
#include <subathon/server/bounded_http.hpp>

namespace subathon::server::bounded_http {
Result<FirstRead> take_first_read(Request &) noexcept { return Error::unavailable; }
} // namespace subathon::server::bounded_http
