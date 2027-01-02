# StreamElements observer v1 (#1525)

Only the opt-in build emits these Qt info messages. Each is one ASCII line.
Discard journal metadata. Keep each Intake sequence separate, even in one process.

    sbt-se-observer v1 seq=N event=KIND KEY=CODE ...

Use exactly one space between fields. Keys below follow the kind in the given order.
N starts at 1 and increments by one per line. C is the session connection number
(the N of stored astro-N), A the arrival ordinal starting at 1, Z the final count.
Use unsigned decimal without padding. Alternatives below are separated by |.
No other fields, identifiers, text, hashes, values or timestamps are permitted.

    ready
    activation state=waiting|refused|admitted|committed|held|unknown reason=none|missing_identity|source_changed|authority|key|limits|storage mode=new|resumed|unknown
    open connection=C path=first|retry|handoff outcome=requested|opened|failed
    welcome connection=C kind=first|repeat|handoff
    subscribe connection=C credential=available|missing channel=match|other nonce=new|reused topic=not_observable
    ack connection=C outcome=matched|unmatched|late channel=match|other|missing[ refusal=W]
    state setup=unknown|missing|validated connection=unknown|connecting|connected|disconnected gap=unknown|none|unrecoverable interval=none|open|closed reason=none|closed|deadline|reconnect_rejected|handoff_lost|restart
    arrival arrival=A connection=C phase=before_ack|after_ack|retired shape=message|other|unreadable topic=M channel=M tip=F payment=F same_tip=R same_payment=R amount=usable|missing|wrong_type|nonpositive|too_large|unknown currency=same|other|missing|wrong_type|bad_form|unknown status=success|other|missing|wrong_type|unknown moderation=allowed|pending|rejected|unknown|missing created=F
    result arrival=A outcome=refused|queued|committed|unknown verdict=recorded|retry|conflict|held|admitted|pending_review|coverage_gap|source_binding_failure|ignored|unknown hold=none|numeric_overflow|repeated_payment_reference|unknown contribution=none|present|unknown time=read|not_read|not_observed start=O ack=O gap=before|inside|after|unknown
    directive connection=C move=started|not_started
    close connection=C outcome=closed|failed|by_us code=1000|1001|1009|other|none
    end arrivals=Z

## Reading the sequence

- G1, G2, R11. Construction writes ready first. Report activation changes only.
  Waiting before Start requires an observed gate check. Mode stays unknown until
  activation is known. StreamElements reports `resumed` on the rebuild after the join and
  on a later restart. Committed activation after gate opening precedes the first open.
  Only clean drain writes end, once after all results and before notifying callers.
  A fault silences the observer permanently, including end, without changing intake.
  Missing ready, a sequence gap or missing end invalidates that sequence.
- C1–C5, O1–O2. Open records the request and the port outcome. Failed also emits
  close. Opened cannot attest TLS details. Welcome is first per connection unless
  taking over. Credential means the use callback ran. Compare nonce to the previous
  subscription and channel to configuration. On a subscribe line `channel` compares only
  our own local effect with that setting: the request names no channel (#1813). The fixed
  topic is absent from the
  effect and the observer never reads the secret frame. A matched response connects
  the session. A response after success or retirement is late, others unmatched.
  Brackets mean optional. Append one space and refusal=W only for the response that
  triggered Close on this connection. W is exactly one word of the refusal table in
  tests/streamelements_004/EXAMPLES.md, or channel_mismatch when the response names
  another channel. That channel ID is never written.
- H1–H2, R1–R3, R9–R10. State follows the first advance and then only changes,
  after input and effects. Setup is reported installation, not proof of consent.
  Interval and reason describe the latest gap record. A closed interval can still
  leave unrecoverable coverage. No driver means no connector report.
- R5, R7–R8. Only a handoff open from this directive proves a move started.
  An ignored directive reveals no reason. The observer never reads the token.
  Retired arrivals count only frames seen here. The port can discard them all.
- B1, T1–T6, T9, M1, R4. Count each non-control text, even before acknowledgement.
  Duplicate members or unreadable objects give unreadable and unknown fields.
  M = match|other|missing|unknown for channel.tips and for both room and data.channel.
  F = present|missing|wrong_type|unknown for string fields. R = A|none|unknown
  gives the first prior equal nonempty ID, separately for tip and transaction.
  Compare only in-memory SHA-256 digests. Absent or unusable IDs and arrivals
  beyond 256 give unknown. Keep counting. Amount requires a positive number within
  exact decimal limits. Currency requires three uppercase ASCII letters and is
  compared to configuration. Moderation reads approved independently of status.
- G3, T10. Tie each result to its call. Refusal includes no UTC, before ack and
  retired. Queued is provisional and has no separate result line while awaiting
  completion. A missing callback leaves no result. A projected verdict on completion
  means committed, including replay or conflict. Unobserved facts stay unknown.
  A synchronous refusal has no hold or contribution from this call.
  Since #1587 admitted means committed rule custody, not a credit, and recorded a
  receipt without custody. Held also names a repeated payment, which has custody.
  Each still shows contribution=none, because the contribution follows the receipt.
- T7, B1, R4. Only valuation sees the parsed creation time. No call means
  not_observed, a call without a parsed time means not_read. O = before|after|unknown.
  Compare at arrival against the first Astro Start in this intake, the latest
  successful ack and the latest gap boundaries. Start is the observed provider
  start after the gate opens. The original timer commit instant is not observable
  here. Equal or unavailable boundaries give unknown. Inside requires both endpoints.
  Creation order compares the provider clock with the server clock and is only
  as exact as those clocks agree. It cannot prove newness or a durable receipt.
  Only the live tip check in #1752 can link tip arrivals to private records.
  Ambiguous links remain unknown.
