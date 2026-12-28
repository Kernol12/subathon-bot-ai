# Twitch EventSub observer v1 (#1549)

Only the opt-in build writes these ASCII lines to the existing Qt info log.
Twitch events are credited when they arrive as in the normal build. The observer
changes no decision. **Committed means saved.** It establishes no credit.

    sbt-tw-observer v1 seq=N event=KIND KEY=CODE ...

Use one space between fields, in the order below. Alternatives use |. N starts at
1 and increases by one per line. Use seq order across threads even when log order
differs. Each Intake and every server restart begins a new sequence. C is the session
connection number (N in stored eventsub-N), A the arrival number starting at 1,
Z a count. All are unsigned decimal without padding. No other data is allowed.

    ready
    activation state=waiting|refused|admitted|committed|held|unknown reason=none|missing_identity|source_changed|authority|key|limits|storage mode=new|resumed|unknown
    open connection=C path=first|retry|handoff outcome=requested|opened|failed
    welcome connection=C kind=first|repeat|handoff outcome=accepted|refused id=present|missing|wrong_type|empty keepalive=present|missing|wrong_type|outside
    subscription connection=C type=T reply=202|401|other|no_reply|not_sent type_check=M version=M status=M session=M
    state connection=unknown|connecting|connected|disconnected enabled=yes|no gap=unknown|none|unrecoverable reason=none|closed|keepalive_expired|welcome_expired|protocol_error|revoked|token_ended|create_failed|restart code=D start=K end=K interval=none|open|closed dropped=Z
    arrival arrival=A connection=C type=T|unknown version=Y envelope=Y condition=Y broadcaster=Y message=present|missing|wrong_type same=A|none|unknown class=new_subscription|gift_recipient|gift_bundle|reported_resub|cheer|unknown|not_observable refusal=none|malformed|unsupported_type|unsupported_version|envelope_mismatch|missing_identity|source_binding_failure|missing_field|invalid_count|not_observable
    members arrival=A broadcaster_user_id=F user_id=F user_name=F tier=F is_gift=F is_anonymous=F total=F bits=F cumulative_months=F streak_months=F duration_months=F anonymous=Y gift=Y tier_text=known|other|not_applicable count=usable|missing|null|wrong_type|nonpositive|noninteger|too_large|not_applicable one=Y
    result arrival=A outcome=no_time|no_grant|refused|held|record_only|committed|repeat|unknown rule=unknown
    reconnect connection=C address=present|missing|wrong_type prefix=Y move=started|not_started
    close connection=C outcome=closed|failed|by_us role=current|handoff|retired code=D keepalives=Z unknown=Z
    end arrivals=Z

## Reading a sequence

- G1. Construction writes ready first. Report only changes at activation or a
  completed drive. Waiting with reason none means the provider gate is closed.
  Mode stays unknown until activation commits, before the first open. Twitch reports
  `new` at the live join and `resumed` on a later restart. Only clean
  drain writes end, once, last, before notifying callers. A fault silences all
  further output including end. A line already started on the other thread may
  appear. Missing ready, a sequence gap or missing end invalidates the evidence.
- W1, W7, W8. First and retry request the default endpoint. Failed also emits
  close. Welcome kind is per connection. A repeat is refused. ID must be a
  nonempty string and keepalive an integer token from 10 through 600 (outside
  for a number outside this spelling or range). A handoff accepts by closing
  the old connection. A normal welcome accepts by requesting subscriptions.
- W11, W12. T = subscribe|gift|message|cheer in request order. Each attempted
  create reports its reply before processing it. A failure retires remaining
  requests. No current lease gives not_sent. M = match|other|missing|unreadable|not_applicable.
  Only 202 has checks. Require one strict data object in the array or mark all
  unreadable. Compare strings to requested type, version 1, enabled and the
  welcome session ID. Absent or non-string fields give missing.
- W11, AC9. Emit state after the first advance and on changes, after effects
  including nested replies. Enabled requires all four. Gap stays unknown before
  this baseline. The newest record supplies reason through interval. K = known|unknown
  for each UTC boundary. No record gives none and unknown boundaries. Restart
  records an unknown start on resume. Closing a gap cannot restore lost events.
  Dropped counts evicted records. A loss before baseline or during an open gap
  has no new record and its specific cause may be unobservable.
- W2, W5, W8, W9, W14, AC9. Y = yes|no|unknown. Compare the reconnect string with
  the session's required prefix. An open effect proves a move started. Read the
  new connection's arrivals by type and check for absence of new subscriptions.
  The provider's list is not observable. D = 1000|1001|1009|other|none. Count
  keepalives and unknown message types separately. Report the role before the
  input, so takeover closes the current link. A by_us close can be followed
  by a retired peer close at the driver seam, each with counts reached so far.
  The shipped port suppresses reports after local close, so peer order can be
  unknown. A peer close while still current precedes takeover and causes loss.
- N0, AC5, AC6, N6. Count every session Deliver, including drops. A session refusal
  is a loss instead. Frames while no grant generation is active are unseen.
  Type and version describe payload.subscription (version yes for string 1).
  Envelope compares both strings against metadata. The condition and broadcaster
  flags compare the condition and event broadcaster IDs respectively with the
  binding. Unavailable comparisons give unknown. Empty message IDs count as
  missing. Same gives the first equal prior nonempty message ID by in-memory
  SHA-256 digest, none if new, unknown without a usable ID or beyond arrival 256.
  Numbering continues. Class is unknown on refusal. Without time or current grant normalization does not run, so class
  and refusal are both not_observable.
- N1–N4, N6, N7. F = present|null|missing|wrong_type|not_applicable. Check the
  three common event strings, tier except on cheer, subscribe's gift boolean,
  gift and cheer anonymity booleans and numeric total or bits, and message's
  optional numeric month fields even though any month token is retained. For
  unknown type check only broadcaster and actor strings. Show actor shape even
  when anonymous. Unavailable flags give unknown. Tier compares only strings
  against the three known texts. Count requires a positive uint64 digit token.
  Fractions and exponents give noninteger, other negative numbers and zero
  give nonpositive. One compares only a usable gift total to one. Otherwise it
  stays unknown.
- T10. Write arrival and members before delivery. No time takes precedence over
  no grant. Normalizer refusal, early intake refusal and storage admission errors
  give refused. Tie each completion to its own A. No callback means no result.
  A completion without acknowledged commit gives unknown. For acknowledged intake,
  committed and record_only keep their names, exact_replay gives repeat, held
  and pending_review give held. baseline_only, pending_original, linked and
  applied give unknown. not_implemented, denied, unavailable, invalid_input,
  stale, conflict, busy, unproved, unsupported, invalid_import_date, limit_exceeded
  and quarantine_full give refused. The later rule step has no certain tie here.
  Only the owner's separate database check in #342 can establish credit.
