# DESKTOP-005A fixed fixture data

Issue #1181 covers plan-v3:805–812. These synthetic JSON records are private
to the in-process Qt Test fake. The models receive owned values. Future
contracts #980 (configuration and edits), #985 (chat command) and #159
(snapshots) must carry these values or the fixtures need revision.

## Snapshots

- Definitions give ID, version, name, target list key, input predicates,
  factor, duration in seconds, clock, activation source, triggers, triggering
  contribution choice, activation event, expiry event, post-finish enablement
  and reactivation. The three flags are independent. The chat source is
  display text only. Each target specifies a time, score or named counter,
  group, group and target operators, member priority and tie rank, then group
  priority and tie rank. Ranks are explicit even when priorities are equal.
- The current list uses a2 and b2. The Main sample captures earlier a1 and
  b1. Each instance gives ID, instance revision, captured definition key,
  remaining seconds (null when unknown), state and display visibility.
  Samples give server observation text, clock situation, ordered instance
  keys, optional history and optional credits. Hidden changes visibility alone. Expiry omits C.
  Pause, finish, downtime, recovery and expiry are scripted samples.
- Observations and previews preserve each pending gift's arrival instance ID and revision,
  definition version, requested time and calculation (target rule key, member terms,
  group factor, group terms and final factor). The client calculates nothing.
  Updated keeps the gift pending and adds a separate credit. The released map supplies
  all credits for resolved, including the held gift. Its pending list is empty.

## Commands

- Each request carries an operation ID and expected revision. Edit supplies
  the proposed definition. Update selections give instance ID, current
  instance revision and destination definition ID and version, in order.
  Only Set remaining supplies a duration. Keep remaining and Restart carry
  no duration. The examples are alternatives from the same Main observation.
- Preview pairs are definition keys for Edit and ordered instance key lists
  for updates. Each update preview includes its own duration choice. The
  changed pair belongs to the stale reply alone. Results give outcome,
  optional status, detail and, for stale, the new revision. A scripted 403
  is just rejected feedback. Only a new snapshot changes observed state.
- Every numeric display, including each factor, duration, preview amount
  and effect, is supplied text. Preserve signs, precision, zeros and spaces.
  The fake looks up named records without interpreting their values.
