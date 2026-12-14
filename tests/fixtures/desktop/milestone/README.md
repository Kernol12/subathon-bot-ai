# DESKTOP-006A fixture examples

These synthetic inputs implement the fixture cut of #1179, based on specification
v0.45 §8, §10 and §12 and plan-v3 987–996. The model receives owned C++
values. The two JSON files are read by the Qt Test fake. The data keys and
positional arrays are private to that fake. The eventual contract issues (#980,
#985 and #159) must carry the same values or the fixtures will need a review.

## Snapshots

- A (Paper stars), B (Deuxième étape), C (Double credit), and D (Finale) are an
  ordered track at 1000, 2000.25, 3000.25, and 4000.25. The corrected A sample
  replaces 1000 with 900 and retains the original/revised target in history.
- A progress tuple contains actual score, completed IDs in order, next ID or
  null, deficit and display percentage. Decimal strings carry exact supplied
  display values, including decimal thresholds, without numeric conversion.
  The server supplies the display text and precision, and the client shows them as supplied.
- Definitions contain action ID, kind, a supplied value and a sender selection
  for chat. A captured group has its own ID, milestone ID, delivery state,
  ordered definition/state pairs, and a reference to performed effects. A's
  requested time is 5000 ms and its actual time effect is 3500 ms.
- Timeline observations are milliseconds on a synthetic server-relative clock.
  Each supplies a presented milestone ID or null, timing settings, controls
  and ordered captured groups. Timing pairs are duration/gap in milliseconds.
  The global settings are 10000/1000, with B's 8000/2500 override. Timing edits
  supply new values for one scope at a time.
- Controls contain manual pause, countdown-follow, observed countdown pause,
  interruption hold, independent review hold IDs and group IDs, and groups
  waiting in order behind a hold. Playback observations and queue controls
  can change while the recorded completion list stays the same.

## Previews and results

- Command rows send a synthetic operation ID and revision. The scripted source
  records the request for preview and for explicit feedback. Preview projection
  and result projection leave the observed track and timeline intact.
- Edit and manual previews carry before/after progress and affected groups.
  Edit exposes original and requested targets. Manual examples use the actor
  `Example operator` and reason `Résumé after the showcase.`. Run queues,
  Defer defers, and Skip skips the newly achieved groups in order.
- Reset at the first target is blocked. Its 1990.25 alternative is a separate
  score correction. The two eligible reset previews start after that correction
  is reflected in the sampled score, cancel C's unstarted group and retain B's
  performed history. ReplayWhenEarned covers a subsequent attainment.
- A replacement changes A's unstarted chat to `Encore, les étoiles !`. Default,
  Bot and Broadcaster are authored selections. The time effect, animation and
  audio keep their captured definitions.
- Stop previews show the animation stop request and unsupported audio stop
  separately. They project the unstarted chat as cancelled and preserve already
  applied effects. An interruption hold and B's refund-review hold are distinct.
- Refund previews show the pending groups under Continue, Review and Skip.
  Under Review, B and C each get their own review hold, C waits behind B,
  and A's performed effects are retained (advisor 1179.2). The snapshot
  after B's Continue retains C's hold and shows B presenting.
- A nonascending target edit and a scripted 403 provide explicit rejected
  feedback examples. Other submissions return the same synthetic Accepted reply.
