# DESKTOP-004A fixed fixture data

These synthetic JSON values cover A-#418 in plan-v3:619–623 for issue #1182.
#980 must carry the configuration and inspector field values or the fixture
must be revised. #985 carries Default, Bot and Broadcaster sender selections.
#990 carries guided-setup simulation and refers to #980 for the inspector shape.
The JSON keys and tuples are private to the Qt Test fake.

- The editor receives an ordered saved snapshot. Rule identities contain an
  ID, version, name and description. Triggers pair a tag with an event type
  and schema. Condition tuples distinguish All, Any and Not groups, typed
  Event and Context leaves, and Money leaves with an explicit comparison
  currency. Ranking tuples carry priority, optional group and tie order.
  Exclusion lists preserve order. Actions reference parameter triples
  (name, opaque type, value) and an optional sender choice. The independent
  action options include display labels for timer control and connector action.
  Execution limits are named supplied values. A base key reuses unchanged
  fixture fields for an edit, accepted snapshot or server-changed version.
- Custom events give ID, version, name, event type/schema, context references
  and chain root, parent, depth limit and count limit. The chain fields are
  display/edit text. Warnings carry a kind, subject, detail and optional winner.
- Each save request contains an operation ID, expected version and draft.
  Previews carry the scripted draft, group winners, exclusion winners and
  warnings. Each save gives an outcome, optional 403, detail, optional saved
  version and, for stale, the server-changed version and preview. An accepted
  snapshot is a separate observation.
- Simulation inputs give event ID/type/schema, captured context and an
  optional source actor. Replies carry ordered matches/winners, skipped
  rules with reason tags and explanations, warnings, modifier instance IDs
  and revisions, and separate requested and applied effects (ID, target,
  rule, action, version, value). Milestone outcomes carry a milestone and
  a supplied disposition. Messages carry text and sender selection.
  Generated events give ID, authored name, type/schema, parent and root.
  Limit diagnostics give kind, limit, observed value and explanatory text.
- Priorities, tie orders, thresholds, limits, effects and diagnostic values
  are supplied strings. Preserve padding, Unicode, signs, zeros and
  precision. Null means the corresponding optional value is absent.
