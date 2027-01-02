# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent structural cases for the api.v1 package (http-api-v1 revision 25 to 47,
http-api-timer-commands-v1 revision 2, http-api-milestone-progress-v1 revision 4 (#1793),
http-api-overlay-reads-v1 revision 2 (#1793),
http-api-timer-lifecycle-v1 revision 3 to 4 (#2069), http-api-owner-setup-v1 revision 1 and
http-api-login-v1 revision 1, http-api-setup-status-v1 revision 3,
http-api-setup-trial-v1 revision 2 to 3 (#1680), http-api-provider-status-v1 revision 2 to 3,
http-api-setup-time-v1 revision 3,
http-api-setup-rules-v1 revision 3 to 8 (#1760, #1774, #1761, #1837, #1944),
http-api-overlay-links-v1 revision 2,
http-api-twitch-setup-v1 revision 3,
http-api-streamelements-setup-v1 revision 5,
http-api-contribution-review-v1 revision 1 to 7 (#1847, #1576, #1967, #1986),
http-api-overlay-scenes-v1 revision 1 and http-api-scenes-v1 revision 1 (#1849),
http-api-backups-v1 revision 1 to 3 (#1874, #1959, #1960),
http-api-restore-v1 revision 1 (#1877),
http-api-credited-support-v1 revision 1 (#2029),
http-api-support-refund-v1 revision 1 (#2029),
http-api-rates-v1 revision 1 (#1927),
http-api-own-sessions-v1 revision 1 (#976)).

Values come from docs/contracts/http-api-v1.md, the common wire contract and the
reference profiles it reuses, never from a validator result. They describe JSON
shapes only, not negotiation outcomes, authentication or runtime support.
"""

import json
from pathlib import Path

_STEPS = [{"step": name, "state": state} for name, state in (
    ("owner", "done"), ("public_url", "done"), ("language", "not_available"),
    ("timezone", "not_available"), ("reporting_currency", "done"), ("services", "open"),
    ("timer", "done"), ("rules", "open"), ("milestones", "open"), ("scene", "not_available"),
    ("simulation", "not_available"), ("start", "open"))]
_TWITCH = {"provider": "twitch", "configured": False, "linked": None}
_SE = {"provider": "streamelements", "configured": False, "linked": None}
_STATUS = {"steps": _STEPS, "start_blockers": [], "reporting_currency": "EUR",
           "timer_initial_ms": "1", "timer_maximum_ms": None, "rule_count": "0",
           "milestone_count": "0", "providers": [_TWITCH, _SE]}
_TIME = {"initial_main_ms": "1", "maximum_main_ms": None, "hard_end_utc_ms": None, "end_mode": "grace",
         "grace_duration_ms": "0", "grace_reuse": "fresh", "revision": "0", "editable": True}
_SAVE = {**{key: value for key, value in _TIME.items() if key not in ("revision", "editable")},
         "operation_id": "01", "expected_revision": "0"}
_MAXIMUM = "9223372036854775807"
_PAUSES = ["manual", "schedule", "stream_offline", "designated_client_disconnected", "recovery_review",
           "stream_status_unknown"]
_SAVED_TIMER = {"lifecycle": "active", "phase": "main", "main_ms": "90000", "grace_ms": "120000",
                "awaiting_confirmation": False, "pause_reasons": ["manual"], "saved_utc_ms": "1000",
                "hard_end_utc_ms": None, "hard_end_reached": False}
_RESTORED = {"state": "waiting", "restored_utc_ms": "2000", "revision": "0f" * 32, "timer": None}
_NO_DIGEST = ("", "0f" * 31, "0f" * 33, "0F" * 32, "0g" * 32, "0f" * 32 + "\n", 0, None)
_DELTA = {"unit": "micro_points", "target_ref": "74", "fixed": "-0.40e+1"}
_ACTION = {"action_ref": "61", "version_ref": "31", "delta": _DELTA}
_TRIGGER = {"kind": "cheer", "condition": []}
_RULE = {"rule_ref": "72", "version_ref": "31", "name": "n", "description": "", "enabled": False,
         "priority": "0", "exclusive_group_ref": None, "excluded_rule_refs": [],
         "common_condition": [], "triggers": [_TRIGGER], "actions": []}
_RULES = {"configuration_ref": "52", "maximum_chain_depth": "1", "maximum_generated_events": "4294967295",
          "definitions": []}
_ACTOR = {"provider": "p", "source_account": "s", "actor_id": "a", "op": "equal"}
_COMPARED = {"text": {"field": "connection_ref", "op": "equal", "value": ""},
             "count": {"field": "bits", "op": "at_most", "value": "18446744073709551615"},
             "integer": {"field": "adjustment_ms", "op": "less", "value": "-9223372036854775808"},
             "flag": {"field": "paused", "op": "not_equal", "value": False},
             "money": {"field": "source_amount", "op": "greater", "amount": "1.50", "currency": "EUR"},
             "actor": _ACTOR,
             "payment_evidence": {"value": "not_applicable", "op": "equal"},
             "timer_lifecycle": {"value": "ready", "op": "equal"},
             "countdown_phase": {"value": "grace", "op": "not_equal"},
             "timer_transition": {"value": "confirmation_required", "op": "equal"}}
_TRIAL = {"simulated": True, "bits": "1", "matched_rules": "0", "main_delta_ms": "0",
          "main_after_ms": "1", "score_delta_micro_points": "0", "limited": False,
          "not_covered": ["other_events", "live_state", "permissions", "milestones", "providers"]}
_REFUSED = {"simulated": True, "disposition": "not_simulated", "reason": "missing_fact"}
# #1680: the four samples beside the Bits, with the echo of each.
_TRIED_KINDS = ({"kind": "new_subscription", "tier": "1000"}, {"kind": "reported_resub", "tier": "3000"},
                {"kind": "gift_bundle", "tier": "2000", "gift_count": "1000000"}, {"kind": "tip", "amount": "420e-2"})
_KIND_RESULTS = {one["kind"]: {**{key: value for key, value in _TRIAL.items() if key != "bits"}, **one,
                                **({"reporting_currency": "EUR"} if one["kind"] == "tip" else {})} for one in _TRIED_KINDS}
_KIND_BUNDLE, _KIND_TIP = _TRIED_KINDS[2:]
_BAD_KINDS = (
    *(({key: value for key, value in one.items() if key != name}) for one in _TRIED_KINDS for name in one),
    *({**one, name: value} for one in _TRIED_KINDS for name in one for value in (None, 5)),
    *({**_KIND_BUNDLE, "kind": value} for value in ("renewal", "gift_recipient", "foreign_tip", "Gift_Bundle")),
    *({**_KIND_BUNDLE, "tier": value} for value in ("Prime", "01000", "4000")),
    *({**_KIND_BUNDLE, "gift_count": value} for value in ("0", "01", "1000001", "-1", "1.5")),
    *({**_KIND_TIP, "amount": value} for value in ("0", "-1", "01", "1,5", "1.", "1e", "1e" + "0" * 511)),
    *({**_KIND_BUNDLE, name: "1"} for name in ("bits", "scope", "amount", "operation_id")),
    *({**_KIND_TIP, name: value} for name, value in (("currency", "EUR"), ("rate", "1"))))
_TRIED_ACTION = {"action_ref": "61", "unit": "milliseconds", "requested": "5", "applied": "-9223372036854775808",
                 "limited": True}
_RAN = {"rule_ref": "72", "decision": "selected", "blocked_by": None, "actions": [_TRIED_ACTION]}
_OFF = {"rule_ref": "73", "decision": "disabled", "blocked_by": None, "actions": []}
_TOTALS = {key: _TRIAL[key] for key in ("matched_rules", "main_delta_ms", "main_after_ms",
                                        "score_delta_micro_points", "limited")}
_TRY = {"simulated": True, "bits": "1000000", "configuration_ref": "52", "reason": None, "totals": _TOTALS,
        "rules": [_RAN, _OFF], "priority_ties": [["72", "73"]], "not_covered": _TRIAL["not_covered"]}
_TRY_REFUSED = {**_TRY, "reason": "missing_fact", "totals": None, "rules": [{**_RAN, "actions": []}, _OFF]}
# The text in `definition` is a document of its own: the one of the package example is read here.
_DRAFT = json.loads((Path(__file__).parents[2] / "schemas/http/api-v1/examples/setup-rules-draft.json").read_text("utf-8"))
_DEFINITION = json.loads(_DRAFT["definition"])
_AT = {key: _DRAFT[key] for key in ("bits", "configuration_ref", "index")}
_DRAFTED = {"accepted": True, "revision": "0", "version_ref": "31", "trial": _TRY}
# #1837: a request may leave out the target of an action, the read never does.
def _deltas(rule):
    given = rule["actions"][0]["delta"]
    yield "extra", {**given, "note": ""}, False
    yield from ((f"target_{name}", {**given, "target_ref": value}, False) for name, value in (("text", "main"), ("null", None)))
    yield from ((f"missing_{name}", {key: value for key, value in given.items() if key != name}, name == "target_ref")
                for name in given)
_NOT_DRAFTED = {"accepted": False, "code": "author_use", "place": "rules.definitions[1].actions[0].delta", "detail": None}
_COMMAND = {"operation_id": "01", "expected_revision": "0"}
_KEEP = {**{key: value for key, value in _DRAFT.items() if key != "bits"}, **_COMMAND}
_KEEP_AT = {**{key: value for key, value in _AT.items() if key != "bits"}, **_COMMAND}
_KEPT = {"accepted": True, "revision": "1", "configuration_ref": "52", "version_ref": "31"}
# #1834: the milestones before the first Start.
_GOAL = {"milestone_ref": "6d31", "target_micro_points": "1", "name": None}
_GOALS = {"configuration_ref": "52", "revision": "0", "editable": True, "track_ref": "74", "targets": [_GOAL]}
_UNSET = {**_COMMAND, "configuration_ref": "52", "kind": "remove", "milestone_ref": "6d31"}
_SET = {**_UNSET, "kind": "set", "target_micro_points": "1", "name": None}
_GOAL_SAVED = {"accepted": True, "revision": "1", "configuration_ref": "52"}
_GOAL_REFUSED = {"accepted": False, "code": "invalid_value", "place": "name"}
# #1874: the backup status before the first check and after a good one.
_UNSEEN = {**dict.fromkeys(("observed_at", "last_complete", "last_failure", "next_due", "last_check"), "unknown"),
           "public_key": "missing", "running": True}
_NOON, _NO_TIME = "20270101T120000Z", ("20271301T120000Z", "20270132T120000Z", "20270101T240000Z", "20270101T126000Z",
                                       "20270101T120060Z", "2027-01-01T12:00:00Z", "20270101T120000Z\n", 0, None)
_FAILED, _CHECKED = {"utc": _NOON, "reason": "failed"}, {"utc": _NOON, "result": "ok"}
_BACKUP = {"observed_at": _NOON, "last_complete": _NOON, "last_failure": _FAILED, "next_due": _NOON,
           "public_key": "present", "running": False, "last_check": _CHECKED}
# #1959: the backup settings, their save and its answer. Each value is a canonical decimal string in its range.
_SCHEDULE = {"interval_hours": "24", "keep": "14", "revision": "0"}
_RESCHEDULE = {"interval_hours": "6", "keep": "2", "operation_id": "01", "expected_revision": "0"}
_NO_NUMBER = ("", "01", "-1", "+1", " 1", "1\n", "1.0", "1e1", 1, None)
_NO_REVISION = (*_NO_NUMBER, "9223372036854775808", "10000000000000000000")
_NO_SCHEDULE = (*(("interval_hours", value) for value in (*_NO_NUMBER, "0", "8761", "8800", "9000", "10000")),
                *(("keep", value) for value in (*_NO_NUMBER, "0", "366", "370", "400", "1000")))
# #1960: the ID of a manual backup, 32 lowercase hex digits, and wrong ones.
_WISH = "0a" * 16
_NO_WISH = ("", "0a" * 15 + "0", "0a" * 16 + "0", "0A" * 16, "0g" * 16, _WISH + "\n", _WISH[1:] + "\n", 10, None)
_LINK_COMMAND = {"overlay": "timer", "operation_id": "01", "expected_revision": "0"}
_LINK = {"overlay": "timer", "generation": "1",
         "link": "https://timer.example/overlay/timer#credential=ov1." + "0" * 64}
_REVOKED = {"overlay": "progress", "generation": "2", "disposition": "revoked"}
_NO_LINK = {"overlay": "timer", "state": "none", "generation": "0", "changed_utc_ms": None}
_LINK_STATE = {"overlay": "progress", "state": "active", "generation": "3", "changed_utc_ms": "1000"}
_OFFER = {"supported_versions": ["api.v1"], "required_capabilities": []}
_SELECTED = {"selected_version": "api.v1", "capabilities": []}
_IDENTIFIERS_16 = [f"example.v{index}" for index in range(16)]
_IDENTIFIERS_64 = [f"example.c{index}" for index in range(64)]
_MILESTONE = {"milestone_ref": "61", "target_micro_points": "1000000000"}
_INTERVAL = {"earned_micro_points": "500000000", "span_micro_points": "1000000000"}
_PROGRESS = {"track_ref": "74", "score_micro_points": "1500000000",
             "milestones": [_MILESTONE, {"milestone_ref": "62",
                                         "target_micro_points": "2000000000"}],
             "completed_count": "1", "deficit_micro_points": "0",
             "remaining_micro_points": "500000000", "interval": _INTERVAL}
_NAMED = {**_MILESTONE, "name": "Example", "reached_utc_ms": "1100"}
_DETAILS = {**_PROGRESS, "milestones": [_NAMED, {**_PROGRESS["milestones"][1], "name": None,
                                                 "reached_utc_ms": None}]}
_LABEL = {**_PROGRESS, "next_name": "Example"}
_READY = {"lifecycle": "ready", "phase": None, "main_ms": None, "grace_ms": None,
          "awaiting_confirmation": False, "pause_reasons": [], "observed_utc_ms": None}
_PAUSED = {"lifecycle": "active", "phase": "main", "main_ms": "3598000",
           "grace_ms": "120000", "awaiting_confirmation": False,
           "pause_reasons": ["manual"], "observed_utc_ms": "3000"}
_ADJUSTABLE = {"timer": _PAUSED, "revision": "01" + "0a" * 32}
_OWED = {**_ADJUSTABLE, "time_debt_ms": "33"}
# Owner setup: a lower-case setup code of 26 alphabet symbols (identity-enrollment F01),
# and 8 distinct 26-symbol recovery codes (identity-enrollment V3, V4).
_SETUP = {"setup_code": "0123456789abcdefghjkmnpqrs", "username": "streamer",
          "password": "aaaaaaaa"}
_CODES = [digit * 26 for digit in "01234567"]
_LOGIN = {"username": "streamer", "password": "aaaaaaaa"}
_TOKEN = "0" * 64
_LOGIN_RESULT = {"session_token": _TOKEN}
_APPLICATION = {"expected_revision": "1", "client_id": "a", "client_secret": "b"}
_LINK_START = {"expected_revision": "1", "replace_account": False}
_LINK_COMPLETE = {"expected_revision": "1", "address": "https://timer.example/twitch?code=a&state=b"}
_NO_TWITCH_LINK = {"state": "none", "reason": None, "login": None}
_NO_ATTEMPT = {"state": "none", "address": None}
_DONE = {"kind": "application", "state": "done", "refusal": None}
_TWITCH_SETUP = {"revision": "4611686018427387904", "application": "ready", "link": _NO_TWITCH_LINK,
                 "attempt": _NO_ATTEMPT, "callback_address": "https://timer.example/twitch",
                 "last_command": _DONE}
_SE_TOKEN = {"expected_revision": "1", "token": "a"}
_SE_SAVE = {**_SE_TOKEN, "channel_id": "Ab_9-"}
_SE_ACCEPTED = {"state": "accepted", "channel_id": "Ab_9-", "current_channel_id": "a", "revision": "1"}
_SE_SETUP = {"configured": True, "revision": "4611686018427387904", "token": "stored"}
_CHECK_ID = "0123456789abcdef" * 2
_PAIR = {"contribution_id": "0", "receipt_id": "1"}
_CHOICE = {**_PAIR, "intent": "accept"}
_ROW = {**_PAIR, "kind": "cheer", "amount": "500", "arrival_utc_ms": "1234", "supporter_name": "Ada",
        "needs_resume": False, "resume_unit": None}
_TIP = {"amount": "4.20", "currency": "EUR", "settlement_reason": "refund_coverage_unverified",
        "reasons": ["settlement_review_required"]}
# #2029: credited support. The first tip of EUR 4.20 lost more to the cap than 64 bits hold, and nothing of it is refunded.
_ZERO, _MONEY = {"numerator": "0", "denominator": "1"}, {"numerator": "21", "denominator": "5"}
_LEFT_TIME = {"main_ms": "0", "restoration_ms": "0", "unused_main_ms": "2000", "unused_restoration_ms": "0"}
_LEFT_UNIT = {"request_ordinal": "1", "kind": "score", "cumulative": "0", "unused": "2500000"}
_OUT = dict.fromkeys(("main_removed_ms", "restored_ms", "deficit_debt_ms", "unapplied_main_ms", "unapplied_restoration_ms"), "0")
_PLAN = {"disposition": "applied", "timer": {**_OUT, "main_removed_ms": "2000"}, "time_debt_ms": "0"}
_BACK = {"position": "0", "accepted_money": _ZERO, "remaining_money": _MONEY, "time": _LEFT_TIME, "units": [_LEFT_UNIT],
         "timer": _OUT, "timer_open": False, "refusal": None, "status": "determined", "outcome": _PLAN, "stop": None,
         "carry": None, "offer": "42e-1"}
_NO_OFFER = {**_BACK, "status": "unavailable", "outcome": None, "offer": None}
_EITHER = {**_BACK, "status": "choice_required", "outcome": None, "stop": _PLAN, "carry": _PLAN}
_PAID = {"amount": "4.20", "currency": "EUR", "settlement_reason": "refund_coverage_unverified",
         "comparison_currency": "EUR", "comparison_money": _MONEY, "history": "shown", "refunds": _BACK}
_UNSHOWN = {**{k: v for k, v in _PAID.items() if k != "refunds"}, "history": "unavailable"}
_ACTUAL = {"main_added_ms": "2000", "debt_repaid_ms": "0", "cap_loss_ms": "9223372036854775808", "micro_points": "2500000"}
_UNTIMED = {**_ACTUAL, "main_added_ms": "0", "cap_loss_ms": "0"}
_GIVEN = {**_PAIR, "kind": "tip", "amount": None, "arrival_utc_ms": "1000", "supporter_name": "Viewer", "timed": True,
          "actual": _ACTUAL, "tip": _PAID}
_GIVEN_CHEER = {**{k: v for k, v in _GIVEN.items() if k != "tip"}, "kind": "cheer", "amount": "250"}
def _credited(name, component, base, *cases):
    yield f"credited.{name}", component, base, True
    yield f"credited.{name}_extra", component, {**base, "note": ""}, False
    yield from ((f"credited.{name}_no_{key}", component, {k: v for k, v in base.items() if k != key}, False) for key in base)
    yield from ((f"credited.{name}_{case}", component, {**base, **change}, valid) for case, change, valid in cases)
# #2029: a reported refund of a tenth of the first tip, as rows F01 to F07 preview, record and read it.
_REFUND = {**_PAIR, "amount": "0.42", "currency": "EUR"}
_REPORTED = {**_REFUND, "position": "0", "expected_revision": "0f" * 32, "operation_id": "01",
             "reason": "said \"returned\"\non the phone", "policy": "stop_at_zero"}
_ASKED = {"time": {"main_ms": "200", "restoration_ms": "0"}, "units": [{"request_ordinal": "1", "kind": "score", "units": "250000"}]}
_UNTIMED_ASK = {"time": None, "units": []}
_TENTH = {**_PLAN, "timer": {**_OUT, "main_removed_ms": "200"}}
_OWING = {**_PLAN, "timer": {**_OUT, "main_removed_ms": "1000", "deficit_debt_ms": "1000"}, "time_debt_ms": "1000"}
_QUOTED = {**_REFUND, "position": "0", "accepted_money": _ZERO, "remaining_money": _MONEY, "asked": _ASKED, "refusal": None,
           "status": "determined", "outcome": _TENTH, "stop": None, "carry": None, "expected_revision": "0f" * 32}
_UNUSABLE = {**_QUOTED, "status": "unavailable", "outcome": None, "expected_revision": None}
_NO_QUOTE = {**_UNUSABLE, "asked": None, "refusal": "wrong_currency"}
_CHOOSE = {**_QUOTED, "status": "choice_required", "outcome": None, "stop": _TENTH, "carry": _OWING}
_ENTRY = {**_REFUND, "position": "1", "refund_receipt_id": "2", "recorded_utc_ms": "5000", "source": "owner_report", "actor": "you",
          "reason": _REPORTED["reason"], "policy": "stop_at_zero", "asked": _ASKED, "disposition": "applied",
          "timer": _TENTH["timer"], "time_debt_ms": "0"}
_UNTIMED_ENTRY = {**_ENTRY, "policy": "carry_time_debt", "asked": _UNTIMED_ASK, "disposition": None, "timer": None}
_NO_ORIGIN = {**_ENTRY, "source": "unknown", "actor": None, "reason": None, "policy": None}
# #1927: the exchange rates, as row R04 reads them after a wait of the source.
_U64, _I64_LOW = "18446744073709551615", "-9223372036854775808"
_REFRESH = {"operation_id": "03", "expected_revision": "5"}
_ACCEPTED = {"operation_id": "03", "outcome": "accepted", "cause": None, "attempt": "2", "eligible_utc_ms": None, "replayed": False}
_WAITING_REPLY = {**_ACCEPTED, "outcome": "held", "cause": "provider_wait", "attempt": None}
_BASIS = {"rate_date": "2026-12-01", "date_warning": "clear", "fetched_utc_ms": "1796112000000"}
_RATES = {"source": "frankfurter_ecb", "interval_ms": "43200000", "fetch_threshold_ms": "86400000", "publication_threshold_ms": "259200000",
          "newest": None, "press": None, "next_slot_utc_ms": "1796155200000", "permitted_utc_ms": "1796119320000", "history": "succeeded",
          "success_utc_ms": "1796112000000", "fetch_age_ms": "7200000", "fetch_warning": "clear", "result": "provider_wait",
          "last_failure": {"attempt": "2", "utc_ms": "1796119200000"}, "basis": [_BASIS], "requests": "2", "uncertain": "0",
          "waits": ["retry", "provider_wait"]}
_WAITS = ["retry", "provider_wait", "unreadable_wait", "endless_wait", "unresolved_date"]
def _rates(name, component, base, *cases):
    yield from ((case.replace("credited.", "rates.", 1), *rest) for case, *rest in _credited(name, component, base, *cases))
_RATE_COMMAND = (("longest", {"operation_id": "ff" * 256, "expected_revision": _U64}, True), ("operation_257", {"operation_id": "ff" * 257}, False),
            ("operation_odd", {"operation_id": "012"}, False), ("operation_upper", {"operation_id": "0A"}, False),
            ("revision_over", {"expected_revision": "18446744073709551616"}, False), ("revision_padded", {"expected_revision": "05"}, False),
            ("revision_number", {"expected_revision": 5}, False), ("revision_null", {"expected_revision": None}, False))
_STOP = {**_PAIR, "provider": "twitch", "reason": "paused"}
_TIP_ROW = {**_ROW, "kind": "tip", "amount": None, "arrival_utc_ms": "1000", "supporter_name": "Viewer", "tip": _TIP}
_AUTOMATIC = {**_ROW, "automatic": True, "needs_resume": True, "resume_unit": "U1"}
_AUTOMATIC_TIP = {**_AUTOMATIC, **_TIP_ROW, "needs_resume": True, "resume_unit": "U1", "tip": {**_TIP, "reasons": []}}
_FIVE = {"amount": "4.20", "currency": "USD", "settlement_reason": "unclassified",
         "reasons": ["evidence_review_required", "settlement_review_required", "settlement_record_only",
                     "missing_rate", "paused"]}
_TOTALS = {"main_added_ms": "2000", "debt_repaid_ms": "0", "cap_loss_ms": "3000", "micro_points": "2500000"}
_CROSSING = {"milestone_ref": "6d31", "target_micro_points": "1000000"}
_AWARD = {**_TOTALS, "track_ref": "676f616c73", "crossings": [_CROSSING]}
_REVIEW_READY = {**_CHOICE, "status": "ready", "blockers": [], "award": _AWARD, "expected_revision": "0" * 64}
_HELD = {**_REVIEW_READY, "status": "held", "blockers": ["settlement"], "award": None, "expected_revision": None}
# #1677: six distinct items, one more than fits, and a row that cannot be decided now.
_MANY = [{"contribution_id": str(n), "receipt_id": str(n + 1), "intent": "reject" if n % 2 else "accept"} for n in range(6)]
_UNFIT = {**_HELD, "status": "needs_resume", "blockers": None}
_DECIDE = {**_CHOICE, "operation_id": "01", "expected_revision": "0" * 64, "reason": "checked"}
_PAUSED_CHOICE, _LABEL_CHOICE, _RATE_CHOICE = "paused", "accept_labelled_completion", "use_recorded_rate"
_SETTLES = [("pause", [_PAUSED_CHOICE], True), ("completion", [_LABEL_CHOICE], True),
            ("both", [_PAUSED_CHOICE, _LABEL_CHOICE], True), ("unknown", ["pause"], False),
            ("twice", [_PAUSED_CHOICE] * 2, False), ("reversed", [_LABEL_CHOICE, _PAUSED_CHOICE], False),
            ("empty", [], False), ("scalar", _PAUSED_CHOICE, False),
            ("third", [_PAUSED_CHOICE, _LABEL_CHOICE, _PAUSED_CHOICE], False),
            ("rate", [_RATE_CHOICE], True), ("pause_rate", [_PAUSED_CHOICE, _RATE_CHOICE], True),
            ("completion_rate", [_LABEL_CHOICE, _RATE_CHOICE], True),
            ("all", [_PAUSED_CHOICE, _LABEL_CHOICE, _RATE_CHOICE], True),
            ("rate_twice", [_RATE_CHOICE] * 2, False), ("rate_first", [_RATE_CHOICE, _PAUSED_CHOICE], False)]
# #1576: rows R01 and R11, a direct rate and one over a pin without a source day.
_FETCHED = {"kind": "fetched", "provider_ref": "4672616e6b6675727465722f454342", "day": "2026-12-01"}
_PINNED = {"kind": "pinned", "provider_ref": None, "day": None}
_CONVERSION = {"currency": "EUR", "rate": {"numerator": "5", "denominator": "6"},
               "value": {"numerator": "21", "denominator": "5"}, "sources": [_FETCHED]}
_CONVERSION_PIN = {**_CONVERSION, "currency": "GBP", "rate": {"numerator": "8", "denominator": "15"},
                   "sources": [_PINNED, _FETCHED]}
_NOT_CONVERSIONS = {
    "extra": {**_CONVERSION, "note": ""}, "currency": {**_CONVERSION, "currency": "eur"},
    **{f"no_{name}": {k: v for k, v in _CONVERSION.items() if k != name} for name in _CONVERSION},
    "rate_extra": {**_CONVERSION, "rate": {**_CONVERSION["rate"], "decimal": "0.83"}},
    "rate_line_end": {**_CONVERSION, "rate": {**_CONVERSION["rate"], "numerator\n": "1"}},
    "rate_half": {**_CONVERSION, "rate": {"numerator": "5"}},
    "rate_zero": {**_CONVERSION, "rate": {"numerator": "5", "denominator": "0"}},
    "value_number": {**_CONVERSION, "value": {"numerator": "21", "denominator": 5}},
    "no_source": {**_CONVERSION, "sources": []},
    **{f"source_{name}": {**_CONVERSION, "sources": [source]} for name, source in (
        ("extra", {**_FETCHED, "actor": "41"}), ("no_day", {k: v for k, v in _FETCHED.items() if k != "day"}),
        ("kind", {**_FETCHED, "kind": "manual"}), ("no_reference", {**_FETCHED, "provider_ref": None}),
        ("date", {**_FETCHED, "day": "2026-12-1"}), ("pin_reference", {**_PINNED, "provider_ref": "41"}),
        ("pin_day", {**_PINNED, "day": "2026-12-01"}))}}
# #1967: a rate entered by hand, in one of two members beside `settle`. Rows M01 and M02 show the conversions.
_DIRECT, _INVERSE = {"manual_rate": "0.75"}, {"manual_inverse_rate": "1.2000"}
_NO_SOURCES = {k: v for k, v in _CONVERSION.items() if k != "sources"}
_BY_INVERSE = {**_NO_SOURCES, **_INVERSE}
_BY_HAND = {**_NO_SOURCES, "rate": {"numerator": "3", "denominator": "4"},
            "value": {"numerator": "189", "denominator": "50"}, **_DIRECT}
_ENTRIES = [("direct", _DIRECT, True), ("inverse", _INVERSE, True),
            ("direct_others", {**_DIRECT, "settle": [_PAUSED_CHOICE, _LABEL_CHOICE]}, True),
            ("inverse_others", {**_INVERSE, "settle": [_PAUSED_CHOICE, _LABEL_CHOICE]}, True),
            ("both", {**_DIRECT, **_INVERSE}, False),
            *((f"{member}_{case}", {member: value, **more}, False)
              for member in ("manual_rate", "manual_inverse_rate") for case, value, more in (
                  ("recorded", "1.2000", {"settle": [_RATE_CHOICE]}),
                  ("all", "1.2000", {"settle": [_PAUSED_CHOICE, _LABEL_CHOICE, _RATE_CHOICE]}),
                  ("reject", "1.2000", {"intent": "reject"}), ("number", 1.2, {}), ("null", None, {}),
                  ("zero", "0", {}), ("zeros", "0.00e1", {}), ("negative", "-1", {}), ("line_end", "1.2\n", {}),
                  ("513", "1." + "0" * 511, {})))]
_NOT_BY_HAND = {"none": _NO_SOURCES, "both": {**_BY_HAND, **_INVERSE}, "mixed": {**_BY_HAND, "sources": [_FETCHED]},
                "extra": {**_BY_INVERSE, "actor": "41"}, "zero": {**_BY_HAND, "manual_rate": "0"},
                "number": {**_BY_HAND, "manual_rate": 0.75}}
_APPLIED = {**_CHOICE, "operation_id": "01", "status": "applied", "actual": _TOTALS}
_REJECTED = {**_APPLIED, "intent": "reject", "status": "rejected", "actual": None}
_NOT_DECIDED = {**_CHOICE, "status": "held", "blockers": ["settlement"]}
_RESUME = {**_PAIR, "unit": "U1", "operation_id": "01"}
_RESUMED = {**_RESUME, "status": "resumed"}
_BLOCKERS = ["evidence", "valuation", "settlement", "recovery", "ordinary", "financial", "repeated_payment",
             "author_use", "author_grant", "authority_unavailable", "capacity", "numeric", "finished"]


# http-api-own-sessions-v1 §2: 64 stored rows per read, 1..256 reference bytes as lowercase hex.
_OWN = {"session_ref": "6831", "lifetime_started_utc_ms": "-1", "authenticated_utc_ms": "0", "expires_utc_ms": "1",
        "is_requesting_session": True}
_OWN_PAGE = {"observed_utc_ms": "0", "sessions": [_OWN], "next_after_session_ref": None}
_OWN_REFS = (("longest", "ff" * 256, True), ("empty", "", False), ("257", "ff" * 257, False), ("odd", "683", False),
             ("upper", "6A", False), ("not_hex", "6g", False), ("newline", "68\n", False), ("number", 68, False))
def _failure(code, correlation=None):
    return {"code": code, "correlation_id": correlation}


# Each tuple is (name, real component name, JSON value, expected validity).
_FEATURES = dict.fromkeys(("history", "gap_replay", "refunds", "application_registration",
                           "api_key_setup", "webhook_setup", "browser_link", "public_client_setup",
                           "send_chat"), "unknown")
_UNKNOWN = dict(health="unknown", missing_grants=None, capabilities=_FEATURES,
                gap="unknown", gap_count=None, recent_gaps=[])
_RECORD = dict(reason="closed", started_at_ms="-1", ended_at_ms=None, open=True)
_LOSS = dict(gap="unrecoverable", gap_count="16", recent_gaps=[_RECORD] * 16)
_SE_REFUSED = dict(configured=True, linked=True, health="disconnected", refusal="internal")
_SE_NOT_REFUSED = (dict(refusal="future"), dict(refusal="Internal"), dict(refusal=""),
                   dict(refusal=None), dict(refusal=1), dict(refusal=False), dict(refusal=[]),
                   dict(refusal={}), dict(configured=False), dict(linked=None), dict(linked=False),
                   *(dict(health=code) for code in ("unknown", "setup_required", "connecting", "connected")))
# #1813: the channel ID StreamElements named, only beside its one word.
_SE_MISMATCH = {**_SE_REFUSED, "refusal": "channel_mismatch", "reported_channel_id": "other-room"}
_SE_NO_CHANNEL = (*(dict(reported_channel_id=value) for value in (
                      "", "a" * 65, "a b", "\u00e9", "a\n", "<b>a</b>", None, 1, ["a"])),
                  dict(refusal="internal"), dict(configured=False), dict(linked=None),
                  dict(health="connecting"), dict(health="connected"), dict(login=""))


def _providers(twitch=None, astro=None):
    return {"providers": [{**_TWITCH, **_UNKNOWN, **(twitch or {})},
                          {**_SE, **_UNKNOWN, **(astro or {})}]}


# #1849: one valid value for each scene component. Shapes only: the PNG is declared, not used by a node.
_SHA, _HANDLE = "0f" * 32, "a0" * 16
_CONTENT = {"modelVersion": "subathon.scene-document.v1", "sceneId": "5c", "revisionId": "7e", "label": "",
            "intendedOutputs": ["native", "browser"], "requiredFeatures": [], "canvas": {
                "width": "1920", "height": "1080", "fit": "aspect-fit", "alignX": "0.5", "alignY": "0.5", "clip": True},
            "roots": [], "nodes": [], "styles": [], "externalReferences": [], "mediaAttachments": []}
_BINDINGS = {"version": "subathon.scene-bindings-conditions-timeline.v1", "definitions": []}
_FILE = {"kind": "VisualAsset", "resourceId": "f1", "revisionId": "f2", "byteLength": "70", "sha256": _SHA, "declared": {
    "profile": "subathon.asset.png.v1", "encodedBytes": "70", "details": {
        "width": "1", "height": "1", "colorType": 0, "depth": 8, "interlace": 0, "transparency": "none", "color": "untagged-srgb"}}}
_ASSET = {**_FILE, "provenance": {"kind": "uploaded"}, "rights": {"usage": {"kind": "unknown"}, "redistribution": {"kind": "unknown"}}}
_SHOWN = {"id": _HANDLE, "milestone_ref": "6d", "duration_ms": "10000", "elapsed_ms": "9999"}
_SCENE_LINK = {"scene_ref": "5c", "state": "active", "generation": "1", "changed_utc_ms": "-1"}
_LIVE = {"publication_ref": "9b", "revision_ref": "7e"}
_HEAD = {"draft_ref": "d1", "revision_ref": "7e", "base": None, "usage_confirmed": False}
_SCENE_COMMAND = {"operation_id": "01", "scene_ref": "5c", "revision_ref": "7e", "expected_revision": None}
_SCENES = {
    "SceneState": {"version": "subathon.overlay-scene-state.v1", "page": "0.1.0-a", "revision": _SHA, "scene_bytes": "8388608",
                   "timer": None, "progress": None, "presentation": None},
    "SceneFrozen": {"version": "subathon.overlay-scene.v1", "content": _CONTENT, "bindings": _BINDINGS, "publication": {
        "kind": "publication", "modelVersion": "subathon.scene-document.v1", "sceneId": "5c", "publicationId": "9b", "targetRevisionId": "7e"},
                    "assets": {"version": "subathon.scene-assets-packages.v1", "revisions": [_FILE]}},
    "SceneLinks": {"overlays": [_SCENE_LINK]},
    "SceneLinkCommand": {"scene_ref": "5c", "operation_id": "01", "expected_revision": "0"},
    "SceneLinkIssued": {"scene_ref": "5c", "generation": "1", "link": "https://a.example/overlay/scene#credential=ov1." + "0" * 64},
    "SceneLinkRevoked": {"scene_ref": "5c", "generation": "0", "disposition": "unchanged"},
    "SceneHeads": {"live": None, "draft": None}, "ScenePublications": {"live": None, "entries": [], "next": None},
    "SceneUpload": {"version": "subathon.scene-upload.v1", "content": _CONTENT, "bindings": _BINDINGS,
                    "files": [{"asset": _ASSET, "notices": ["n"]}]},
    "SceneBegin": {"operation_id": "01", "scene_ref": "5c", "scene_bytes": "1", "scene_sha256": _SHA, "file_count": "0", "file_bytes": "0"},
    "SceneBegun": {"upload": _HANDLE, "item": "scene", "part": "127"}, "ScenePart": {"data": "AA=="},
    "SceneNext": {"item": None, "part": None}, "SceneCancel": {"operation_id": "01", "upload": _HANDLE}, "SceneCancelled": {},
    "SceneSave": {"operation_id": "01", "scene_ref": "5c", "draft_ref": "d1", "upload": _HANDLE, "expected_revision": None,
                  "base": None, "confirm_usage": True},
    "SceneDraft": _HEAD, "ScenePublish": {**_SCENE_COMMAND, "draft_ref": "d1"}, "SceneLive": _LIVE,
    "SceneRestore": {**_SCENE_COMMAND, "publication_ref": "9b"}}
_LONG = "ff" * 256
_SCENE_VALID = (
    ("SceneState", {"scene_bytes": "1", "page": "a" * 64, "presentation": _SHOWN, "timer": {
        "lifecycle": "active", "phase": "main", "main_ms": "60000", "grace_ms": "0", "awaiting_confirmation": False,
        "pause_reasons": [], "observed_utc_ms": "1"}, "progress": {
            "track_ref": "74", "score_micro_points": "0", "milestones": [], "completed_count": "0", "deficit_micro_points": "0",
            "remaining_micro_points": None, "interval": None}}),
    ("SceneLinks", {"overlays": [{**_SCENE_LINK, "scene_ref": _LONG, "state": "none", "generation": "0", "changed_utc_ms": None}]}),
    ("SceneHeads", {"live": _LIVE, "draft": {**_HEAD, "base": _LONG, "usage_confirmed": True}}),
    ("ScenePublications", {"live": _LIVE, "entries": [{**_LIVE, "publication_ref": f"{i:02x}"} for i in range(16)], "next": "0f"}),
    ("SceneBegin", {"scene_bytes": "8388608", "file_count": "256", "file_bytes": "260046848"}),
    ("SceneBegun", {"item": "255", "part": "4095"}), ("SceneBegun", {"item": None, "part": None}),
    ("ScenePart", {"data": "A" * 87382 + "=="}), ("ScenePart", {"data": "A" * 87380}), ("SceneNext", {"item": "0", "part": "0"}),
    ("SceneSave", {"expected_revision": _LONG, "base": _LONG, "confirm_usage": False}))
_SCENE_INVALID = (
    *(("SceneState", change) for change in (
        {"version": "subathon.overlay-scene-state.v2"}, {"page": ""}, {"page": "A"}, {"page": "a" * 65}, {"revision": "0F" * 32},
        {"scene_bytes": "0"}, {"scene_bytes": "8388609"}, {"scene_bytes": 1}, {"timer": {}}, {"progress": []}, {"presentation": {}},
        *({"presentation": {**_SHOWN, **wrong}} for wrong in ({"id": "a0" * 15}, {"duration_ms": "0"}, {"elapsed_ms": -1}, {"name": ""})))),
    ("SceneFrozen", {"assets": {"version": "subathon.scene-assets-packages.v1", "revisions": [_ASSET]}}),
    ("SceneFrozen", {"assets": {"version": "subathon.scene-assets-packages.v1", "revisions": [{**_FILE, "byteLength": "0"}]}}),
    *(("SceneLinks", {"overlays": rows}) for rows in ([], [_SCENE_LINK, _SCENE_LINK], [{**_SCENE_LINK, "generation": "0"}], [{**_SCENE_LINK, "state": "none"}])),
    ("SceneLinkCommand", {"scene_ref": _LONG + "ff"}), ("SceneLinkCommand", {"expected_revision": 0}),
    ("SceneLinkIssued", {"generation": "0"}), ("SceneLinkIssued", {"link": "https://a.example/overlay/timer#credential=ov1." + "0" * 64}),
    ("SceneLinkRevoked", {"disposition": "issued"}), ("SceneHeads", {"draft": _LIVE}),
    ("ScenePublications", {"entries": [{**_LIVE, "publication_ref": f"{i:02x}"} for i in range(17)]}), ("ScenePublications", {"next": ""}),
    ("SceneUpload", {"version": "subathon.overlay-scene.v1"}), ("SceneUpload", {"files": [_ASSET]}),
    *(("SceneBegin", change) for change in (
        {"scene_bytes": "0"}, {"scene_bytes": "8388609"}, {"scene_bytes": "01"}, {"scene_sha256": "0f" * 31}, {"file_count": "1"},
        {"file_bytes": "1"}, {"file_count": "257", "file_bytes": "257"}, {"file_count": "1", "file_bytes": "268435456"})),
    *((target, {"item": item, "part": part}) for target in ("SceneBegun", "SceneNext") for item, part in (
        ("scene", "128"), ("256", "0"), ("0", "4096"), ("00", "0"), ("0", None), (None, "0"), ("other", "0"), (0, 0))),
    ("SceneBegun", {"upload": _HANDLE + "a0"}), ("SceneCancel", {"upload": "A0" * 16}),
    *(("ScenePart", {"data": data}) for data in ("", "AA", "AA=", "AB==", "AAB=", "AA==AAAA", "AAA\n", "AA-_", "A" * 87388, 1)),
    ("SceneSave", {"confirm_usage": None}), ("SceneSave", {"expected_revision": ""}), ("SceneDraft", {"usage_confirmed": "true"}),
    ("ScenePublish", {"expected_revision": "0"}), ("SceneLive", {"publication_ref": None}), ("SceneRestore", {"draft_ref": "d1"}),
    ("ScenePart", {"data": "A" * 87384}), ("ScenePart", {"data": "A" * 87382 + "8="}))

API_V1_CASES = (
    *((f"scene.{target}", target, value, True) for target, value in _SCENES.items()),
    *((f"scene.{target}_missing_{name}", target, {key: kept for key, kept in value.items() if key != name}, False)
      for target, value in _SCENES.items() for name in value),
    *((f"scene.{target}_extra", target, {**value, "extra": ""}, False) for target, value in _SCENES.items()),
    *((f"scene.valid_{index}", target, {**_SCENES[target], **change}, True) for index, (target, change) in enumerate(_SCENE_VALID)),
    *((f"scene.invalid_{index}", target, {**_SCENES[target], **change}, False) for index, (target, change) in enumerate(_SCENE_INVALID)),
    ("providers.unknown", "ProviderStatus", _providers(), True),
    ("providers.full", "ProviderStatus", _providers(_LOSS, _LOSS), True),
    ("providers.order", "ProviderStatus", _providers(_SE, _TWITCH), False),
    ("providers.overflow", "ProviderStatus",
     _providers({**_LOSS, "recent_gaps": [_RECORD] * 17}), False),
    ("providers.reason_tw", "ProviderStatus",
     _providers({**_LOSS, "recent_gaps": [dict(_RECORD, reason="deadline")]}), False),
    ("providers.reason_se", "ProviderStatus",
     _providers(astro={**_LOSS, "recent_gaps": [dict(_RECORD, reason="revoked")]}), False),
    ("providers.scope", "ProviderStatus", _providers(dict(missing_grants=["other"])), False),
    ("providers.se_scope", "ProviderStatus", _providers(astro=dict(missing_grants=[])), False),
    ("providers.count", "ProviderStatus", _providers(dict(_LOSS, gap_count="01")), False),
    ("providers.zero", "ProviderStatus", _providers(dict(gap_count="0")), False),
    ("providers.extra", "ProviderStatus", _providers(dict(login="")), False),
    ("providers.feature", "ProviderStatus", _providers(dict(capabilities={})), False),
    # #1801: the reason of a refusal, only on a linked and disconnected StreamElements.
    *((f"providers.refusal_{word}", "ProviderStatus", _providers(astro={**_SE_REFUSED, "refusal": word}), True)
      for word in ("unauthorized", "bad_request", "message_type", "internal", "deadline", "rate_limit",
                   "other", "channel_mismatch")),
    *((f"providers.channel_{len(value)}", "ProviderStatus",
       _providers(astro={**_SE_MISMATCH, "reported_channel_id": value}), True)
      for value in ("a", "a_z-9", "a" * 64)),
    *((f"providers.channel_with_{change}", "ProviderStatus", _providers(astro={**_SE_MISMATCH, **change}), False)
      for change in _SE_NO_CHANNEL),
    ("providers.channel_alone", "ProviderStatus",
     _providers(astro=dict(configured=True, linked=True, health="disconnected", reported_channel_id="a")), False),
    ("providers.channel_twitch", "ProviderStatus", _providers(_SE_MISMATCH), False),
    *((f"providers.no_refusal_{linked}", "ProviderStatus",
       _providers(astro=dict(configured=True, linked=linked, health="disconnected")), True)
      for linked in (True, None)),
    *((f"providers.refusal_with_{change}", "ProviderStatus", _providers(astro={**_SE_REFUSED, **change}), False)
      for change in _SE_NOT_REFUSED),
    ("providers.refusal_twitch", "ProviderStatus", _providers(_SE_REFUSED), False),
    ("providers.refusal_root", "ProviderStatus",
     {**_providers(astro=_SE_REFUSED), "refusal": "internal"}, False),
    ("twitch.revision_maximum", "TwitchSetupRevision", "9223372036854775807", True),
    ("twitch.revision_zero", "TwitchSetupRevision", "0", False),
    ("twitch.text", "TwitchApplicationText", "a", True),
    ("twitch.text_empty", "TwitchApplicationText", "", False),
    ("twitch.request", "TwitchApplicationRequest", _APPLICATION, True),
    ("twitch.request_256", "TwitchApplicationRequest",
     {**_APPLICATION, "client_id": "a" * 256, "client_secret": "b" * 256}, True),
    ("twitch.request_id_257", "TwitchApplicationRequest",
     {**_APPLICATION, "client_id": "a" * 257}, False),
    ("twitch.request_secret_257", "TwitchApplicationRequest",
     {**_APPLICATION, "client_secret": "b" * 257}, False),
    ("twitch.request_empty", "TwitchApplicationRequest", {**_APPLICATION, "client_secret": ""}, False),
    ("twitch.request_missing", "TwitchApplicationRequest",
     {"client_id": "a", "client_secret": "b"}, False),
    ("twitch.request_extra", "TwitchApplicationRequest", {**_APPLICATION, "operation_id": "01"}, False),
    ("twitch.request_number", "TwitchApplicationRequest", {**_APPLICATION, "expected_revision": 1}, False),
    ("twitch.request_leading_zero", "TwitchApplicationRequest",
     {**_APPLICATION, "expected_revision": "01"}, False),
    ("twitch.start", "TwitchLinkStartRequest", _LINK_START, True),
    ("twitch.start_replace", "TwitchLinkStartRequest", {**_LINK_START, "replace_account": True}, True),
    ("twitch.start_missing", "TwitchLinkStartRequest", {"expected_revision": "1"}, False),
    ("twitch.start_text", "TwitchLinkStartRequest", {**_LINK_START, "replace_account": "true"}, False),
    ("twitch.start_null", "TwitchLinkStartRequest", {**_LINK_START, "replace_account": None}, False),
    ("twitch.start_extra", "TwitchLinkStartRequest", {**_LINK_START, "operation_id": "01"}, False),
    ("twitch.complete", "TwitchLinkCompleteRequest", _LINK_COMPLETE, True),
    ("twitch.complete_2048", "TwitchLinkCompleteRequest",
     {**_LINK_COMPLETE, "address": "?" + "a" * 2047}, True),
    ("twitch.complete_2049", "TwitchLinkCompleteRequest",
     {**_LINK_COMPLETE, "address": "?" + "a" * 2048}, False),
    ("twitch.complete_empty", "TwitchLinkCompleteRequest", {**_LINK_COMPLETE, "address": ""}, False),
    ("twitch.complete_no_query", "TwitchLinkCompleteRequest", {**_LINK_COMPLETE, "address": "a"}, False),
    ("twitch.complete_extra", "TwitchLinkCompleteRequest", {**_LINK_COMPLETE, "code": "a"}, False),
    ("twitch.accepted", "TwitchSetupAccepted", {"revision": "2"}, True),
    ("twitch.accepted_extra", "TwitchSetupAccepted", {"revision": "2", "state": "running"}, False),
    ("twitch.done", "TwitchSetup", _TWITCH_SETUP, True),
    ("twitch.no_command", "TwitchSetup", {**_TWITCH_SETUP, "last_command": None}, True),
    ("twitch.link_again", "TwitchSetup",
     {**_TWITCH_SETUP, "link": {"state": "link_again", "reason": "rejected", "login": "a"}}, True),
    ("twitch.waiting", "TwitchSetup",
     {**_TWITCH_SETUP, "attempt": {"state": "waiting", "address": "a"}}, True),
    ("twitch.waiting_other_session", "TwitchSetup",
     {**_TWITCH_SETUP, "attempt": {"state": "waiting", "address": None}}, True),
    ("twitch.address_without_attempt", "TwitchSetup",
     {**_TWITCH_SETUP, "attempt": {"state": "expired", "address": "a"}}, False),
    ("twitch.refused", "TwitchSetup",
     {**_TWITCH_SETUP, "last_command": {**_DONE, "refusal": "transport"}}, True),
    ("twitch.running_refused", "TwitchSetup",
     {**_TWITCH_SETUP, "last_command": {**_DONE, "state": "running", "refusal": "denied"}}, False),
    ("twitch.sign_in_refusal", "TwitchSetup",
     {**_TWITCH_SETUP, "last_command": {**_DONE, "refusal": "sign_in_unavailable"}}, False),
    ("twitch.binding_refusal", "TwitchSetup",
     {**_TWITCH_SETUP, "last_command": {**_DONE, "refusal": "binding_mismatch"}}, False),
    ("twitch.application_state", "TwitchSetup", {**_TWITCH_SETUP, "application": "absent"}, False),
    ("twitch.no_callback", "TwitchSetup", {**_TWITCH_SETUP, "callback_address": None}, True),
    ("twitch.callback_empty", "TwitchSetup", {**_TWITCH_SETUP, "callback_address": ""}, False),
    ("twitch.callback_missing", "TwitchSetup",
     {k: v for k, v in _TWITCH_SETUP.items() if k != "callback_address"}, False),
    ("twitch.missing", "TwitchSetup",
     {k: v for k, v in _TWITCH_SETUP.items() if k != "attempt"}, False),
    ("twitch.extra", "TwitchSetup", {**_TWITCH_SETUP, "client_id": "a"}, False),
    ("streamelements.request", "StreamElementsTokenRequest", _SE_TOKEN, True),
    ("streamelements.request_range", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "!~"}, True),
    ("streamelements.request_2048", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "a" * 2048}, True),
    ("streamelements.request_2049", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "a" * 2049}, False),
    ("streamelements.request_empty", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": ""}, False),
    ("streamelements.request_space", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "a a"}, False),
    ("streamelements.request_delete", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "a\x7f"}, False),
    ("streamelements.request_newline", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "a\n"}, False),
    ("streamelements.request_letter", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": "\u00e9"}, False),
    ("streamelements.request_number", "StreamElementsTokenRequest", {**_SE_TOKEN, "token": 1}, False),
    ("streamelements.request_zero", "StreamElementsTokenRequest", {**_SE_TOKEN, "expected_revision": "0"}, False),
    ("streamelements.request_missing", "StreamElementsTokenRequest", {"token": "a"}, False),
    ("streamelements.request_no_token", "StreamElementsTokenRequest", {"expected_revision": "1"}, False),
    ("streamelements.request_extra", "StreamElementsTokenRequest", {**_SE_TOKEN, "operation_id": "01"}, False),
    ("streamelements.reply", "StreamElementsTokenStored", {"revision": "2"}, True),
    ("streamelements.reply_extra", "StreamElementsTokenStored", {"revision": "2", "token": "stored"}, False),
    ("streamelements.stored", "StreamElementsSetup", _SE_SETUP, True),
    ("streamelements.none", "StreamElementsSetup", {**_SE_SETUP, "token": "none"}, True),
    ("streamelements.unreadable", "StreamElementsSetup", {**_SE_SETUP, "token": "unreadable"}, True),
    ("streamelements.unknown", "StreamElementsSetup",
     {"configured": False, "revision": "1", "token": "unknown"}, True),
    ("streamelements.other_token", "StreamElementsSetup", {**_SE_SETUP, "token": "accepted"}, False),
    ("streamelements.null_token", "StreamElementsSetup", {**_SE_SETUP, "token": None}, False),
    ("streamelements.missing", "StreamElementsSetup", {"configured": True, "revision": "1"}, False),
    ("streamelements.extra", "StreamElementsSetup", {**_SE_SETUP, "health": "connected"}, False),
    # #1817: exactly one form asks, and the ID and the channels stand beside one state each.
    *((f"streamelements.check_{name}", "StreamElementsCheckRequest", value, valid) for name, value, valid in (
        ("token", {"token": "!~"}, True), ("read", {"check_id": _CHECK_ID}, True), ("cancel", {"cancel": _CHECK_ID}, True),
        ("token_2048", {"token": "a" * 2048}, True), ("token_2049", {"token": "a" * 2049}, False),
        ("token_empty", {"token": ""}, False), ("token_space", {"token": "a a"}, False), ("token_delete", {"token": "a\x7f"}, False),
        ("token_newline", {"token": "a\n"}, False), ("token_number", {"token": 1}, False),
        ("none", {}, False), ("two", {"token": "a", "check_id": _CHECK_ID}, False),
        ("both_ids", {"check_id": _CHECK_ID, "cancel": _CHECK_ID}, False), ("extra", {"revision": "1"}, False),
        ("read_31", {"check_id": _CHECK_ID[1:]}, False), ("read_33", {"check_id": _CHECK_ID + "0"}, False),
        ("read_upper", {"check_id": "A" * 32}, False), ("cancel_31", {"cancel": _CHECK_ID[1:]}, False), ("cancel_flag", {"cancel": True}, False),
        ("save", _SE_SAVE, True), ("save_256", {**_SE_SAVE, "channel_id": "Z" * 256}, True), ("save_257", {**_SE_SAVE, "channel_id": "Z" * 257}, False),
        ("save_empty", {**_SE_SAVE, "channel_id": ""}, False), ("save_space", {**_SE_SAVE, "channel_id": "a b"}, False),
        ("save_null", {**_SE_SAVE, "channel_id": None}, False), ("save_no_revision", {"token": "a", "channel_id": "a"}, False),
        ("save_no_channel", _SE_TOKEN, False), ("save_no_token", {"channel_id": "a", "expected_revision": "1"}, False),
        ("save_zero", {**_SE_SAVE, "expected_revision": "0"}, False), ("save_over", {**_SE_SAVE, "expected_revision": "10000000000000000000"}, False),
        ("save_with_id", {**_SE_SAVE, "check_id": _CHECK_ID}, False), ("save_extra", {**_SE_SAVE, "operation_id": "01"}, False),
        ("save_mixed", {"check_id": _CHECK_ID, "channel_id": "a", "expected_revision": "1"}, False))),
    *((f"streamelements.result_{state}", "StreamElementsCheckResult", {"state": state}, state not in ("pending", "accepted", "stored", "other"))
      for state in ("pending", "accepted", "stored", "refused", "timeout", "lost", "invalid_reply", "missing_channel",
                    "first_after_start", "different_after_start", "cancelled", "other")),
    *((f"streamelements.result_{name}", "StreamElementsCheckResult", value, valid) for name, value, valid in (
        ("running", {"state": "pending", "check_id": _CHECK_ID}, True), ("running_31", {"state": "pending", "check_id": _CHECK_ID[1:]}, False),
        ("channel", _SE_ACCEPTED, True), ("channel_256", {**_SE_ACCEPTED, "channel_id": "Z" * 256}, True),
        ("channel_257", {**_SE_ACCEPTED, "channel_id": "Z" * 257}, False), ("channel_empty", {**_SE_ACCEPTED, "channel_id": ""}, False),
        ("channel_space", {**_SE_ACCEPTED, "channel_id": "a b"}, False), ("done_with_id", {"state": "timeout", "check_id": _CHECK_ID}, False),
        ("accepted_with_id", {**_SE_ACCEPTED, "check_id": _CHECK_ID}, False),
        ("current_null", {**_SE_ACCEPTED, "current_channel_id": None}, True), ("current_space", {**_SE_ACCEPTED, "current_channel_id": "a b"}, False),
        ("current_257", {**_SE_ACCEPTED, "current_channel_id": "Z" * 257}, False), ("accepted_zero", {**_SE_ACCEPTED, "revision": "0"}, False),
        *((f"accepted_no_{key}", {k: v for k, v in _SE_ACCEPTED.items() if k != key}, False) for key in ("channel_id", "current_channel_id", "revision")),
        ("saved", {"state": "stored", "revision": "2"}, True), ("saved_zero", {"state": "stored", "revision": "0"}, False),
        ("saved_channel", {"state": "stored", "revision": "2", "channel_id": "a"}, False), ("saved_current", {"state": "stored", "revision": "2", "current_channel_id": "a"}, False),
        ("saved_with_id", {"state": "stored", "revision": "2", "check_id": _CHECK_ID}, False), ("refused_revision", {"state": "refused", "revision": "2"}, False),
        ("running_channel", {"state": "pending", "check_id": _CHECK_ID, "channel_id": "a"}, False),
        ("other_channel", {"state": "different_after_start", "channel_id": "a"}, False), ("no_state", {"channel_id": "a"}, False),
        ("extra", {"state": "refused", "message": "a"}, False))),
    ("review.receipt", "ReviewReceipt", "18446744073709551615", True),
    ("review.receipt_zero", "ReviewReceipt", "0", False),
    ("review.receipt_over", "ReviewReceipt", "18446744073709551616", False),
    ("review.receipt_leading_zero", "ReviewReceipt", "01", False),
    ("review.intent", "ReviewIntent", "reject", True),
    ("review.intent_other", "ReviewIntent", "hold", False),
    ("review.operation_113", "ReviewOperation", "ab" * 113, True),
    ("review.operation_114", "ReviewOperation", "ab" * 114, False),
    ("review.operation_odd", "ReviewOperation", "abc", False),
    ("review.operation_upper", "ReviewOperation", "AB", False),
    ("review.revision", "ReviewRevision", "0" * 64, True),
    ("review.revision_63", "ReviewRevision", "0" * 63, False),
    ("review.revision_65", "ReviewRevision", "0" * 65, False),
    ("review.unit", "ReviewUnit", "U4294967295", True),
    ("review.unit_over", "ReviewUnit", "U4294967296", False),
    ("review.unit_zero", "ReviewUnit", "U0", False),
    ("review.blockers", "ReviewBlockers", _BLOCKERS, True),
    ("review.blockers_other", "ReviewBlockers", ["other"], False),
    ("review.blockers_twice", "ReviewBlockers", ["numeric", "numeric"], False),
    ("review.list_request", "ReviewListRequest", {"after_receipt_id": "16"}, True),
    ("review.list_request_missing", "ReviewListRequest", {}, False),
    ("review.list_request_extra", "ReviewListRequest", {"after_receipt_id": None, "limit": "1"}, False),
    ("review.list_request_stopped", "ReviewListRequest", {"stopped_after_receipt_id": None}, True),
    ("review.list_request_stopped_next", "ReviewListRequest", {"stopped_after_receipt_id": "16"}, True),
    ("review.list_request_stopped_zero", "ReviewListRequest", {"stopped_after_receipt_id": "0"}, False),
    ("review.list_request_both", "ReviewListRequest", {"after_receipt_id": None, "stopped_after_receipt_id": None}, False),
    ("review.row", "ReviewRow", _ROW, True),
    ("review.row_subscription", "ReviewRow", {**_ROW, "kind": "new_subscription", "amount": None}, True),
    ("review.row_subscription_amount", "ReviewRow", {**_ROW, "kind": "reported_resub"}, False),
    ("review.row_cheer_no_amount", "ReviewRow", {**_ROW, "amount": None}, False),
    ("review.row_anonymous", "ReviewRow", {**_ROW, "kind": "gift_bundle", "supporter_name": None}, True),
    ("review.row_resume", "ReviewRow", {**_ROW, "needs_resume": True, "resume_unit": "U1"}, True),
    ("review.row_resume_no_unit", "ReviewRow", {**_ROW, "needs_resume": True}, False),
    ("review.row_unit_no_resume", "ReviewRow", {**_ROW, "resume_unit": "U1"}, False),
    ("review.row_tip", "ReviewRow", _TIP_ROW, True),
    ("review.row_tip_five_reasons", "ReviewRow", {**_TIP_ROW, "tip": _FIVE}, True),
    ("review.row_tip_missing", "ReviewRow", {**_ROW, "kind": "tip", "amount": None}, False),
    ("review.row_tip_on_cheer", "ReviewRow", {**_ROW, "tip": _TIP}, False),
    ("review.row_tip_count", "ReviewRow", {**_TIP_ROW, "amount": "4"}, False),
    ("review.row_tip_reason_other", "ReviewRow", {**_TIP_ROW, "tip": {**_TIP, "reasons": ["review_pending"]}}, False),
    ("review.row_tip_reason_twice", "ReviewRow", {**_TIP_ROW, "tip": {**_TIP, "reasons": ["paused", "paused"]}}, False),
    ("review.row_tip_extra", "ReviewRow", {**_TIP_ROW, "tip": {**_TIP, "transaction": "a"}}, False),
    ("review.row_tip_number", "ReviewRow", {**_TIP_ROW, "tip": {**_TIP, "amount": 4.2}}, False),
    ("review.row_automatic", "ReviewRow", _AUTOMATIC, True),
    ("review.row_automatic_tip", "ReviewRow", _AUTOMATIC_TIP, True),
    ("review.row_automatic_false", "ReviewRow", {**_AUTOMATIC, "automatic": False}, False),
    ("review.row_automatic_no_flag", "ReviewRow", {k: v for k, v in _AUTOMATIC.items() if k != "needs_resume"}, False),
    ("review.row_automatic_not_open", "ReviewRow", {**_ROW, "automatic": True}, False),
    ("review.row_automatic_unit_null", "ReviewRow", {**_AUTOMATIC, "resume_unit": None}, False),
    ("review.row_automatic_no_unit", "ReviewRow", {k: v for k, v in _AUTOMATIC.items() if k != "resume_unit"}, False),
    ("review.row_automatic_tip_reason", "ReviewRow", {**_AUTOMATIC_TIP, "tip": _TIP}, False),
    ("review.row_automatic_tip_unclassified", "ReviewRow", {**_AUTOMATIC_TIP, "tip": {**_TIP, "reasons": [], "settlement_reason": "unclassified"}}, False),
    ("review.row_tip_no_reason", "ReviewRow", {**_TIP_ROW, "tip": {**_TIP, "reasons": []}}, False),
    ("review.row_tip_reasons_missing", "ReviewRow", {**_TIP_ROW, "tip": {k: v for k, v in _TIP.items() if k != "reasons"}}, False),
    ("review.list_16", "ReviewList", {"items": [_ROW] * 16, "next_after_receipt_id": "16"}, True),
    ("review.list_17", "ReviewList", {"items": [_ROW] * 17, "next_after_receipt_id": "17"}, False),
    ("review.stopped_advancing", "ReviewList", {"stopped": [], "next_after_receipt_id": "16"}, True),
    ("review.stopped_final", "ReviewList", {"stopped": [], "next_after_receipt_id": None}, True),
    ("review.stopped_16", "ReviewList", {"stopped": [_STOP] * 16, "next_after_receipt_id": "16"}, True),
    ("review.stopped_17", "ReviewList", {"stopped": [_STOP] * 17, "next_after_receipt_id": "17"}, False),
    ("review.stopped_mixed", "ReviewList", {"items": [], "stopped": [], "next_after_receipt_id": None}, False),
    *((f"review.stopped_{name}", "ReviewList", {"stopped": [{**_STOP, **change}], "next_after_receipt_id": None}, valid)
      for name, change, valid in (
          ("tip", {"provider": "streamelements"}, True),
          *((reason, {"reason": reason}, True) for reason in (
              "no_root_capture", "capacity", "conflict", "begin_unavailable", "writer_rollback")),
          ("reason_other", {"reason": "overflow"}, False), ("provider_other", {"provider": "kofi"}, False),
          ("name", {"supporter_name": "Viewer"}, False), ("action", {"resume_unit": "U1"}, False))),
    ("review.preview_request", "ReviewPreviewRequest", _CHOICE, True),
    ("review.preview_request_missing", "ReviewPreviewRequest", _PAIR, False),
    ("review.preview_request_extra", "ReviewPreviewRequest", {**_CHOICE, "operation_id": "01"}, False),
    *((f"review.previews_request_{name}", "ReviewPreviewsRequest", value, valid) for name, value, valid in (
        ("one", {"items": [_CHOICE]}, True), ("five", {"items": _MANY[:5]}, True),
        ("none", {"items": []}, False), ("six", {"items": _MANY}, False), ("missing", {}, False),
        ("extra", {"items": [_CHOICE], "operation_id": "01"}, False), ("item_missing", {"items": [_CHOICE, _PAIR]}, False),
        ("item_extra", {"items": [{**_CHOICE, "operation_id": "01"}]}, False))),
    *((f"review.previews_{name}", "ReviewPreviews", value, valid) for name, value, valid in (
        ("one", {"items": [_REVIEW_READY]}, True),
        ("five", {"items": [_REVIEW_READY, _HELD, _UNFIT, {**_UNFIT, "status": "unsupported"},
                            {**_REVIEW_READY, "intent": "reject"}]}, True),
        ("none", {"items": []}, False), ("six", {"items": [_REVIEW_READY] * 6}, False), ("missing", {}, False),
        ("extra", {"items": [_REVIEW_READY], "next_after_receipt_id": None}, False),
        ("item_missing", {"items": [_CHOICE]}, False), ("error", {"items": [_REVIEW_READY, {"error": "unavailable"}]}, False))),
    *((f"review.{name}_{case}", component, {**request, "settle": settle}, valid)
      for name, component, request in (("preview_settle", "ReviewPreviewRequest", _CHOICE),
                                       ("decision_settle", "ReviewDecisionRequest", _DECIDE))
      for case, settle, valid in _SETTLES),
    *((f"review.{name}_{case}", component, {**request, **entry}, valid)
      for name, component, request in (("preview_manual", "ReviewPreviewRequest", _CHOICE),
                                       ("decision_manual", "ReviewDecisionRequest", _DECIDE))
      for case, entry, valid in _ENTRIES),
    ("review.preview_settle_reject", "ReviewPreviewRequest", {**_CHOICE, "intent": "reject", "settle": ["paused"]}, False),
    ("review.preview_settle_reject_rate", "ReviewPreviewRequest", {**_CHOICE, "intent": "reject", "settle": [_RATE_CHOICE]}, False),
    ("review.decision_settle_reject", "ReviewDecisionRequest", {**_DECIDE, "intent": "reject", "settle": ["paused"]}, False),
    ("review.decision_settle_reject_rate", "ReviewDecisionRequest", {**_DECIDE, "intent": "reject", "settle": [_RATE_CHOICE]}, False),
    ("review.totals", "ReviewTotals", {**_TOTALS, "cap_loss_ms": "-1"}, True),
    ("review.totals_missing", "ReviewTotals", {"main_added_ms": "0"}, False),
    ("review.award_64", "ReviewAward", {**_AWARD, "crossings": [_CROSSING] * 64}, True),
    ("review.award_65", "ReviewAward", {**_AWARD, "crossings": [_CROSSING] * 65}, False),
    ("review.preview_ready", "ReviewPreview", _REVIEW_READY, True),
    ("review.preview_conversion", "ReviewPreview", {**_REVIEW_READY, "conversion": _CONVERSION}, True),
    ("review.preview_conversion_pin", "ReviewPreview", {**_REVIEW_READY, "conversion": _CONVERSION_PIN}, True),
    ("review.preview_conversion_held", "ReviewPreview", {**_HELD, "conversion": _CONVERSION}, False),
    ("review.preview_conversion_reject", "ReviewPreview", {**_REVIEW_READY, "intent": "reject", "conversion": _CONVERSION}, False),
    *((f"review.preview_conversion_{name}", "ReviewPreview", {**_REVIEW_READY, "conversion": value}, False)
      for name, value in _NOT_CONVERSIONS.items()),
    ("review.preview_manual_conversion", "ReviewPreview", {**_REVIEW_READY, "conversion": _BY_HAND}, True),
    ("review.preview_manual_inverse_conversion", "ReviewPreview", {**_REVIEW_READY, "conversion": _BY_INVERSE}, True),
    ("review.preview_manual_conversion_held", "ReviewPreview", {**_HELD, "conversion": _BY_HAND}, False),
    *((f"review.preview_manual_conversion_{name}", "ReviewPreview", {**_REVIEW_READY, "conversion": value}, False)
      for name, value in _NOT_BY_HAND.items()),
    ("review.preview_ready_no_award", "ReviewPreview", {**_REVIEW_READY, "award": None}, False),
    ("review.preview_ready_blocked", "ReviewPreview", {**_REVIEW_READY, "blockers": ["settlement"]}, False),
    ("review.preview_reject", "ReviewPreview", {**_REVIEW_READY, "intent": "reject", "blockers": ["settlement"], "award": None}, True),
    ("review.preview_reject_five_reasons", "ReviewPreview", {**_REVIEW_READY, "intent": "reject", "blockers": ["evidence", "valuation", "settlement"], "award": None}, True),
    ("review.preview_tip", "ReviewPreview", {**_REVIEW_READY, "intent": "reject", "tip": _TIP}, False),
    ("review.preview_held", "ReviewPreview", _HELD, True),
    ("review.preview_held_empty", "ReviewPreview", {**_HELD, "blockers": []}, False),
    ("review.preview_finished", "ReviewPreview", {**_HELD, "status": "finished", "blockers": ["finished"]}, True),
    ("review.preview_finished_reject", "ReviewPreview", {**_HELD, "intent": "reject", "status": "finished", "blockers": ["finished"]}, False),
    ("review.preview_finished_other", "ReviewPreview", {**_HELD, "status": "finished"}, False),
    ("review.preview_resume", "ReviewPreview", {**_HELD, "status": "needs_resume", "blockers": None}, True),
    ("review.preview_unsupported_blocked", "ReviewPreview", {**_HELD, "status": "unsupported"}, False),
    ("review.decision_request", "ReviewDecisionRequest", {**_DECIDE, "reason": "a" * 256}, True),
    ("review.decision_request_257", "ReviewDecisionRequest", {**_DECIDE, "reason": "a" * 257}, False),
    ("review.decision_request_missing", "ReviewDecisionRequest", {**_CHOICE, "operation_id": "01"}, False),
    ("review.decided", "ReviewDecided", _APPLIED, True),
    ("review.decided_extra", "ReviewDecided", {**_APPLIED, "blockers": []}, False),
    ("review.not_decided", "ReviewNotDecided", _NOT_DECIDED, True),
    ("review.not_decided_finished", "ReviewNotDecided", {**_NOT_DECIDED, "status": "finished", "blockers": ["settlement", "finished"]}, True),
    ("review.not_decided_finished_reject", "ReviewNotDecided", {**_NOT_DECIDED, "intent": "reject", "status": "finished", "blockers": ["finished"]}, False),
    ("review.not_decided_finished_other", "ReviewNotDecided", {**_NOT_DECIDED, "status": "finished"}, False),
    ("review.not_decided_operation", "ReviewNotDecided", {**_NOT_DECIDED, "operation_id": "01"}, False),
    ("review.rejected", "ReviewDecision", _REJECTED, True),
    ("review.rejected_totals", "ReviewDecision", {**_REJECTED, "actual": _TOTALS}, False),
    ("review.applied_reject", "ReviewDecision", {**_APPLIED, "intent": "reject"}, False),
    ("review.applied_no_totals", "ReviewDecision", {**_APPLIED, "actual": None}, False),
    ("review.decision_unsupported", "ReviewDecision", {**_NOT_DECIDED, "status": "unsupported", "blockers": None}, True),
    ("review.decision_held_null", "ReviewDecision", {**_NOT_DECIDED, "blockers": None}, False),
    ("review.resume_request", "ReviewResumeRequest", _RESUME, True),
    ("review.resume_request_missing", "ReviewResumeRequest", {**_PAIR, "unit": "U1"}, False),
    ("review.resumed", "ReviewResumed", _RESUMED, True),
    ("review.resumed_status", "ReviewResumed", {**_RESUMED, "status": "applied"}, False),
    *_credited("request", "CreditedListRequest", {"after_receipt_id": None},
               ("last", {"after_receipt_id": "18446744073709551615"}, True), ("over", {"after_receipt_id": "18446744073709551616"}, False),
               ("zero", {"after_receipt_id": "0"}, False), ("number", {"after_receipt_id": 1}, False),
               ("stopped", {"stopped_after_receipt_id": None}, False)),
    *_credited("list", "CreditedList", {"items": [], "next_after_receipt_id": None},
               ("16", {"items": [_GIVEN] * 16, "next_after_receipt_id": "16"}, True), ("17", {"items": [_GIVEN] * 17}, False),
               ("next_zero", {"next_after_receipt_id": "0"}, False)),
    *_credited("fraction", "CreditedFraction", _MONEY, ("zero", _ZERO, True), ("zero_fifths", {"numerator": "0"}, False),
               ("longest", {"numerator": "9" * 1023, "denominator": "9" * 512}, True), ("numerator_over", {"numerator": "9" * 1024}, False),
               ("denominator_over", {"denominator": "9" * 513}, False), ("denominator_zero", {"denominator": "0"}, False),
               ("negative", {"numerator": "-1"}, False), ("leading_zero", {"numerator": "021"}, False), ("number", {"numerator": 21}, False)),
    *_credited("timer", "CreditedTimer", _OUT, ("most", {"restored_ms": "9223372036854775807"}, True),
               ("over", {"restored_ms": "9223372036854775808"}, False), ("null", {"restored_ms": None}, False)),
    *_credited("projection", "CreditedProjection", _PLAN, ("held", {"disposition": "held"}, True), ("finished", {"disposition": "finished"}, True),
               ("other", {"disposition": "open"}, False), ("debt_negative", {"time_debt_ms": "-1"}, False)),
    *_credited("refunds", "CreditedRefunds", _BACK,
               ("untimed", {"time": None, "outcome": None}, True), ("untimed_zero", {"time": None, "outcome": _PLAN}, False),
               ("timed_no_outcome", {"outcome": None}, False), ("untimed_choice", {**_EITHER, "time": None}, False),
               ("used_up", {**_NO_OFFER, "refusal": "exhausted", "accepted_money": _MONEY, "remaining_money": _ZERO}, True),
               ("spent_offer", {"accepted_money": _MONEY, "remaining_money": _ZERO}, False),
               ("spent_other", {**_NO_OFFER, "refusal": "resource_limit", "accepted_money": _MONEY, "remaining_money": _ZERO}, False),
               ("left_exhausted", {**_NO_OFFER, "refusal": "exhausted"}, False),
               ("not_started", _NO_OFFER, True), ("unavailable_offer", {**_NO_OFFER, "offer": "42e-1"}, False),
               ("refused_determined", {"refusal": "resource_limit"}, False), ("refusal_other", {**_NO_OFFER, "refusal": "wrong_currency"}, False),
               ("choice", _EITHER, True), ("choice_outcome", {**_EITHER, "outcome": _PLAN}, False),
               ("choice_stop", {**_EITHER, "carry": None}, True), ("choice_carry", {**_EITHER, "stop": None}, True),
               ("choice_none", {**_EITHER, "stop": None, "carry": None, "offer": None}, True),
               ("choice_none_offer", {**_EITHER, "stop": None, "carry": None}, False), ("choice_no_offer", {**_EITHER, "offer": None}, False),
               ("determined_stop", {"stop": _PLAN}, False), ("determined_no_offer", {"offer": None}, False),
               ("debt", {**_NO_OFFER, "status": "debt_overflow"}, True), ("debt_offer", {**_NO_OFFER, "status": "debt_overflow", "offer": "42e-1"}, False),
               ("units_none", {"units": []}, True), ("units_1024", {"units": [_LEFT_UNIT] * 1024}, True), ("units_1025", {"units": [_LEFT_UNIT] * 1025}, False),
               ("count", {"units": [{**_LEFT_UNIT, "kind": "whole_count"}]}, True), ("unit_zero", {"units": [{**_LEFT_UNIT, "request_ordinal": "0"}]}, False),
               ("unit_time", {"units": [{**_LEFT_UNIT, "kind": "time"}]}, False), ("offer_zero", {"offer": "0e-1"}, False), ("offer_513", {"offer": "1" * 513}, False)),
    *_credited("row", "CreditedRow", _GIVEN, ("loss", {"actual": {**_ACTUAL, "cap_loss_ms": "9223372036854777808"}}, True),
               ("loss_negative", {"actual": {**_ACTUAL, "cap_loss_ms": "-1"}}, False), ("loss_zeros", {"actual": {**_ACTUAL, "cap_loss_ms": "00"}}, False),
               ("added_over", {"actual": {**_ACTUAL, "main_added_ms": "9223372036854775808"}}, False), ("anonymous", {"supporter_name": None}, True),
               ("count", {"amount": "1"}, False), ("untimed", {"timed": False, "actual": _UNTIMED}, False),
               ("untimed_null", {"timed": False, "actual": _UNTIMED, "tip": {**_PAID, "refunds": {**_BACK, "time": None, "outcome": None}}}, True),
               ("untimed_added", {"timed": False, "tip": _UNSHOWN}, False), ("reversed", {"tip": {**_UNSHOWN, "history": "reversed"}}, True),
               ("unavailable", {"tip": _UNSHOWN}, True), ("shown_no_refunds", {"tip": {**_UNSHOWN, "history": "shown"}}, False),
               *((f"{history}_refunds", {"tip": {**_PAID, "history": history}}, False) for history in ("reversed", "unavailable")),
               ("money_zero", {"tip": {**_PAID, "comparison_money": _ZERO}}, False), ("money_2979", {"tip": {**_PAID, "comparison_money": {**_MONEY, "numerator": "9" * 2979}}}, True),
               ("money_2980", {"tip": {**_PAID, "comparison_money": {**_MONEY, "numerator": "9" * 2980}}}, False),
               ("tip_payment", {"tip": {**_PAID, "transaction": "a"}}, False)),
    *_credited("cheer", "CreditedRow", _GIVEN_CHEER, ("tip", {"tip": _PAID}, False), ("no_count", {"amount": None}, False), ("zero", {"amount": "0"}, False),
               ("subscription", {"kind": "new_subscription", "amount": None}, True)),
    *_credited("refund_ask", "RefundPreviewRequest", _REFUND, ("offer", {"amount": "42e-1"}, True),
               *((f"amount_{i}", {"amount": value}, False) for i, value in enumerate(("0", "-1", "01", ".5", "1e", 1, "1" * 513))),
               ("currency", {"currency": "eur"}, False), ("receipt_zero", {"receipt_id": "0"}, False),
               ("contribution_over", {"contribution_id": "18446744073709551616"}, False)),
    *_credited("refund_report", "RefundRecordRequest", _REPORTED, ("carry", {"policy": "carry_time_debt"}, True),
               ("review", {"policy": "require_review"}, False), ("no_choice", {"policy": None}, False),
               ("position_over", {"position": "9223372036854775808"}, False), ("position_number", {"position": 0}, False),
               ("operation_113", {"operation_id": "ab" * 113}, True), ("operation_114", {"operation_id": "ab" * 114}, False),
               ("operation_odd", {"operation_id": "abc"}, False), ("revision_short", {"expected_revision": "0" * 63}, False),
               ("reason_empty", {"reason": ""}, False), ("reason_257", {"reason": "a" * 257}, False)),
    *_credited("refund_history_ask", "RefundHistoryRequest", {**_PAIR, "position": "0"}, ("last", {"position": "9223372036854775807"}, True),
               ("padded", {"position": "00"}, False), ("receipt_zero", {"receipt_id": "0"}, False)),
    *_credited("refund_effects", "RefundRequest", _ASKED, ("untimed", _UNTIMED_ASK, True), ("units_1025", {"units": _ASKED["units"] * 1025}, False),
               *((f"unit_{i}", {"units": [{**_ASKED["units"][0], **change}]}, valid) for i, (change, valid) in enumerate((
                   ({"kind": "whole_count"}, True), ({"request_ordinal": "0"}, False), ({"kind": "time"}, False), ({"units": "-1"}, False)))),
               ("time_negative", {"time": {"main_ms": "-1", "restoration_ms": "0"}}, False)),
    *_credited("refund_preview", "RefundPreview", _QUOTED, ("untimed", {"asked": _UNTIMED_ASK, "outcome": None}, True),
               ("untimed_outcome", {"asked": _UNTIMED_ASK}, False), ("timed_no_outcome", {"outcome": None}, False),
               ("no_revision", {"expected_revision": None}, False), ("no_request", {"asked": None}, False),
               *((f"refused_{why}", {**_NO_QUOTE, "refusal": why}, True) for why in ("wrong_currency", "exceeds_remaining", "resource_limit")),
               ("refused_other", {**_NO_QUOTE, "refusal": "invalid_amount"}, False), ("refused_result", {"refusal": "resource_limit"}, False),
               ("refused_request", {**_NO_QUOTE, "asked": _ASKED}, False), ("refused_revision", {**_NO_QUOTE, "expected_revision": "0" * 64}, False),
               ("spent", {**_NO_QUOTE, "refusal": "exhausted", "accepted_money": _MONEY, "remaining_money": _ZERO}, True),
               ("spent_other", {**_NO_QUOTE, "remaining_money": _ZERO}, False), ("left_exhausted", {**_NO_QUOTE, "refusal": "exhausted"}, False),
               ("not_started", _UNUSABLE, True), ("not_started_revision", {**_UNUSABLE, "expected_revision": "0" * 64}, False),
               ("choice", _CHOOSE, True), ("choice_stop", {**_CHOOSE, "carry": None}, True), ("choice_outcome", {**_CHOOSE, "outcome": _TENTH}, False),
               ("choice_none", {**_CHOOSE, "stop": None, "carry": None}, False), ("choice_no_revision", {**_CHOOSE, "expected_revision": None}, False),
               ("choice_untimed", {**_CHOOSE, "asked": _UNTIMED_ASK}, False), ("determined_stop", {"stop": _TENTH}, False),
               ("debt", {**_UNUSABLE, "status": "debt_overflow"}, True), ("debt_untimed", {**_UNUSABLE, "status": "debt_overflow", "asked": _UNTIMED_ASK}, False)),
    *_credited("refund_entry", "RefundEntry", _ENTRY, ("another", {"actor": "another_owner"}, True), ("untimed", _UNTIMED_ENTRY, True),
               ("unknown", _NO_ORIGIN, True), *((f"unknown_{key}", {**_NO_ORIGIN, key: _ENTRY[key]}, False) for key in ("actor", "reason", "policy")),
               *((f"owner_{key}", {key: None}, False) for key in ("actor", "reason", "policy", "timer", "disposition")),
               ("source", {"source": "provider"}, False), ("actor", {"actor": "41"}, False), ("position_zero", {"position": "0"}, False),
               ("untimed_timer", {"asked": _UNTIMED_ASK}, False), ("utc_before", {"recorded_utc_ms": "-1"}, True)),
    *_credited("refund_recorded", "RefundRecorded", {"operation_id": "01", "entry": _ENTRY}, ("another", {"entry": {**_ENTRY, "actor": "another_owner"}}, False),
               ("unknown", {"entry": _NO_ORIGIN}, False), ("none", {"entry": None}, False)),
    *_credited("refund_history", "RefundHistory", {"entry": _ENTRY, "resolution": None}, ("empty", {"entry": None}, True), ("unknown", {"entry": _NO_ORIGIN}, True),
               ("held", {"entry": {**_ENTRY, "disposition": "held"}}, True), ("resolved", {"entry": {**_ENTRY, "disposition": "held"}, "resolution": _TENTH}, True),
               ("resolved_held", {"entry": {**_ENTRY, "disposition": "held"}, "resolution": {**_TENTH, "disposition": "held"}}, False),
               ("applied_resolved", {"resolution": _TENTH}, False), ("empty_resolved", {"entry": None, "resolution": _TENTH}, False)),
    *_rates("ask", "RateStatusRequest", {}),
    *_rates("choice", "RateChoice", {**_REFRESH, "source": "frankfurter_ecb"}, *_RATE_COMMAND, ("other", {"source": "open_exchange_rates"}, False),
            ("none", {"source": None}, False)),
    *_rates("refresh", "RateRefresh", _REFRESH, *_RATE_COMMAND),
    *_rates("receipt", "RateReceipt", _ACCEPTED, ("unchanged", {"outcome": "unchanged", "attempt": None, "replayed": True}, True), ("most", {"attempt": _U64}, True),
            ("attempt_zero", {"attempt": "0"}, False), ("joined", {"outcome": "joined"}, True), ("joined_none", {"outcome": "joined", "attempt": None}, False),
            ("rejected", {"outcome": "rejected"}, False), ("caused", {"cause": "busy"}, False), ("known_end", {"eligible_utc_ms": "1"}, False), ("held", _WAITING_REPLY, True),
            ("held_end", {**_WAITING_REPLY, "eligible_utc_ms": _I64_LOW}, True), ("held_no_cause", {**_WAITING_REPLY, "cause": None}, False),
            *((f"pending_{why}", {**_WAITING_REPLY, "outcome": "pending", "cause": why}, True) for why in ("busy", "retry", "clock_unknown", "denied")),
            ("pending_other", {**_WAITING_REPLY, "outcome": "pending", "cause": "other"}, False), ("replay_null", {"replayed": None}, False)),
    *_rates("basis", "RateBasis", _BASIS, ("unknown", {"rate_date": None, "date_warning": "unknown", "fetched_utc_ms": None}, True),
            ("due", {"date_warning": "due"}, True), ("no_fetch", {"date_warning": "no_fetch"}, False), ("short_year", {"rate_date": "26-12-01"}, False),
            ("time", {"rate_date": "2026-12-01\n"}, False), ("fetched_low", {"fetched_utc_ms": _I64_LOW}, True), ("fetched_number", {"fetched_utc_ms": 1}, False)),
    *_rates("state", "RateState", _RATES,
            ("fresh", {**dict.fromkeys(("next_slot_utc_ms", "permitted_utc_ms", "success_utc_ms", "fetch_age_ms", "result", "last_failure")), "history": "never_succeeded", "fetch_warning": "no_fetch", "basis": [], "requests": "0", "waits": []}, True),
            ("unknown", {"history": "unknown", "fetch_warning": "unknown", "last_failure": {"attempt": _U64, "utc_ms": None}}, True),
            ("other_source", {"source": "manual"}, False), ("no_interval", {"interval_ms": "0"}, False), ("no_threshold", {"fetch_threshold_ms": "0"}, True),
            ("most", {"interval_ms": _MAXIMUM, "newest": _U64, "requests": _U64, "uncertain": _U64}, True), ("newest_zero", {"newest": "0"}, False),
            ("age_negative", {"fetch_age_ms": "-1"}, False), ("requests_over", {"requests": "18446744073709551616"}, False),
            *((f"press_{why}", {"press": why}, True) for why in ("busy", "provider_wait", "retry", "clock_unknown", "denied")),
            ("press_other", {"press": "other"}, False), *((f"result_{why}", {"result": why}, True) for why in ("transient", "invalid_reply", "stale_binding")),
            ("result_other", {"result": "timeout"}, False), ("history_null", {"history": None}, False), ("warning_due", {"fetch_warning": "due"}, True),
            ("warning_other", {"fetch_warning": "old"}, False), ("failure_kind", {"last_failure": {**_RATES["last_failure"], "kind": "limited"}}, False),
            ("failure_zero", {"last_failure": {"attempt": "0", "utc_ms": None}}, False), ("basis_16", {"basis": [_BASIS] * 16}, True),
            ("basis_17", {"basis": [_BASIS] * 17}, False), ("waits_none", {"waits": []}, True), ("waits_all", {"waits": _WAITS}, True),
            ("waits_other", {"waits": ["cadence"]}, False), ("waits_twice", {"waits": ["retry", "retry"]}, False)),
    *_rates("status", "RateStatus", {"available": ["frankfurter_ecb"], "revision": "5", "state": _RATES}, ("none", {"revision": "0", "state": None}, True),
            ("zero_state", {"revision": "0"}, False), ("chosen_null", {"state": None}, False), ("none_available", {"available": []}, False),
            ("more", {"available": ["frankfurter_ecb", "manual"]}, False), ("most", {"revision": _U64}, True), ("number", {"revision": 5}, False)),
    ("trial.minimum", "SetupTrialRequest", {"bits": "1"}, True),
    ("trial.maximum", "SetupTrialRequest", {"bits": "1000000"}, True),
    ("trial.zero", "SetupTrialRequest", {"bits": "0"}, False),
    ("trial.over", "SetupTrialRequest", {"bits": "1000001"}, False),
    ("trial.leading_zero", "SetupTrialRequest", {"bits": "01"}, False),
    ("trial.number", "SetupTrialRequest", {"bits": 1}, False),
    ("trial.missing", "SetupTrialRequest", {}, False),
    ("trial.extra", "SetupTrialRequest", {"bits": "1", "operation_id": "01"}, False),
    ("trial.scope", "SetupTrialRequest", {"bits": "1", "scope": "live"}, False),
    ("trial.complete", "SetupTrialResult", _TRIAL, True),
    ("trial.refusal", "SetupTrialResult", _REFUSED, True),
    ("trial.partial", "SetupTrialResult", {**_REFUSED, "matched_rules": "1"}, False),
    ("trial.unknown", "SetupTrialResult", {**_REFUSED, "reason": "other"}, False),
    ("trial.live", "SetupTrialResult", {**_TRIAL, "simulated": False}, False),
    ("trial.coverage", "SetupTrialResult", {**_TRIAL, "not_covered": []}, False),
    ("trial.score", "SetupTrialResult", {**_TRIAL, "score_delta_micro_points": 0}, False),
    ("guided.bits", "GuidedTrialRequest", {"bits": "1000000"}, True),
    ("guided.longest", "GuidedTrialRequest", {"kind": "tip", "amount": "1e" + "0" * 510}, True),
    *((f"guided.{one['kind']}", "GuidedTrialRequest", one, True) for one in _TRIED_KINDS),
    *((f"guided.bad_{index}", "GuidedTrialRequest", one, False) for index, one in enumerate(_BAD_KINDS)),
    *((f"trial.request_{one['kind']}", "SetupTrialRequest", one, False) for one in _TRIED_KINDS),
    *((f"trial.shown_{kind}", "SetupTrialResult", one, True) for kind, one in _KIND_RESULTS.items()),
    *((f"trial.shown_{kind}_{name}", "SetupTrialResult", {**one, **change}, False) for kind, one in _KIND_RESULTS.items()
      for name, change in (("bits", {"bits": "1"}), ("coverage", {"not_covered": _TRIAL["not_covered"][:-1]}),
                           ("refused", _REFUSED), ("other_kind", {"kind": "gift_bundle" if kind != "gift_bundle" else "tip"}))),
    *((f"trial.shown_{kind}_currency", "SetupTrialResult", {**one, "reporting_currency": "EUR"}, False)
      for kind, one in _KIND_RESULTS.items() if kind != "tip"),
    *((f"trial.tip_currency_{value}", "SetupTrialResult", {**_KIND_RESULTS["tip"], "reporting_currency": value}, False)
      for value in ("eur", "EURO", "", None)),
    ("trial.tip_no_currency", "SetupTrialResult",
     {key: value for key, value in _KIND_RESULTS["tip"].items() if key != "reporting_currency"}, False),
    ("links.name", "OverlayLinkName", "progress", True),
    ("links.other_name", "OverlayLinkName", "scene", False),
    ("links.command", "OverlayLinkCommand", _LINK_COMMAND, True),
    ("links.maximum", "OverlayLinkCommand",
     {"overlay": "progress", "operation_id": "00" * 256, "expected_revision": "9223372036854775807"}, True),
    ("links.overlay", "OverlayLinkCommand", {**_LINK_COMMAND, "overlay": "scene"}, False),
    ("links.odd", "OverlayLinkCommand", {**_LINK_COMMAND, "operation_id": "0"}, False),
    ("links.empty", "OverlayLinkCommand", {**_LINK_COMMAND, "operation_id": ""}, False),
    ("links.leading_zero", "OverlayLinkCommand", {**_LINK_COMMAND, "expected_revision": "01"}, False),
    ("links.negative", "OverlayLinkCommand", {**_LINK_COMMAND, "expected_revision": "-1"}, False),
    ("links.over", "OverlayLinkCommand",
     {**_LINK_COMMAND, "expected_revision": "9223372036854775808"}, False),
    ("links.number", "OverlayLinkCommand", {**_LINK_COMMAND, "expected_revision": 0}, False),
    ("links.missing", "OverlayLinkCommand", {"overlay": "timer", "operation_id": "01"}, False),
    ("links.extra", "OverlayLinkCommand", {**_LINK_COMMAND, "link": ""}, False),
    ("links.issued", "OverlayLinkIssued", _LINK, True),
    ("links.issued_zero", "OverlayLinkIssued", {**_LINK, "generation": "0"}, False),
    ("links.issued_token", "OverlayLinkIssued", {**_LINK, "link": _LINK["link"][:-1]}, False),
    ("links.revoked", "OverlayLinkRevoked", _REVOKED, True),
    ("links.never", "OverlayLinkRevoked",
     {**_REVOKED, "generation": "0", "disposition": "unchanged"}, True),
    ("links.revoked_link", "OverlayLinkRevoked", {**_REVOKED, "link": ""}, False),
    ("links.state", "OverlayLinks", {"overlays": [_NO_LINK, _LINK_STATE]}, True),
    ("links.order", "OverlayLinks",
     {"overlays": [{**_NO_LINK, "overlay": "progress"}, {**_LINK_STATE, "overlay": "timer"}]}, False),
    ("links.one", "OverlayLinks", {"overlays": [_NO_LINK]}, False),
    ("links.none_changed", "OverlayLinks",
     {"overlays": [{**_NO_LINK, "changed_utc_ms": "1"}, _LINK_STATE]}, False),
    ("links.active_zero", "OverlayLinks",
     {"overlays": [_NO_LINK, {**_LINK_STATE, "generation": "0"}]}, False),
    ("links.state_link", "OverlayLinks", {"overlays": [_NO_LINK, {**_LINK_STATE, "link": ""}]}, False),
    ("status.link_unknown", "SetupStatus", _STATUS, True),
    ("status.link_known", "SetupStatus",
     {**_STATUS, "providers": [{**_TWITCH, "linked": True}, {**_SE, "linked": False}]}, True),
    ("status.missing", "SetupStatus", {k: v for k, v in _STATUS.items() if k != "rule_count"}, False),
    ("status.extra", "SetupStatus", {**_STATUS, "url": ""}, False),
    ("status.step", "SetupStatus",
     {**_STATUS, "steps": [{"step": "other", "state": "done"}, *_STEPS[1:]]}, False),
    ("status.state", "SetupStatus",
     {**_STATUS, "steps": [{"step": "owner", "state": "other"}, *_STEPS[1:]]}, False),
    ("status.short", "SetupStatus", {**_STATUS, "steps": _STEPS[:-1]}, False),
    ("status.long", "SetupStatus", {**_STATUS, "steps": _STEPS + _STEPS[:1]}, False),
    ("status.blocker", "SetupStatus", {**_STATUS, "start_blockers": ["other"]}, False),
    ("time.unsaved", "SetupTime", _TIME, True),
    ("time.largest", "SetupTime",
     {"initial_main_ms": _MAXIMUM, "maximum_main_ms": _MAXIMUM, "hard_end_utc_ms": _MAXIMUM,
      "end_mode": "immediate", "grace_duration_ms": _MAXIMUM, "grace_reuse": "shared",
      "revision": _MAXIMUM, "editable": False}, True),
    ("time.hard_end_zero", "SetupTime", {**_TIME, "hard_end_utc_ms": "0"}, True),
    ("time.start_zero", "SetupTime", {**_TIME, "initial_main_ms": "0"}, False),
    ("time.maximum_zero", "SetupTime", {**_TIME, "maximum_main_ms": "0"}, False),
    ("time.over", "SetupTime", {**_TIME, "initial_main_ms": "9223372036854775808"}, False),
    ("time.leading_zero", "SetupTime", {**_TIME, "maximum_main_ms": "01"}, False),
    ("time.negative_end", "SetupTime", {**_TIME, "hard_end_utc_ms": "-1"}, False),
    ("time.negative_grace", "SetupTime", {**_TIME, "grace_duration_ms": "-1"}, False),
    ("time.null_grace", "SetupTime", {**_TIME, "grace_duration_ms": None}, False),
    ("time.number", "SetupTime", {**_TIME, "initial_main_ms": 1}, False),
    ("time.confirmation", "SetupTime", {**_TIME, "end_mode": "confirmation"}, False),
    ("time.reuse", "SetupTime", {**_TIME, "grace_reuse": "never"}, False),
    ("time.null_revision", "SetupTime", {**_TIME, "revision": None}, False),
    ("time.editable_text", "SetupTime", {**_TIME, "editable": "true"}, False),
    *((f"time.missing_{name}", "SetupTime",
       {key: value for key, value in _TIME.items() if key != name}, False) for name in _TIME),
    ("time.extra", "SetupTime", {**_TIME, "timer_ref": "main"}, False),
    ("time_save.smallest", "SetupTimeSave", _SAVE, True),
    ("time_save.largest", "SetupTimeSave",
     {"initial_main_ms": _MAXIMUM, "maximum_main_ms": _MAXIMUM, "hard_end_utc_ms": _MAXIMUM,
      "end_mode": "immediate", "grace_duration_ms": _MAXIMUM, "grace_reuse": "shared",
      "operation_id": "f" * 512, "expected_revision": _MAXIMUM}, True),
    *((f"time_save.{name}_{value}", "SetupTimeSave", {**_SAVE, name: value}, False) for name, value in (
        ("initial_main_ms", "0"), ("initial_main_ms", None), ("maximum_main_ms", "0"),
        ("maximum_main_ms", 1), ("hard_end_utc_ms", "-1"), ("hard_end_utc_ms", "01"),
        ("end_mode", "confirmation"), ("grace_duration_ms", None), ("grace_reuse", "never"),
        ("operation_id", ""), ("operation_id", "0"), ("operation_id", "0A"),
        ("expected_revision", "9223372036854775808"), ("expected_revision", 0))),
    *((f"time_save.missing_{name}", "SetupTimeSave",
       {key: value for key, value in _SAVE.items() if key != name}, False) for name in _SAVE),
    ("time_save.timer_ref", "SetupTimeSave", {**_SAVE, "timer_ref": "main"}, False),
    ("time_save.editable", "SetupTimeSave", {**_SAVE, "editable": True}, False),
    ("time_saved.first", "SetupTimeSaved", {"revision": "1"}, True),
    ("time_saved.zero", "SetupTimeSaved", {"revision": "0"}, False),
    ("time_saved.extra", "SetupTimeSaved", {"revision": "1", "editable": True}, False),
    ("rules.none", "SetupRules", _RULES, True),
    ("rules.two", "SetupRules", {**_RULES, "definitions": [_RULE, _RULE]}, True),
    *((f"rules.{name}_{value}", "SetupRules", {**_RULES, name: value}, False) for name, value in (
        ("configuration_ref", ""), ("configuration_ref", "5"), ("configuration_ref", "server-file"),
        ("maximum_chain_depth", "0"), ("maximum_chain_depth", 1), ("maximum_chain_depth", "01"),
        ("maximum_generated_events", "4294967296"), ("definitions", None))),
    *((f"rules.missing_{name}", "SetupRules",
       {key: value for key, value in _RULES.items() if key != name}, False) for name in _RULES),
    ("rules.extra", "SetupRules", {**_RULES, "revision": "0"}, False),
    ("try.numbers", "SetupRulesTry", _TRY, True),
    ("try.reason", "SetupRulesTry", _TRY_REFUSED, True),
    ("try.no_selection", "SetupRulesTry", {**_TRY_REFUSED, "rules": None, "priority_ties": []}, True),
    *((f"try.blocked_{decision}", "SetupRulesTry",
       {**_TRY, "rules": [{**_OFF, "decision": decision, "blocked_by": "72"}]}, True)
      for decision in ("excluded", "exclusive_group")),
    *((f"try.missing_{name}", "SetupRulesTry",
       {key: value for key, value in _TRY.items() if key != name}, False) for name in _TRY),
    ("try.extra", "SetupRulesTry", {**_TRY, "disposition": "not_simulated"}, False),
    *((f"try.{name}_{index}", "SetupRulesTry", {**_TRY, name: value}, False) for index, (name, value) in enumerate((
        ("simulated", False), ("bits", "0"), ("bits", 100), ("configuration_ref", ""), ("reason", "other"),
        ("reason", "missing_fact"), ("totals", None), ("totals", {**_TOTALS, "main_delta_ms": 0}),
        ("totals", {"limited": False}), ("rules", None), ("priority_ties", [["72"]]),
        ("priority_ties", [["72", ""]]), ("not_covered", [])))),
    ("try.reason_totals", "SetupRulesTry", {**_TRY_REFUSED, "totals": _TOTALS}, False),
    ("try.reason_action", "SetupRulesTry", {**_TRY_REFUSED, "rules": [_RAN]}, False),
    ("try.no_selection_tie", "SetupRulesTry", {**_TRY_REFUSED, "rules": None}, False),
    *((f"try.rule_missing_{name}", "SetupRulesTry",
       {**_TRY, "rules": [{key: value for key, value in _RAN.items() if key != name}]}, False) for name in _RAN),
    *((f"try.rule_{index}", "SetupRulesTry", {**_TRY, "rules": [{**rule, **change}]}, False)
      for index, (rule, change) in enumerate((
          (_RAN, {"rule_ref": ""}), (_RAN, {"decision": "other"}), (_RAN, {"blocked_by": "73"}), (_RAN, {"name": "n"}),
          (_OFF, {"decision": "excluded"}), (_OFF, {"decision": "exclusive_group"}), (_OFF, {"blocked_by": "72"}),
          (_OFF, {"actions": [_TRIED_ACTION]})))),
    *((f"try.action_missing_{name}", "SetupRulesTry", {**_TRY, "rules": [{**_RAN, "actions": [
        {key: value for key, value in _TRIED_ACTION.items() if key != name}]}]}, False) for name in _TRIED_ACTION),
    *((f"try.action_{name}", "SetupRulesTry",
       {**_TRY, "rules": [{**_RAN, "actions": [{**_TRIED_ACTION, name: value}]}]}, False) for name, value in (
        ("action_ref", ""), ("unit", "whole_count"), ("requested", 5), ("applied", "9223372036854775808"),
        ("limited", None), ("fixed", "5"))),
    *((f"draft.{kind}", "SetupRuleDraftRequest", {**_AT, "kind": kind, **more}, True) for kind, more in (
        ("new", {"definition": ""}), ("replace", {"definition": _DRAFT["definition"]}), ("remove", {}), ("move", {"to": "4096"}))),
    *((f"{name}.{kind}.{scope}", form, {**at, "kind": kind, **more, "scope": scope}, scope == "live")
      for name, form, at in (("draft_scope", "SetupRuleDraftRequest", _AT), ("save_scope", "SetupRuleSaveRequest", _KEEP_AT))
      for kind, more in (("new", {"definition": ""}), ("replace", {"definition": ""}), ("remove", {}), ("move", {"to": "1"}))
      for scope in ("live", "other", None, True)),
    *((f"draft.missing_{name}", "SetupRuleDraftRequest",
       {key: value for key, value in _DRAFT.items() if key != name}, False) for name in _DRAFT),
    *((f"draft.{index}", "SetupRuleDraftRequest", {**request, **change}, False)
      for index, (request, change) in enumerate((
          (_DRAFT, {"operation_id": "01"}), (_DRAFT, {"kind": "other"}), (_DRAFT, {"to": "0"}), (_DRAFT, {"kind": "remove"}),
          (_DRAFT, {"kind": "move", "to": "1"}), (_AT, {"kind": "move"}), (_AT, {"kind": "remove", "to": "0"}),
          (_DRAFT, {"index": 0}), (_DRAFT, {"index": "00"}), (_DRAFT, {"index": "4097"}), (_DRAFT, {"bits": "0"}),
          (_DRAFT, {"configuration_ref": "5"}), (_DRAFT, {"configuration_ref": "5A"}),
          (_DRAFT, {"configuration_ref": "ff" * 257}), (_DRAFT, {"definition": _DEFINITION})))),
    ("draft_rule.example", "SetupRuleDraftDefinition", _DEFINITION, True),
    *((f"draft_rule.{index}", "SetupRuleDraftDefinition", {**_DEFINITION, **change}, False) for index, change in enumerate((
        {"version_ref": "31"}, {"priority": 0}, {"rule_ref": "sub"}, {"note": ""}, {"actions": [_ACTION]}))),
    *((f"{request}_delta.{name}", "SetupRuleDraftDefinition",
       {**rule, "actions": [{**rule["actions"][0], "delta": delta}]}, valid)
      for request, rule in (("draft", _DEFINITION), ("save", json.loads(_KEEP["definition"])))
      for name, delta, valid in _deltas(rule)),
    ("rules.missing_target_ref", "SetupRules", {**_RULES, "definitions": [{**_RULE, "actions": [
        {**_ACTION, "delta": {"unit": "micro_points", "fixed": "-0.40e+1"}}]}]}, False),
    ("draft_result.accepted", "SetupRuleDraftResult", _DRAFTED, True),
    ("draft_result.removed", "SetupRuleDraftResult", {**_DRAFTED, "version_ref": None}, True),
    ("draft_result.refused", "SetupRuleDraftResult", _NOT_DRAFTED, True),
    ("draft_result.exclusion", "SetupRuleDraftResult",
     {**_NOT_DRAFTED, "code": "invalid_value", "place": "rules.definitions[0].excluded_rule_refs[2]",
      "detail": "rules.definitions[4095] does not rank lower"}, True),
    *((f"draft_result.{index}", "SetupRuleDraftResult", {**result, **change}, False)
      for index, (result, change) in enumerate((
          (_NOT_DRAFTED, {"totals": _TOTALS}), (_NOT_DRAFTED, {"trial": _TRY}), (_NOT_DRAFTED, {"code": "conflict"}),
          (_NOT_DRAFTED, {"place": "rules.definitions[0].Pasted key"}), (_NOT_DRAFTED, {"place": ""}),
          (_NOT_DRAFTED, {"detail": "other"}), (_DRAFTED, {"revision": 0}), (_DRAFTED, {"trial": None}),
          (_DRAFTED, {"detail": None})))),
    *((f"save.{kind}", "SetupRuleSaveRequest", {**_KEEP_AT, "kind": kind, **more}, True) for kind, more in (
        ("new", {"definition": ""}), ("replace", {"definition": _KEEP["definition"]}), ("remove", {}), ("move", {"to": "4096"}))),
    ("save.largest", "SetupRuleSaveRequest", {**_KEEP, "operation_id": "ff" * 256, "expected_revision": _MAXIMUM}, True),
    *((f"save.missing_{name}", "SetupRuleSaveRequest",
       {key: value for key, value in _KEEP.items() if key != name}, False) for name in _KEEP),
    *((f"save.{index}", "SetupRuleSaveRequest", {**request, **change}, False)
      for index, (request, change) in enumerate((
          (_KEEP, {"bits": "100"}), (_KEEP, {"to": "0"}), (_KEEP, {"kind": "remove"}), (_KEEP_AT, {"kind": "move"}),
          *((_KEEP, {"operation_id": value}) for value in ("", "0", "0A", "ff" * 257)),
          *((_KEEP, {"expected_revision": value}) for value in (0, "01", "-1", "9223372036854775808"))))),
    ("saved.changed", "SetupRuleSaveResult", _KEPT, True),
    ("saved.removed", "SetupRuleSaveResult", {**_KEPT, "version_ref": None}, True),
    ("saved.refused", "SetupRuleSaveResult", _NOT_DRAFTED, True),
    *((f"saved.{index}", "SetupRuleSaveResult", {**result, **change}, False) for index, (result, change) in enumerate((
        (_KEPT, {"revision": "0"}), (_KEPT, {"trial": _TRY}), (_NOT_DRAFTED, {"revision": "1"}),
        (_NOT_DRAFTED, {"trial": _TRY})))),
    ("goals.none", "SetupMilestones", {**_GOALS, "targets": []}, True),
    ("goals.largest", "SetupMilestones", {**_GOALS, "revision": _MAXIMUM, "editable": False, "targets": [
        {"milestone_ref": "ff" * 256, "target_micro_points": _MAXIMUM, "name": "n" * 160}] * 64}, True),
    *((f"goals.{index}", "SetupMilestones", {**_GOALS, **change}, False) for index, change in enumerate((
        {"configuration_ref": ""}, {"revision": 0}, {"editable": None}, {"track_ref": "7"}, {"targets": None},
        {"targets": [_GOAL] * 65}, {"score_micro_points": "0"}, *({"targets": [{**_GOAL, **wrong}]} for wrong in (
            {"milestone_ref": "ff" * 257}, {"target_micro_points": "0"}, {"target_micro_points": 1}, {"name": ""},
            {"name": "n" * 161}, {"name": "a\u2028"}, {"reached_utc_ms": None}))))),
    *((f"goals.missing_{name}", "SetupMilestones",
       {key: value for key, value in _GOALS.items() if key != name}, False) for name in _GOALS),
    *((f"goals.target_missing_{name}", "SetupMilestones", {**_GOALS, "targets": [
        {key: value for key, value in _GOAL.items() if key != name}]}, False) for name in _GOAL),
    ("goal_save.remove", "SetupMilestoneSaveRequest", _UNSET, True),
    ("goal_save.largest", "SetupMilestoneSaveRequest",
     {**_SET, "operation_id": "ff" * 256, "configuration_ref": "ff" * 256, "expected_revision": _MAXIMUM,
      "milestone_ref": "ff" * 256, "target_micro_points": _MAXIMUM, "name": ""}, True),
    *((f"goal_save.missing_{name}", "SetupMilestoneSaveRequest",
       {key: value for key, value in _SET.items() if key != name}, False) for name in _SET),
    *((f"goal_save.{index}", "SetupMilestoneSaveRequest", {**request, **change}, False)
      for index, (request, change) in enumerate((
          (_SET, {"kind": "remove"}), (_UNSET, {"name": None}), (_UNSET, {"target_micro_points": "1"}), (_SET, {"kind": "new"}),
          (_SET, {"index": "0"}), (_SET, {"target_micro_points": "0"}), (_SET, {"target_micro_points": 1}),
          (_SET, {"name": 1}), (_SET, {"name": "n" * 513}), (_SET, {"milestone_ref": "6D"}), (_SET, {"operation_id": ""}),
          (_SET, {"configuration_ref": "ff" * 257}), (_SET, {"expected_revision": "01"})))),
    ("goal_saved.changed", "SetupMilestoneSaveResult", _GOAL_SAVED, True),
    ("goal_saved.refused", "SetupMilestoneSaveResult", _GOAL_REFUSED, True),
    ("goal_saved.full", "SetupMilestoneSaveResult", {**_GOAL_REFUSED, "code": "resource_limit", "place": "milestones"}, True),
    *((f"goal_saved.{index}", "SetupMilestoneSaveResult", {**result, **change}, False) for index, (result, change) in enumerate((
        (_GOAL_SAVED, {"revision": "0"}), (_GOAL_SAVED, {"version_ref": None}), (_GOAL_REFUSED, {"detail": None}),
        (_GOAL_REFUSED, {"place": "milestones"}), (_GOAL_REFUSED, {"code": "resource_limit"})))),
    ("backup.unseen", "BackupStatus", _UNSEEN, True),
    *((f"backup.valid_{index}", "BackupStatus", {**_BACKUP, **change}, True) for index, change in enumerate((
        {}, {"last_complete": "none", "last_failure": "none"}, {"last_check": "unknown"},
        *({"public_key": state} for state in ("missing", "unreadable", "invalid")),
        *({"last_failure": {**_FAILED, "reason": reason}} for reason in ("incomplete", "pending")),
        *({"last_check": {**_CHECKED, "result": result}} for result in (
            "incomplete", "failed", "start_failed", "crashed", "timed_out"))))),
    *((f"backup.{index}", "BackupStatus", {**_BACKUP, **change}, False) for index, change in enumerate((
        {"path": "p"}, {"public_key": "unknown"}, {"public_key": "usable"}, {"running": "unknown"}, {"observed_at": "none"},
        {"next_due": "none"}, {"last_check": "none"}, {"last_failure": {**_FAILED, "reason": "crashed"}},
        {"last_failure": {**_FAILED, "id": "1"}}, {"last_check": {**_CHECKED, "result": "stopped"}},
        {"last_check": {**_CHECKED, "output": ""}},
        *({name: wrong} for name in ("observed_at", "last_complete", "next_due") for wrong in _NO_TIME),
        *({name: {**value, "utc": wrong}} for name, value in (("last_failure", _FAILED), ("last_check", _CHECKED))
          for wrong in (*_NO_TIME, "unknown", "none"))))),
    *((f"backup.missing_{name}", "BackupStatus",
       {key: value for key, value in _BACKUP.items() if key != name}, False) for name in _BACKUP),
    *((f"backup.{name}_missing_{part}", "BackupStatus", {**_BACKUP, name: {
        key: value for key, value in _BACKUP[name].items() if key != part}}, False)
      for name in ("last_failure", "last_check") for part in _BACKUP[name]),
    ("backup.settings", "BackupStatus", {**_BACKUP, "interval_hours": "24"}, False),
    *((f"schedule.valid_{target}_{index}", target, {**value, **change}, True)
      for target, value in (("BackupSettings", _SCHEDULE), ("BackupSettingsSave", _RESCHEDULE))
      for index, change in enumerate((
          {}, *({"interval_hours": hours} for hours in ("1", "9", "10", "999", "1000", "7999", "8699", "8759", "8760")),
          *({"keep": keep} for keep in ("1", "9", "10", "99", "100", "299", "359", "365"))))),
    ("schedule.newest", "BackupSettings", {**_SCHEDULE, "revision": _MAXIMUM}, True),
    ("schedule.largest_save", "BackupSettingsSave",
     {**_RESCHEDULE, "operation_id": "ff" * 256, "expected_revision": _MAXIMUM}, True),
    *((f"schedule.saved_{value}", "BackupSettingsSaved", {"revision": value}, True) for value in ("1", _MAXIMUM)),
    *((f"schedule.{target}_{index}", target, {**value, name: wrong}, False)
      for target, value, own in (
          ("BackupSettings", _SCHEDULE, (*_NO_SCHEDULE, *(("revision", wrong) for wrong in _NO_REVISION))),
          ("BackupSettingsSave", _RESCHEDULE, (
              *_NO_SCHEDULE, *(("expected_revision", wrong) for wrong in _NO_REVISION),
              *(("operation_id", wrong) for wrong in ("", "0", "0A", "0g", "ff" * 257, 10, None)))),
          ("BackupSettingsSaved", {"revision": "1"}, (("revision", wrong) for wrong in (*_NO_REVISION, "0"))))
      for index, (name, wrong) in enumerate((*own, ("folder", "f"), ("destination", "f"), ("public_key", "present")))),
    *((f"schedule.{target}_missing_{name}", target, {key: item for key, item in value.items() if key != name}, False)
      for target, value in (("BackupSettings", _SCHEDULE), ("BackupSettingsSave", _RESCHEDULE),
                            ("BackupSettingsSaved", {"revision": "1"})) for name in value),
    *((f"manual.valid_{name}", "BackupNow", {name: _WISH}, True) for name in ("operation_id", "check_id")),
    *((f"manual.{index}", "BackupNow", value, False) for index, value in enumerate((
        {}, {"operation_id": _WISH, "check_id": _WISH}, {"operationId": _WISH}, _WISH,
        *({name: _WISH, extra: "f"} for name in ("operation_id", "check_id") for extra in ("folder", "kind", "keep")),
        *({name: wrong} for name in ("operation_id", "check_id") for wrong in _NO_WISH)))),
    *((f"manual.{state}", "BackupNowResult", {"state": state}, True)
      for state in ("running", "complete", "incomplete", "failed", "unknown")),
    *((f"manual.result_{index}", "BackupNowResult", value, False) for index, value in enumerate((
        {}, "running", {"state": "busy"}, {"state": "Running"}, {"state": None},
        *({"state": "running", name: _WISH} for name in ("operation_id", "check_id", "id"))))),
    ("restore.before_start", "RestoreReview", _RESTORED, True),
    *((f"restore.valid_{index}", "RestoreReview", {**_RESTORED, "timer": {**_SAVED_TIMER, **change}}, True)
      for index, change in enumerate((
          {}, {"lifecycle": "finished", "phase": "grace", "main_ms": "0", "grace_ms": "0"},
          {"awaiting_confirmation": True}, {"main_ms": _MAXIMUM, "saved_utc_ms": "-1"}, {"pause_reasons": []},
          {"pause_reasons": _PAUSES}, {"hard_end_utc_ms": "1000", "hard_end_reached": True}))),
    ("restore.continued", "RestoreReview", {**_RESTORED, "state": "continued"}, True),
    *((f"restore.{index}", "RestoreReview", {**_RESTORED, name: wrong}, False) for index, (name, wrong) in enumerate((
        ("state", "ready"), ("state", None), ("restored_utc_ms", 2000), ("restored_utc_ms", None), ("restore_ref", "72"),
        ("timer", {}), ("timer", "null"), *(("revision", wrong) for wrong in _NO_DIGEST)))),
    *((f"restore.timer_{index}", "RestoreReview", {**_RESTORED, "timer": {**_SAVED_TIMER, name: wrong}}, False)
      for index, (name, wrong) in enumerate((
          ("lifecycle", "ready"), ("phase", None), ("main_ms", "-1"), ("grace_ms", 120000), ("awaiting_confirmation", None),
          ("pause_reasons", ["manual", "manual"]), ("pause_reasons", ["other"]), ("pause_reasons", None),
          ("saved_utc_ms", None), ("hard_end_utc_ms", 1000), ("hard_end_reached", None), ("observed_utc_ms", "1000")))),
    *((f"restore.missing_{name}", "RestoreReview",
       {key: value for key, value in _RESTORED.items() if key != name}, False) for name in _RESTORED),
    *((f"restore.timer_missing_{name}", "RestoreReview", {**_RESTORED, "timer": {
        key: value for key, value in _SAVED_TIMER.items() if key != name}}, False) for name in _SAVED_TIMER),
    ("restore.continue", "RestoreContinue", {"expected_revision": "0f" * 32}, True),
    *((f"restore.continue_{index}", "RestoreContinue", value, False) for index, value in enumerate((
        {}, "0f" * 32, {"revision": "0f" * 32}, {"expected_revision": "0f" * 32, "operation_id": "01"},
        *({"expected_revision": wrong} for wrong in _NO_DIGEST)))),
    ("restore.success", "RestoreContinued", {"state": "continued"}, True),
    *((f"restore.success_{index}", "RestoreContinued", value, False) for index, value in enumerate((
        {}, "continued", {"state": "waiting"}, {"state": None}, {"state": "continued", "revision": "0f" * 32}))),
    ("rule.smallest", "SetupRule", _RULE, True),
    ("rule.full", "SetupRule",
     {**_RULE, "enabled": True, "priority": "-9223372036854775808", "exclusive_group_ref": "67",
      "excluded_rule_refs": ["72", "00ff"], "common_condition": [{"flag": _COMPARED["flag"]}],
      "triggers": [_TRIGGER, {"kind": "named_event", "condition": [{"actor": _ACTOR}]}],
      "actions": [_ACTION, {**_ACTION, "delta": {**_DELTA, "unit": "milliseconds"}}]}, True),
    *((f"rule.{name}_{index}", "SetupRule", {**_RULE, name: value}, False) for index, (name, value) in enumerate((
        ("rule_ref", ""), ("rule_ref", "sub"), ("version_ref", None), ("name", ""), ("description", None),
        ("enabled", "true"), ("priority", 0), ("priority", "9223372036854775808"),
        ("exclusive_group_ref", ""), ("excluded_rule_refs", ["other"]), ("common_condition", None),
        ("triggers", []), ("triggers", [{"kind": "cheer"}]), ("triggers", [{**_TRIGGER, "kind": "other"}]),
        ("triggers", [{**_TRIGGER, "name": "n"}]), ("actions", [{**_ACTION, "chat": {}}]),
        ("actions", [{"action_ref": "61", "version_ref": "31"}]),
        ("actions", [{**_ACTION, "delta": {**_DELTA, "unit": "whole_count"}}]),
        ("actions", [{**_ACTION, "delta": {**_DELTA, "target_ref": "main"}}]),
        ("actions", [{**_ACTION, "delta": {**_DELTA, "fixed": 60000}}])))),
    *((f"rule.missing_{name}", "SetupRule",
       {key: value for key, value in _RULE.items() if key != name}, False) for name in _RULE),
    ("rule.extra", "SetupRule", {**_RULE, "rule": ""}, False),
    *((f"node.{name}", "SetupRuleNode", {name: value}, True) for name, value in (
        ("all", ["1", "4095"]), ("any", ["2"]), ("not", "1"), *_COMPARED.items())),
    *((f"node.{name}_{index}", "SetupRuleNode", {name: value}, False) for index, (name, value) in enumerate((
        ("all", []), ("any", [1]), ("not", "0"), ("not", "4096"), ("not", ["1"]), ("other", "1"),
        ("text", {**_COMPARED["text"], "op": "less"}), ("text", {**_COMPARED["text"], "field": "bits"}),
        ("count", {**_COMPARED["count"], "value": "-1"}), ("count", {**_COMPARED["count"], "value": 1}),
        ("integer", {**_COMPARED["integer"], "value": "9223372036854775808"}),
        ("flag", {**_COMPARED["flag"], "value": "false"}), ("money", {**_COMPARED["money"], "amount": "1,5"}),
        ("money", {**_COMPARED["money"], "currency": ""}), ("actor", {**_ACTOR, "actor_id": ""}),
        ("payment_evidence", {"value": "unknown", "op": "equal"}),
        ("timer_lifecycle", {"value": "Ready", "op": "equal"}),
        ("countdown_phase", {"value": "main", "op": "less"}),
        ("timer_transition", {"value": "main_expired"})))),
    *((f"node.{name}_extra", "SetupRuleNode", {name: {**value, "extra": ""}}, False)
      for name, value in _COMPARED.items()),
    ("node.empty", "SetupRuleNode", {}, False),
    ("node.two", "SetupRuleNode", {"not": "1", "all": ["1"]}, False),
    ("rule_reference.byte", "SetupRuleReference", "00", True),
    ("rule_reference.longest", "SetupRuleReference", "ff" * 4096, True),
    ("rule_reference.over", "SetupRuleReference", "ff" * 4097, False),
    ("rule_reference.odd", "SetupRuleReference", "0", False),
    ("rule_reference.uppercase", "SetupRuleReference", "FF", False),
    ("rule_reference.empty", "SetupRuleReference", "", False),
    *((f"rule_decimal.{value}", "SetupRuleDecimal", value, True)
      for value in ("0", "-0", "-0.4", "1.50", "9007199254740993", "1.2e+00")),
    *((f"rule_decimal.not_{value}", "SetupRuleDecimal", value, False)
      for value in ("", "+1", "01", ".5", "1.", "1e", " 1", "1\n", 1)),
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
) + (
    # Timer editorial family (http-api-timer-commands-v1, binding
    # timer-editorial-commands-api-v1 unchanged).
    ("timer_ref.one_byte", "TimerReference", "00", True),
    ("timer_ref.maximum_bytes", "TimerReference", "ab" * 256, True),
    ("timer_ref.too_many_bytes", "TimerReference", "ab" * 257, False),
    ("timer_ref.empty", "TimerReference", "", False),
    ("timer_ref.odd_hex", "TimerReference", "abc", False),
    ("timer_ref.uppercase", "TimerReference", "AB", False),
    ("reason.present_empty", "TimerReason", "", True),
    ("reason.maximum_bytes", "TimerReason", "00" * 256, True),
    ("reason.too_many_bytes", "TimerReason", "00" * 257, False),
    ("reason.plain_text", "TimerReason", "late donation", False),
    ("nonneg_ms.zero", "TimerNonnegativeMilliseconds", "0", True),
    ("nonneg_ms.maximum", "TimerNonnegativeMilliseconds", "9223372036854775807", True),
    ("nonneg_ms.negative", "TimerNonnegativeMilliseconds", "-1", False),
    ("nonneg_ms.above_maximum", "TimerNonnegativeMilliseconds", "9223372036854775808", False),
    ("nonneg_ms.numeric_type", "TimerNonnegativeMilliseconds", 5, False),
    ("signed_ms.minimum", "TimerSignedMilliseconds", "-9223372036854775808", True),
    ("signed_ms.maximum", "TimerSignedMilliseconds", "9223372036854775807", True),
    ("signed_ms.below_minimum", "TimerSignedMilliseconds", "-9223372036854775809", False),
    ("signed_ms.negative_zero", "TimerSignedMilliseconds", "-0", False),
    ("signed_ms.leading_zero", "TimerSignedMilliseconds", "08", False),
    ("command.minimal_delta", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "expected_revision": "72",
      "payload": {"kind": "signed_delta", "requested_ms": "0"}}, True),
    ("command.with_empty_reason", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "expected_revision": "72", "reason": "",
      "payload": {"kind": "first_start_deadline_check"}}, True),
    ("command.client_actor", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "expected_revision": "72", "actor": "61",
      "payload": {"kind": "first_start_deadline_check"}}, False),
    ("command.missing_revision", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "payload": {"kind": "first_start_deadline_check"}}, False),
    ("command.unknown_kind", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "expected_revision": "72", "payload": {"kind": "start"}}, False),
    ("command.null_reason", "TimerEditorialCommandRequest",
     {"operation_id": "6f", "expected_revision": "72", "reason": None,
      "payload": {"kind": "first_start_deadline_check"}}, False),
    ("delta.positive_no_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "8"}, True),
    ("delta.negative_with_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "-40", "negative_policy": "require_review"}, True),
    ("delta.negative_without_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "-1"}, True),
    ("delta.positive_with_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "8", "negative_policy": "stop_at_zero"}, False),
    ("delta.zero_with_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "0", "negative_policy": "stop_at_zero"}, False),
    ("delta.unknown_policy", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": "-1", "negative_policy": "default"}, False),
    ("delta.numeric_amount", "TimerSignedDeltaPayload",
     {"kind": "signed_delta", "requested_ms": -1}, False),
    ("cap.finite_keep", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": "60", "choice": "keep"}, True),
    ("cap.remove", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": None}, True),
    ("cap.remove_abort", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": None, "choice": "abort"}, True),
    ("cap.remove_keep", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": None, "choice": "keep"}, False),
    ("cap.remove_with_preview", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": None,
      "warning_preview": {"revision": "72", "main_remaining_ms": "100",
                          "old_cap_ms": None, "proposed_cap_ms": "60"}}, False),
    ("cap.missing_cap_member", "TimerCapReplacementPayload",
     {"kind": "cap_replacement"}, False),
    ("cap.negative_cap", "TimerCapReplacementPayload",
     {"kind": "cap_replacement", "maximum_remaining_ms": "-1"}, False),
    ("preview.complete", "TimerCapWarningPreview",
     {"revision": "72", "main_remaining_ms": "100", "old_cap_ms": "120",
      "proposed_cap_ms": "60"}, True),
    ("preview.missing_old_cap", "TimerCapWarningPreview",
     {"revision": "72", "main_remaining_ms": "100", "proposed_cap_ms": "60"}, False),
    ("preview.empty_revision", "TimerCapWarningPreview",
     {"revision": "", "main_remaining_ms": "100", "old_cap_ms": None,
      "proposed_cap_ms": "60"}, False),
    ("deadline.disable", "TimerDeadlineReplacementPayload",
     {"kind": "deadline_replacement", "hard_end_utc_ms": None}, True),
    ("deadline.negative_utc", "TimerDeadlineReplacementPayload",
     {"kind": "deadline_replacement", "hard_end_utc_ms": "-9223372036854775808"}, True),
    ("deadline.missing_member", "TimerDeadlineReplacementPayload",
     {"kind": "deadline_replacement"}, False),
    ("deadline.wrong_kind", "TimerDeadlineReplacementPayload",
     {"kind": "cap_replacement", "hard_end_utc_ms": None}, False),
    ("start_check.exact", "TimerFirstStartDeadlineCheckPayload",
     {"kind": "first_start_deadline_check"}, True),
    ("start_check.extra_member", "TimerFirstStartDeadlineCheckPayload",
     {"kind": "first_start_deadline_check", "main_ms": "0"}, False),
    ("result.blocked", "TimerEditorialResult",
     {"disposition": "start_deadline_blocked", "prerequisite": "first_start_absolute_main",
      "adjustment": None, "warning": None}, True),
    ("result.refusal_disposition", "TimerEditorialResult",
     {"disposition": "revision_conflict", "prerequisite": "none",
      "adjustment": None, "warning": None}, False),
    ("result.access_disposition", "TimerEditorialResult",
     {"disposition": "access_denied", "prerequisite": "none",
      "adjustment": None, "warning": None}, False),
    ("result.missing_warning", "TimerEditorialResult",
     {"disposition": "aborted", "prerequisite": "none", "adjustment": None}, False),
    ("adjustment.cap_limited", "TimerEditorialAdjustment",
     {"requested_ms": "8", "main_adjustment_ms": "0", "debt_repaid_ms": "5",
      "debt_added_ms": "0", "cap_limited_ms": "3", "unapplied_ms": "0"}, True),
    ("adjustment.negative_debt_repaid", "TimerEditorialAdjustment",
     {"requested_ms": "8", "main_adjustment_ms": "0", "debt_repaid_ms": "-5",
      "debt_added_ms": "0", "cap_limited_ms": "3", "unapplied_ms": "0"}, False),
    ("adjustment.missing_component", "TimerEditorialAdjustment",
     {"requested_ms": "8", "main_adjustment_ms": "8", "debt_repaid_ms": "0",
      "debt_added_ms": "0", "cap_limited_ms": "0"}, False),
    ("warning.no_old_cap", "TimerCapWarning",
     {"main_remaining_ms": "100", "old_cap_ms": None, "proposed_cap_ms": "60",
      "reduction_ms": "40"}, True),
    ("warning.numeric_reduction", "TimerCapWarning",
     {"main_remaining_ms": "100", "old_cap_ms": None, "proposed_cap_ms": "60",
      "reduction_ms": 40}, False),
) + (
    # Milestone progress read family (http-api-milestone-progress-v1 section 6).
    ("milestone_ref.one_byte", "MilestoneReference", "00", True),
    ("milestone_ref.maximum_bytes", "MilestoneReference", "ab" * 256, True),
    ("milestone_ref.too_many_bytes", "MilestoneReference", "ab" * 257, False),
    ("milestone_ref.uppercase", "MilestoneReference", "AB", False),
    ("milestone_ref.odd_hex", "MilestoneReference", "abc", False),
    ("milestone_ref.empty", "MilestoneReference", "", False),
    ("micro_points.minimum", "MilestoneMicroPoints", "-9223372036854775808", True),
    ("micro_points.maximum", "MilestoneMicroPoints", "9223372036854775807", True),
    ("micro_points.below_minimum", "MilestoneMicroPoints", "-9223372036854775809", False),
    ("micro_points.negative_zero", "MilestoneMicroPoints", "-0", False),
    ("micro_points.numeric_type", "MilestoneMicroPoints", 5, False),
    ("distance.zero", "MilestoneDistance", "0", True),
    ("distance.maximum", "MilestoneDistance", "18446744073709551615", True),
    ("distance.above_maximum", "MilestoneDistance", "18446744073709551616", False),
    ("distance.negative", "MilestoneDistance", "-1", False),
    ("distance.leading_zero", "MilestoneDistance", "01", False),
    ("count.zero", "MilestoneCompletedCount", "0", True),
    ("count.maximum", "MilestoneCompletedCount", "64", True),
    ("count.above_maximum", "MilestoneCompletedCount", "65", False),
    ("count.leading_zero", "MilestoneCompletedCount", "01", False),
    ("count.numeric_type", "MilestoneCompletedCount", 1, False),
    ("entry.target", "MilestoneEntry", _MILESTONE, True),
    ("entry.extra_member", "MilestoneEntry", {**_MILESTONE, "name": "Example"}, False),
    ("entry.numeric_target", "MilestoneEntry",
     {"milestone_ref": "61", "target_micro_points": 1000000000}, False),
    ("interval.deficit_zero", "MilestoneInterval",
     {"earned_micro_points": "0", "span_micro_points": "1000000000"}, True),
    ("interval.zero_span", "MilestoneInterval",
     {"earned_micro_points": "0", "span_micro_points": "0"}, False),
    ("interval.missing_span", "MilestoneInterval", {"earned_micro_points": "0"}, False),
    ("progress.between", "MilestoneProgress", _PROGRESS, True),
    ("progress.sixty_four_entries", "MilestoneProgress",
     {**_PROGRESS, "milestones": [_MILESTONE] * 64}, True),
    ("progress.sixty_five_entries", "MilestoneProgress",
     {**_PROGRESS, "milestones": [_MILESTONE] * 65}, False),
    ("progress.missing_interval", "MilestoneProgress",
     {key: value for key, value in _PROGRESS.items() if key != "interval"}, False),
    ("progress.extra_member", "MilestoneProgress", {**_PROGRESS, "percent": "50"}, False),
    ("progress.numeric_count", "MilestoneProgress", {**_PROGRESS, "completed_count": 1},
     False),
    ("progress.name_and_time", "MilestoneProgress", _DETAILS, False),
    ("progress.next_name", "MilestoneProgress", _LABEL, False),
) + (
    # Milestone details (section 2.1) and the overlay progress label (overlay reads section 1).
    ("detail_entry.named", "MilestoneDetailEntry", _NAMED, True),
    ("detail_entry.nulls", "MilestoneDetailEntry",
     {**_NAMED, "name": None, "reached_utc_ms": None}, True),
    ("detail_entry.epoch", "MilestoneDetailEntry", {**_NAMED, "reached_utc_ms": "0"}, True),
    ("detail_entry.missing_name", "MilestoneDetailEntry",
     {**_MILESTONE, "reached_utc_ms": "1100"}, False),
    ("detail_entry.missing_time", "MilestoneDetailEntry", {**_MILESTONE, "name": "Example"}, False),
    ("detail_entry.empty_name", "MilestoneDetailEntry", {**_NAMED, "name": ""}, False),
    ("detail_entry.line_break", "MilestoneDetailEntry", {**_NAMED, "name": "a\nb"}, False),
    ("detail_entry.name_161", "MilestoneDetailEntry", {**_NAMED, "name": "a" * 161}, False),
    ("detail_entry.numeric_time", "MilestoneDetailEntry", {**_NAMED, "reached_utc_ms": 1100}, False),
    ("detail_entry.extra_member", "MilestoneDetailEntry", {**_NAMED, "note": "x"}, False),
    ("details.between", "MilestoneDetails", _DETAILS, True),
    ("details.sixty_four_entries", "MilestoneDetails",
     {**_DETAILS, "milestones": [_NAMED] * 64}, True),
    ("details.sixty_five_entries", "MilestoneDetails",
     {**_DETAILS, "milestones": [_NAMED] * 65}, False),
    ("details.old_entries", "MilestoneDetails", _PROGRESS, False),
    ("details.next_name", "MilestoneDetails", {**_DETAILS, "next_name": "Example"}, False),
    ("label.named", "OverlayProgressLabel", _LABEL, True),
    ("label.unnamed", "OverlayProgressLabel", {**_LABEL, "next_name": None}, True),
    ("label.missing_next_name", "OverlayProgressLabel", _PROGRESS, False),
    ("label.numeric_next_name", "OverlayProgressLabel", {**_LABEL, "next_name": 1}, False),
    ("label.detail_entries", "OverlayProgressLabel",
     {**_DETAILS, "next_name": "Example"}, False),
    ("label.sixty_five_entries", "OverlayProgressLabel",
     {**_LABEL, "milestones": [_MILESTONE] * 65}, False),
) + (
    # Timer lifecycle family (http-api-timer-lifecycle-v1 sections 2-4 and 7).
    ("reason.manual", "TimerLifecyclePauseReason", "manual", True),
    ("reason.stream_status_unknown", "TimerLifecyclePauseReason", "stream_status_unknown",
     True),
    ("reason.uppercase", "TimerLifecyclePauseReason", "Manual", False),
    ("reason.unknown", "TimerLifecyclePauseReason", "client_disconnect", False),
    ("lifecycle.ready", "TimerLifecycleState", _READY, True),
    ("lifecycle.paused", "TimerLifecycleState", _PAUSED, True),
    ("lifecycle.finished", "TimerLifecycleState",
     {**_PAUSED, "lifecycle": "finished", "phase": "grace", "main_ms": "0",
      "grace_ms": "0", "pause_reasons": [], "observed_utc_ms": "3721000"}, True),
    ("lifecycle.all_reasons", "TimerLifecycleState",
     {**_PAUSED, "pause_reasons": ["manual", "schedule", "stream_offline",
                                   "designated_client_disconnected", "recovery_review",
                                   "stream_status_unknown"]}, True),
    ("lifecycle.ready_with_main", "TimerLifecycleState", {**_READY, "main_ms": "0"}, False),
    ("lifecycle.ready_with_phase", "TimerLifecycleState", {**_READY, "phase": "main"},
     False),
    ("lifecycle.ready_with_observation", "TimerLifecycleState",
     {**_READY, "observed_utc_ms": "1000"}, False),
    ("lifecycle.ready_with_reason", "TimerLifecycleState",
     {**_READY, "pause_reasons": ["manual"]}, False),
    ("lifecycle.ready_awaiting", "TimerLifecycleState",
     {**_READY, "awaiting_confirmation": True}, False),
    ("lifecycle.active_null_main", "TimerLifecycleState", {**_PAUSED, "main_ms": None},
     False),
    ("lifecycle.active_null_phase", "TimerLifecycleState", {**_PAUSED, "phase": None},
     False),
    ("lifecycle.active_null_observation", "TimerLifecycleState",
     {**_PAUSED, "observed_utc_ms": None}, False),
    ("lifecycle.repeated_reason", "TimerLifecycleState",
     {**_PAUSED, "pause_reasons": ["manual", "manual"]}, False),
    ("lifecycle.unknown_reason", "TimerLifecycleState",
     {**_PAUSED, "pause_reasons": ["review"]}, False),
    ("lifecycle.paused_is_not_lifecycle", "TimerLifecycleState",
     {**_PAUSED, "lifecycle": "paused"}, False),
    ("lifecycle.negative_main", "TimerLifecycleState", {**_PAUSED, "main_ms": "-1"}, False),
    ("lifecycle.numeric_main", "TimerLifecycleState", {**_PAUSED, "main_ms": 3598000},
     False),
    ("lifecycle.extra_member", "TimerLifecycleState", {**_PAUSED, "revision": "01"}, False),
    ("lifecycle.missing_reasons", "TimerLifecycleState",
     {key: value for key, value in _PAUSED.items() if key != "pause_reasons"}, False),
    # The read before a signed correction (http-api-timer-commands-v1 section 1).
    ("adjustable.ready", "TimerAdjustmentState", {"timer": _READY, "revision": "00" * 33}, True),
    ("adjustable.paused", "TimerAdjustmentState", _ADJUSTABLE, True),
    ("adjustable.missing_timer", "TimerAdjustmentState", {"revision": "00" * 33}, False),
    ("adjustable.missing_revision", "TimerAdjustmentState", {"timer": _READY}, False),
    ("adjustable.extra_member", "TimerAdjustmentState", {**_ADJUSTABLE, "debt_ms": "0"}, False),
    ("adjustable.invalid_timer", "TimerAdjustmentState",
     {**_ADJUSTABLE, "timer": {**_PAUSED, "main_ms": None}}, False),
    ("adjustable.uppercase", "TimerAdjustmentState", {**_ADJUSTABLE, "revision": "0A" * 33}, False),
    ("adjustable.short", "TimerAdjustmentState", {**_ADJUSTABLE, "revision": "0a" * 32}, False),
    ("adjustable.long", "TimerAdjustmentState", {**_ADJUSTABLE, "revision": "0a" * 34}, False),
    ("adjustable.newline", "TimerAdjustmentState",
     {**_ADJUSTABLE, "revision": "0a" * 33 + "\n"}, False),
    # The same with the outstanding debt (http-api-timer-lifecycle-v1 section 2.1).
    ("owed.ready", "TimerDebtState", {**_OWED, "timer": _READY, "time_debt_ms": "0"}, True),
    ("owed.paused", "TimerDebtState", _OWED, True),
    ("owed.finished", "TimerDebtState",
     {**_OWED, "time_debt_ms": _MAXIMUM,
      "timer": {**_PAUSED, "lifecycle": "finished", "main_ms": "0", "grace_ms": "0",
                "pause_reasons": []}}, True),
    ("owed.ready_with_debt", "TimerDebtState", {**_OWED, "timer": _READY, "time_debt_ms": "1"}, False),
    *((f"owed.missing_{name}", "TimerDebtState",
       {key: value for key, value in _OWED.items() if key != name}, False) for name in _OWED),
    ("owed.extra_member", "TimerDebtState", {**_OWED, "debt_ms": "0"}, False),
    ("owed.invalid_timer", "TimerDebtState",
     {**_OWED, "timer": {**_PAUSED, "main_ms": None}}, False),
    ("owed.invalid_revision", "TimerDebtState", {**_OWED, "revision": "0a" * 32}, False),
    *((f"owed.debt_{name}", "TimerDebtState", {**_OWED, "time_debt_ms": value}, False)
      for name, value in (("null", None), ("number", 33), ("negative", "-1"), ("zero_first", "01"),
                          ("newline", "33\n"), ("too_large", "9223372036854775808"))),
    ("adjustable.with_debt", "TimerAdjustmentState", _OWED, False),
    ("lifecycle.with_debt", "TimerLifecycleState", {**_PAUSED, "time_debt_ms": "33"}, False),
    ("start.one_byte", "TimerStartRequest", {"operation_id": "01"}, True),
    ("start.maximum_bytes", "TimerStartRequest", {"operation_id": "ab" * 256}, True),
    ("start.too_many_bytes", "TimerStartRequest", {"operation_id": "ab" * 257}, False),
    ("start.uppercase", "TimerStartRequest", {"operation_id": "AB"}, False),
    ("start.odd_hex", "TimerStartRequest", {"operation_id": "0"}, False),
    ("start.empty", "TimerStartRequest", {"operation_id": ""}, False),
    ("start.missing_operation", "TimerStartRequest", {}, False),
    ("start.expected_revision", "TimerStartRequest",
     {"operation_id": "01", "expected_revision": "01"}, False),
    ("start.client_main", "TimerStartRequest",
     {"operation_id": "01", "main_ms": "3600000"}, False),
    ("pause.set", "TimerManualPauseRequest", {"operation_id": "02", "paused": True}, True),
    ("pause.clear", "TimerManualPauseRequest", {"operation_id": "02", "paused": False},
     True),
    ("pause.string_paused", "TimerManualPauseRequest",
     {"operation_id": "02", "paused": "true"}, False),
    ("pause.numeric_paused", "TimerManualPauseRequest",
     {"operation_id": "02", "paused": 1}, False),
    ("pause.missing_paused", "TimerManualPauseRequest", {"operation_id": "02"}, False),
    ("pause.missing_operation", "TimerManualPauseRequest", {"paused": True}, False),
    ("pause.expected_revision", "TimerManualPauseRequest",
     {"operation_id": "02", "paused": True, "expected_revision": "01"}, False),
    ("start_result.started", "TimerStartResult", {"disposition": "started"}, True),
    ("start_result.already_started", "TimerStartResult",
     {"disposition": "already_started"}, True),
    ("start_result.k4_disposition", "TimerStartResult",
     {"disposition": "start_deadline_blocked"}, False),
    ("start_result.conflict", "TimerStartResult", {"disposition": "revision_conflict"},
     False),
    ("start_result.extra_member", "TimerStartResult",
     {"disposition": "started", "revision": "01"}, False),
    ("pause_result.applied", "TimerManualPauseResult", {"disposition": "applied"}, True),
    ("pause_result.unchanged", "TimerManualPauseResult", {"disposition": "unchanged"}, True),
    ("pause_result.not_started", "TimerManualPauseResult", {"disposition": "not_started"},
     True),
    ("pause_result.k4_disposition", "TimerManualPauseResult", {"disposition": "accepted"},
     False),
    ("pause_result.missing_disposition", "TimerManualPauseResult", {}, False),
) + (
    # Owner setup family (http-api-owner-setup-v1 sections 2-3 and 7). The request schema
    # holds types, closed members and bounds only (974.1 Q3): V5, U1 and U3 refuse later.
    ("owner_setup.s01", "OwnerSetupRequest", _SETUP, True),
    ("owner_setup.upper_case_code", "OwnerSetupRequest",
     {**_SETUP, "setup_code": "0123456789ABCDEFGHJKMNPQRS"}, True),
    ("owner_setup.s12_short_code", "OwnerSetupRequest",
     {**_SETUP, "setup_code": "0123456789abcdefghjkmnpqr"}, True),
    ("owner_setup.s12_excluded_symbol", "OwnerSetupRequest",
     {**_SETUP, "setup_code": "0123456789abcdefghijkmnpqr"}, True),
    ("owner_setup.s13_seven_characters", "OwnerSetupRequest",
     {**_SETUP, "password": "\u00e9" * 7}, True),
    ("owner_setup.s14_short_username", "OwnerSetupRequest", {**_SETUP, "username": "ab"},
     True),
    ("owner_setup.empty_members", "OwnerSetupRequest",
     {"setup_code": "", "username": "", "password": ""}, True),
    ("owner_setup.maximum_code", "OwnerSetupRequest", {**_SETUP, "setup_code": "A" * 256},
     True),
    ("owner_setup.maximum_username", "OwnerSetupRequest", {**_SETUP, "username": "a" * 512},
     True),
    ("owner_setup.maximum_password", "OwnerSetupRequest", {**_SETUP, "password": "a" * 1024},
     True),
    ("owner_setup.maximum_multibyte_password", "OwnerSetupRequest",
     {**_SETUP, "password": "\u00e9" * 512}, True),
    ("owner_setup.code_too_long", "OwnerSetupRequest", {**_SETUP, "setup_code": "A" * 257},
     False),
    ("owner_setup.username_too_long", "OwnerSetupRequest",
     {**_SETUP, "username": "a" * 513}, False),
    ("owner_setup.password_too_long", "OwnerSetupRequest",
     {**_SETUP, "password": "a" * 1025}, False),
    ("owner_setup.s03_missing_password", "OwnerSetupRequest",
     {"setup_code": _SETUP["setup_code"], "username": "streamer"}, False),
    ("owner_setup.missing_code", "OwnerSetupRequest",
     {"username": "streamer", "password": "aaaaaaaa"}, False),
    ("owner_setup.missing_username", "OwnerSetupRequest",
     {"setup_code": _SETUP["setup_code"], "password": "aaaaaaaa"}, False),
    ("owner_setup.s03_trusted", "OwnerSetupRequest", {**_SETUP, "trusted": True}, False),
    ("owner_setup.role", "OwnerSetupRequest", {**_SETUP, "role": "owner"}, False),
    ("owner_setup.invitation", "OwnerSetupRequest", {**_SETUP, "invitation": "01"}, False),
    ("owner_setup.s05_numeric_code", "OwnerSetupRequest", {**_SETUP, "setup_code": 123},
     False),
    ("owner_setup.s05_null_username", "OwnerSetupRequest", {**_SETUP, "username": None},
     False),
    ("owner_setup.array_password", "OwnerSetupRequest", {**_SETUP, "password": ["a"] * 8},
     False),
    ("owner_setup.object_password", "OwnerSetupRequest",
     {**_SETUP, "password": {"value": "aaaaaaaa"}}, False),
    ("owner_setup.empty_object", "OwnerSetupRequest", {}, False),
    ("owner_setup.array_body", "OwnerSetupRequest", [_SETUP], False),
    ("owner_setup_result.eight_codes", "OwnerSetupResult", {"recovery_codes": _CODES}, True),
    ("owner_setup_result.alphabet_letters", "OwnerSetupResult",
     {"recovery_codes": [letter * 26 for letter in "ABCDEFGH"]}, True),
    ("owner_setup_result.mixed_symbols", "OwnerSetupResult",
     {"recovery_codes": ["0123456789ABCDEFGHJKMNPQRS", "TVWXYZ" + "0" * 20] + _CODES[2:]},
     True),
    ("owner_setup_result.s02_seven_codes", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7]}, False),
    ("owner_setup_result.s02_nine_codes", "OwnerSetupResult",
     {"recovery_codes": _CODES + ["8" * 26]}, False),
    ("owner_setup_result.s02_short_code", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["7" * 25]}, False),
    ("owner_setup_result.long_code", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["7" * 27]}, False),
    ("owner_setup_result.lower_case_code", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["h" * 26]}, False),
    ("owner_setup_result.excluded_i", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["I" * 26]}, False),
    ("owner_setup_result.excluded_l", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["L" * 26]}, False),
    ("owner_setup_result.excluded_o", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["O" * 26]}, False),
    ("owner_setup_result.excluded_u", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["U" * 26]}, False),
    ("owner_setup_result.separator", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + ["777777-7777777777777777777"]}, False),
    ("owner_setup_result.repeated_code", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + [_CODES[0]]}, False),
    ("owner_setup_result.numeric_code", "OwnerSetupResult",
     {"recovery_codes": _CODES[:7] + [7]}, False),
    ("owner_setup_result.extra_member", "OwnerSetupResult",
     {"recovery_codes": _CODES, "username": "streamer"}, False),
    ("owner_setup_result.session", "OwnerSetupResult",
     {"recovery_codes": _CODES, "session": "00"}, False),
    ("owner_setup_result.missing_codes", "OwnerSetupResult", {}, False),
) + (
    # http-api-login-v1 §§2–4. Shape precedes the directory, password check and
    # retention decision. The decoder also enforces byte limits (L13–L15).
    ("login.l01", "LoginRequest", _LOGIN, True),
    ("login.l02_wrong_password", "LoginRequest", {**_LOGIN, "password": "aaaaaaab"}, True),
    ("login.l03_unknown", "LoginRequest", {**_LOGIN, "username": "nobody"}, True),
    ("login.l06_short", "LoginRequest", {**_LOGIN, "username": "ab"}, True),
    ("login.l07_folded", "LoginRequest", {**_LOGIN, "username": "Streamer"}, True),
    ("login.l08_missing_password", "LoginRequest", {"username": "streamer"}, False),
    ("login.l08_missing_username", "LoginRequest", {"password": "aaaaaaaa"}, False),
    ("login.l08_empty", "LoginRequest", {}, False),
    ("login.array", "LoginRequest", [_LOGIN], False),
    ("login.l09_trusted", "LoginRequest", {**_LOGIN, "trusted": True}, False),
    ("login.x03_session_token", "LoginRequest", {**_LOGIN, "session_token": _TOKEN}, False),
    ("login.x03_token", "LoginRequest", {**_LOGIN, "token": _TOKEN}, False),
    ("login.l10_remember", "LoginRequest", {**_LOGIN, "remember": True}, True),
    ("login.l10_normal", "LoginRequest", {**_LOGIN, "remember": False}, True),
    ("login.l10_number", "LoginRequest", {**_LOGIN, "remember": 1}, False),
    ("login.l10_string", "LoginRequest", {**_LOGIN, "remember": "true"}, False),
    ("login.l10_null", "LoginRequest", {**_LOGIN, "remember": None}, False),
    ("login.l12_number", "LoginRequest", {**_LOGIN, "username": 123}, False),
    ("login.l12_null", "LoginRequest", {**_LOGIN, "password": None}, False),
    ("login.l12_array", "LoginRequest", {**_LOGIN, "password": []}, False),
    ("login.l13_maximum", "LoginRequest", {**_LOGIN, "password": "a" * 1024}, True),
    ("login.l13_multibyte", "LoginRequest", {**_LOGIN, "password": "\u00e9" * 512}, True),
    ("login.l14_over", "LoginRequest", {**_LOGIN, "password": "a" * 1025}, False),
    ("login.l14_over_bytes_only", "LoginRequest",
     {**_LOGIN, "password": "\u00e9" * 512 + "a"}, True),
    ("login.l15_maximum", "LoginRequest", {**_LOGIN, "username": "a" * 512}, True),
    ("login.l15_over", "LoginRequest", {**_LOGIN, "username": "a" * 513}, False),
    ("login.x08_empty_strings", "LoginRequest", {"username": "", "password": ""}, True),
    # Only the token is returned (973.3 Q8). Compare the entire 64-character
    # lowercase hex value, including the final character (session-transport §2).
    ("login_result.x01", "LoginResult", _LOGIN_RESULT, True),
    ("login_result.x01_password", "LoginResult",
     {**_LOGIN_RESULT, "password": "aaaaaaaa"}, False),
    ("login_result.x01_username", "LoginResult",
     {**_LOGIN_RESULT, "username": "streamer"}, False),
    ("login_result.x01_account", "LoginResult", {**_LOGIN_RESULT, "account_ref": "01"}, False),
    ("login_result.x01_session", "LoginResult", {**_LOGIN_RESULT, "session_ref": "02"}, False),
    ("login_result.x01_expiry", "LoginResult",
     {**_LOGIN_RESULT, "expires_utc_ms": "86400000"}, False),
    ("login_result.missing", "LoginResult", {}, False),
    ("login_result.bare", "LoginResult", _TOKEN, False),
    ("login_result.x02_letters", "LoginResult", {"session_token": "f" * 64}, True),
    ("login_result.x02_short", "LoginResult", {"session_token": "0" * 63}, False),
    ("login_result.x02_long", "LoginResult", {"session_token": "0" * 65}, False),
    ("login_result.x02_upper", "LoginResult", {"session_token": "F" * 64}, False),
    ("login_result.x02_non_hex", "LoginResult", {"session_token": "0" * 63 + "g"}, False),
    ("login_result.x02_newline", "LoginResult", {"session_token": _TOKEN + "\n"}, False),
    ("login_result.x02_scheme", "LoginResult", {"session_token": "Bearer " + _TOKEN}, False),
    ("login_result.x02_empty", "LoginResult", {"session_token": ""}, False),
    ("login_result.x02_number", "LoginResult", {"session_token": 0}, False),
    ("login_refused.x06_message", "NotAuthorizedFailure",
     {**_failure("not_authorized"), "message": "denied"}, False),
    ("login_refused.x06_username", "NotAuthorizedFailure",
     {**_failure("not_authorized"), "username": "streamer"}, False),
    ("login_refused.x06_password", "NotAuthorizedFailure",
     {**_failure("not_authorized"), "password": "aaaaaaaa"}, False),
    ("login_refused.x06_token", "NotAuthorizedFailure",
     {**_failure("not_authorized"), "session_token": _TOKEN}, False),
    # X07 binds the synthetic examples in the manifest, including login-refused.
    ("logout.o01", "LogoutRequest", {}, True),
    ("logout.o10_token", "LogoutRequest", {"session_token": _TOKEN}, False),
    ("logout.o10_array", "LogoutRequest", [], False),
    ("logout.x04_null", "LogoutRequest", None, False),
    ("logout.password", "LogoutRequest", {"password": "aaaaaaaa"}, False),
    ("logout_result.o01", "LogoutResult", {}, True),
    ("logout_result.x05_token", "LogoutResult", {"session_token": _TOKEN}, False),
    ("logout_result.x05_revoked", "LogoutResult", {"revoked": True}, False),
    ("logout_result.password", "LogoutResult", {"password": "aaaaaaaa"}, False),
    ("logout_result.null", "LogoutResult", None, False),
    # http-api-own-sessions-v1 §2. The reply to an end is LogoutResult above.
    ("own.list_first", "OwnSessionsRequest", {"after_session_ref": None}, True),
    ("own.list_missing", "OwnSessionsRequest", {}, False),
    ("own.end_null", "EndOwnSession", {"session_ref": None}, False),
    ("own.end_missing", "EndOwnSession", {}, False),
    ("own.end_ahead", "EndOwnSession", {"session_ref": "6831", "operation_id": "01"}, False),
    *((f"own.{kind}_account", component, {key: "6831", "account_ref": "42"}, False) for kind, component, key in (
        ("list", "OwnSessionsRequest", "after_session_ref"), ("end", "EndOwnSession", "session_ref"))),
    *((f"own.{kind}_{name}", component, {**base, key: value}, valid) for name, value, valid in _OWN_REFS
      for kind, component, base, key in (("list", "OwnSessionsRequest", {}, "after_session_ref"),
                                         ("end", "EndOwnSession", {}, "session_ref"),
                                         ("page_next", "OwnSessionPage", _OWN_PAGE, "next_after_session_ref"))),
    *((f"own.page_{name}", "OwnSessionPage", {**_OWN_PAGE, **change}, valid) for name, change, valid in (
        ("last", {}, True), ("empty_goes_on", {"sessions": [], "next_after_session_ref": "6831"}, True),
        ("64_rows", {"sessions": [{**_OWN, "session_ref": f"{n:02x}"} for n in range(64)]}, True),
        ("65_rows", {"sessions": [{**_OWN, "session_ref": f"{n:02x}"} for n in range(65)]}, False),
        ("number_time", {"observed_utc_ms": 0}, False), ("no_rows", {"sessions": None}, False),
        ("account", {"account_ref": "42"}, False), ("total", {"total": "1"}, False))),
    *((f"own.page_without_{key}", "OwnSessionPage", {k: v for k, v in _OWN_PAGE.items() if k != key}, False)
      for key in _OWN_PAGE),
    *((f"own.row_without_{key}", "OwnSessionPage",
       {**_OWN_PAGE, "sessions": [{k: v for k, v in _OWN.items() if k != key}]}, False) for key in _OWN),
    *((f"own.row_{name}", "OwnSessionPage", {**_OWN_PAGE, "sessions": [{**_OWN, **change}]}, False)
      for name, change in (("state", {"state": "active"}), ("token", {"session_token": _TOKEN}),
                           ("digest", {"digest": "00" * 32}), ("account", {"account_ref": "42"}),
                           ("revision", {"record_revision_ref": "72"}), ("number_time", {"expires_utc_ms": 1}),
                           ("padded_time", {"expires_utc_ms": "01"}), ("flag_text", {"is_requesting_session": "true"}),
                           ("upper_ref", {"session_ref": "6A"}))),
)
