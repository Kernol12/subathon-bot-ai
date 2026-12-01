// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-016 (#730) tests PR1: the v26 entry's statements and identity literals, without test
// dependencies, so the #730 fixture list (fixture/successor_fixture_entries.inc) can build its
// fixture v26 from the same bytes inside the successor leaf. The statements are the contract's DDL
// block (credential-removal-sql-v1.md r2, SHA-256 1a814bb8...6781) split at its two terminal
// ";\n"; the digest and prefix are the author's probe values (credential-removal-repin-v26.md D3).
#include <array>
#include <string_view>

namespace session_016_v26 {
inline constexpr std::string_view id = "provider-credential-removal-v1";
inline constexpr std::array<std::string_view, 2> statements{
    R"sql(CREATE TABLE subathon_credential_removal_intents(
    installation_ref BLOB NOT NULL REFERENCES subathon_account_installation(installation_ref)
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25
        AND substr(intent_ref,1,1)=X'01'
        AND substr(intent_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    principal_ref BLOB NOT NULL
        CHECK(typeof(principal_ref)='blob' AND length(principal_ref)>0),
    action INTEGER NOT NULL CHECK(typeof(action)='integer' AND action IN (0,1)),
    scope BLOB NOT NULL CHECK(typeof(scope)='blob' AND length(scope) BETWEEN 11 AND 16394),
    selection_ref BLOB NOT NULL CHECK(typeof(selection_ref)='blob' AND length(selection_ref)=25
        AND substr(selection_ref,1,1)=X'02'
        AND substr(selection_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    confirmation_ref BLOB CHECK(confirmation_ref IS NULL OR
        (typeof(confirmation_ref)='blob' AND length(confirmation_ref)=25
        AND substr(confirmation_ref,1,1)=X'03'
        AND substr(confirmation_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF')),
    CHECK((action=0 AND confirmation_ref IS NULL) OR
          (action=1 AND confirmation_ref IS NOT NULL)),
    PRIMARY KEY(installation_ref,intent_ref)
))sql",
    R"sql(CREATE TABLE subathon_credential_removal_audit(
    installation_ref BLOB NOT NULL
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25),
    authority_ref BLOB NOT NULL
        CHECK(typeof(authority_ref)='blob' AND length(authority_ref) BETWEEN 2 AND 4097
            AND substr(authority_ref,1,1) IN (X'01',X'02',X'03',X'04')),
    accepted_utc_ms INTEGER NOT NULL CHECK(typeof(accepted_utc_ms)='integer'),
    disposition INTEGER NOT NULL CHECK(typeof(disposition)='integer' AND disposition IN (0,1)),
    PRIMARY KEY(installation_ref,intent_ref),
    FOREIGN KEY(installation_ref,intent_ref)
        REFERENCES subathon_credential_removal_intents(installation_ref,intent_ref)
))sql"};
inline constexpr std::string_view intents = "subathon_credential_removal_intents";
inline constexpr std::string_view audit = "subathon_credential_removal_audit";
inline constexpr std::string_view digest =
    "bdeed1cfe9817340010c1ec674c89bfbfd8745cad79b0ffa80aa449f1422f742";
inline constexpr std::string_view prefix =
    "482b1541eaa427b60e6a29dc078883f1e1555d037b6427c36df9bbb519a958c4";
// Correction 03 (730.17): the fixture v26 entry's ID; its digest is derived by the fixture list.
inline constexpr std::string_view fixture_id = "fixture-provider-credential-removal-v1";
} // namespace session_016_v26
