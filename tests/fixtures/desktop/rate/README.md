# DESKTOP-009A Frankfurter fixtures

[The Qt tests](../../../qt/desktop_rate_tests.cpp) use a synthetic in-process
source. These shapes are assumptions pending #981. That contract must carry
the same values or the fixtures must change.

- Rates and amounts are exact text, including decimal rates such as `0.7500`
  and fractions such as `4/5`. The server supplies ages and intervals such
  as `2 days` and `12 h`, dates and timestamps such as `2026-06-06` and
  `2026-06-07T09:00Z`, and versions such as `revision 009`.
- Sync can be NeverSucceeded, Succeeded or Failed. Warnings can be Clear
  or Due. Authoritative quota can be NotPublished and fallback Disabled.
  Overrides can be Temporary or Pinned, amounts Converted or Unconverted,
  and totals Complete or Partial. All of these default to Unknown.
  Save outcomes are NotReported (default), Accepted, ValidationRejected,
  Forbidden and StaleConflict. A stale reply may omit the current draft.
- An inverse or cross pair may share the original pair's override reference.
  Absent `manualOverride` means the server named none for that entry.
  An absent list leaves the contents unknown. An empty list reports none.

#428 retains QML panels, live data and saves, provider selection, fallback
order, reference allowance, provider quota, warning threshold settings,
resolution of contributions waiting for missing rates and whether the panel
disables saving while pins conflict. Here the scripted server rejects the save.
