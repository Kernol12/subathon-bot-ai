# DESKTOP-003A fixed fixture data

These synthetic values cover A-#416 in plan-v3:419–429 for issue #1180.
The JSON keys and tuples belong to the Qt Test fake. The eventual CONTRACT-006
review and reversal contract (#980) must carry the same values or revise the
fixtures. The display model receives typed owned values.

## Snapshots

- The ordered sample includes a credited contribution, multiple simultaneous
  unresolved conditions, an accepted contribution still held on independent
  conditions, a rejection, partial and full reversals, and two paused entries
  available for the review examples. The five state values are in payment,
  valuation, review, application and reversal order.
- Event tuples contain event ID, type, schema, origin, connection, scoped provider
  references, source time, arrival time, source actor, parent, root, linked
  records and arrival context. Null means an unavailable optional fact.
- Source amount, currency and supporter identity each have an explicit
  Present, Unknown or Hidden tag. Present includes its source text.
- Calculation records capture arrival matches, exclusions, modifiers, rate and
  optional override references and intended effects. Applied effects are separate.
  The `pending-planned` example keeps two requested-only intended effects while
  the contribution remains Not applied and has an empty applied collection.
  Each effect includes ID, target, contribution, event, rule, action, version,
  requested value and optional actual value, cap, rounding and original-effect
  reference. Rates record snapshot, source, pair, fetched/effective rate,
  publication/fetch time and optional override reference. An override supplies
  revision, actor, reason and optional rate.

## Requests, previews and results

- Each request has an operation ID and expected revision. Review selections and
  requested milestone choices preserve order. Accept has Normal or Silent mode.
  Reject has no application mode. Preview items carry the selected contribution,
  resulting independent states, effects, milestone dispositions and ordinary
  actions. Actor, milestone choices and calculation override are scripted.
- The refund-only examples use an original €20 credit of 300000 ms, 40 points
  and one count. A previous €5 refund already entitled 75000 ms and 10 points.
  Further partial and full examples supply each target's cumulative entitlement,
  already reversed amount and remaining original credit after the proposal.
  The full refund reverses the one count; the partial refund leaves it intact.
- Timer effects and outstanding debt reflect the scripted Stop at zero, Carry
  time debt and Require review decisions. Completed milestones retain deficits;
  their groups distinguish pending from performed actions. Under Review, both
  shortfall groups get independent holds and the later groups wait in order.
- The fake returns a current result, a domain rejection, a 403, or a stale
  conflict carrying an explicit current revision and changed preview. Decisions
  and replies leave the supplied list and details intact.
- All accounting and display values are server-supplied strings. Leading and
  trailing zeros, explicit signs, ASCII spaces and supplied precision must round
  trip unchanged. Omitted fields and nulls mark missing optional values.
