// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-010 S3 (#893): the tests' name for the private server binding (S1/S2
// precedent). The interface lives in server/src/session_ingress.hpp.
#include "session_ingress.hpp"

namespace subathon::server::session_ingress_candidate {
using session_ingress::AdmittedRegistry;
using session_ingress::Binding;
using session_ingress::Handoff;
using session_ingress::Outcome;
using session_ingress::Provenance;
using session_ingress::ReferenceRefusal;
using session_ingress::Sha256;
} // namespace subathon::server::session_ingress_candidate
