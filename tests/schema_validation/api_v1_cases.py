# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent structural cases for the api.v1 package (http-api-v1 revision 2).

Values come from docs/contracts/http-api-v1.md, the common wire contract and the
reference profiles it reuses, never from a validator result. They describe JSON
shapes only, not negotiation outcomes, authentication or runtime support.
"""

_OFFER = {"supported_versions": ["api.v1"], "required_capabilities": []}
_SELECTED = {"selected_version": "api.v1", "capabilities": []}
_IDENTIFIERS_16 = [f"example.v{index}" for index in range(16)]
_IDENTIFIERS_64 = [f"example.c{index}" for index in range(64)]


def _failure(code, correlation=None):
    return {"code": code, "correlation_id": correlation}


# Each tuple is (name, real component name, JSON value, expected validity).
API_V1_CASES = (
    ("identifier.api_v1", "ProtocolIdentifier", "api.v1", True),
    ("identifier.maximum_length", "ProtocolIdentifier", "a" * 64, True),
    ("identifier.too_long", "ProtocolIdentifier", "a" * 65, False),
    ("identifier.uppercase", "ProtocolIdentifier", "Api.v1", False),
    ("identifier.leading_digit", "ProtocolIdentifier", "1api", False),
    ("identifier.empty", "ProtocolIdentifier", "", False),
    ("identifier.final_newline", "ProtocolIdentifier", "api.v1\n", False),
    ("correlation.one_byte", "CorrelationReference", "00", True),
    ("correlation.maximum_bytes", "CorrelationReference", "00" * 256, True),
    ("correlation.too_many_bytes", "CorrelationReference", "00" * 257, False),
    ("correlation.odd_hex", "CorrelationReference", "0", False),
    ("correlation.uppercase", "CorrelationReference", "AB", False),
    ("correlation.empty", "CorrelationReference", "", False),
    ("offer.minimum", "NegotiateRequest", _OFFER, True),
    ("offer.both_versions", "NegotiateRequest",
     {"supported_versions": ["api.v1", "reference.v1"], "required_capabilities": []}, True),
    ("offer.maximum_arrays", "NegotiateRequest",
     {"supported_versions": _IDENTIFIERS_16, "required_capabilities": _IDENTIFIERS_16}, True),
    ("offer.seventeen_versions", "NegotiateRequest",
     {"supported_versions": _IDENTIFIERS_16 + ["api.v1"], "required_capabilities": []}, False),
    ("offer.seventeen_capabilities", "NegotiateRequest",
     {"supported_versions": ["api.v1"], "required_capabilities": _IDENTIFIERS_16 + ["x"]},
     False),
    ("offer.empty_versions", "NegotiateRequest",
     {"supported_versions": [], "required_capabilities": []}, False),
    ("offer.duplicate_version", "NegotiateRequest",
     {"supported_versions": ["api.v1", "api.v1"], "required_capabilities": []}, False),
    ("offer.missing_capabilities", "NegotiateRequest", {"supported_versions": ["api.v1"]}, False),
    ("offer.extra_member", "NegotiateRequest", {**_OFFER, "client": "desktop"}, False),
    ("offer.null_array", "NegotiateRequest",
     {"supported_versions": ["api.v1"], "required_capabilities": None}, False),
    ("offer.numeric_identifier", "NegotiateRequest",
     {"supported_versions": [1], "required_capabilities": []}, False),
    ("selected.empty", "NegotiateResponse", _SELECTED, True),
    ("selected.maximum_capabilities", "NegotiateResponse",
     {"selected_version": "api.v1", "capabilities": _IDENTIFIERS_64}, True),
    ("selected.too_many_capabilities", "NegotiateResponse",
     {"selected_version": "api.v1", "capabilities": _IDENTIFIERS_64 + ["x"]}, False),
    ("selected.reference_version", "NegotiateResponse",
     {"selected_version": "reference.v1", "capabilities": []}, False),
    ("selected.duplicate_capability", "NegotiateResponse",
     {"selected_version": "api.v1", "capabilities": ["example.c", "example.c"]}, False),
    ("selected.missing_capabilities", "NegotiateResponse", {"selected_version": "api.v1"}, False),
    ("selected.extra_member", "NegotiateResponse", {**_SELECTED, "session": "00"}, False),
    ("failure.null_correlation", "CommonFailure", _failure("outcome_unknown"), True),
    ("failure.with_correlation", "CommonFailure", _failure("conflict", "0a1b"), True),
    ("failure.unknown_code", "CommonFailure", _failure("internal_error"), False),
    ("failure.missing_correlation", "CommonFailure", {"code": "conflict"}, False),
    ("failure.message_member", "CommonFailure", {**_failure("conflict"), "message": "x"}, False),
    ("failure.invalid_correlation", "CommonFailure", _failure("conflict", "0"), False),
    ("request.invalid_encoding", "InvalidRequestFailure", _failure("invalid_encoding"), True),
    ("request.invalid_json", "InvalidRequestFailure", _failure("invalid_json"), True),
    ("request.resource_limit", "InvalidRequestFailure", _failure("resource_limit"), False),
    ("request.extra_member", "InvalidRequestFailure",
     {**_failure("invalid_json"), "detail": "x"}, False),
    ("primitive.code", "InvalidPrimitiveFailure", _failure("invalid_primitive"), True),
    ("primitive.wrong_code", "InvalidPrimitiveFailure", _failure("invalid_json"), False),
    ("resource.code", "ResourceLimitFailure", _failure("resource_limit", "ff"), True),
    ("resource.wrong_code", "ResourceLimitFailure", _failure("unavailable"), False),
    ("authorization.code", "NotAuthorizedFailure", _failure("not_authorized"), True),
    ("authorization.wrong_code", "NotAuthorizedFailure", _failure("conflict"), False),
    ("version.code", "IncompatibleVersionFailure", _failure("incompatible_version"), True),
    ("version.wrong_code", "IncompatibleVersionFailure",
     _failure("unsupported_capability"), False),
    ("capability.code", "UnsupportedCapabilityFailure", _failure("unsupported_capability"), True),
    ("capability.wrong_code", "UnsupportedCapabilityFailure",
     _failure("incompatible_version"), False),
    ("unavailable.code", "UnavailableFailure", _failure("unavailable"), True),
    ("unavailable.outcome_unknown", "UnavailableFailure", _failure("outcome_unknown"), False),
    ("conflict.code", "ConflictFailure", _failure("conflict", "00"), True),
    ("conflict.version_code", "ConflictFailure", _failure("incompatible_version"), False),
    ("command.unavailable", "CommandUnavailableFailure", _failure("unavailable"), True),
    ("command.outcome_unknown", "CommandUnavailableFailure", _failure("outcome_unknown"), True),
    ("command.conflict_code", "CommandUnavailableFailure", _failure("conflict"), False),
    ("command.extra_member", "CommandUnavailableFailure",
     {**_failure("outcome_unknown"), "rolled_back": False}, False),
    # Revision 2 (K2): fixed header values from session-transport-v1 section 4.
    ("challenge.exact", "BearerChallengeValue", 'Bearer realm="subathon"', True),
    ("challenge.unquoted_realm", "BearerChallengeValue", "Bearer realm=subathon", False),
    ("challenge.other_scheme", "BearerChallengeValue", 'Basic realm="subathon"', False),
    ("challenge.other_realm", "BearerChallengeValue", 'Bearer realm="example"', False),
    ("challenge.error_parameter", "BearerChallengeValue",
     'Bearer realm="subathon", error="invalid_token"', False),
    ("challenge.final_space", "BearerChallengeValue", 'Bearer realm="subathon" ', False),
    ("reauthenticate.one", "ReauthenticateValue", "1", True),
    ("reauthenticate.true_text", "ReauthenticateValue", "true", False),
    ("reauthenticate.zero", "ReauthenticateValue", "0", False),
    ("reauthenticate.numeric_type", "ReauthenticateValue", 1, False),
    ("reauthenticate.final_space", "ReauthenticateValue", "1 ", False),
)
