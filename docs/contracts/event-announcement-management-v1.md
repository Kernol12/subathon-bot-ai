# #832 event announcement management binding

Tier A contract stage. Producer #792 is closed. #831 owns the typed
scene area binding. #294 owns host turn and elapsed integration.
Product source for the initial trace is origin/main 3887b432.

The private Producer already owns the queue and accepts checked
CancelStuckEventAnnouncement and ResumeEventAnnouncementQueue.
Its management projection accepts an explicit disclosure decision.
The binding must obtain that decision through the owning permission
catalog and publish only the authorized management projection.
The public current-announcement projection cannot supply management
disclosure or management command authority.

At the serialized command turn, resolve current installation, owner
lifetime and authority. Supply an OwnerTurn with current start facts and the owner lifetime.
Elapsed qualification is required for progression. Check the exact expected head for
cancellation and the exact Hold reference and next head (or empty)
for Resume. The existing producer owns the effect after those checks.
Never use a displayed Hold as commit authority.

## Source trace and integration boundary
Owner decision #792/237 requires a held waiting head to block later
items, authorized visibility of the stuck head in management, and a
Cancel choice of Continue or Hold with Hold as the default. Reading
#792/244 also allows cancellation during an existing Hold. Continue
clears it, Hold preserves it, and Resume binds the exact Hold plus
next head or empty queue. The producer cases already cover these
transitions. #832 binds them at the management and command boundary.
| Seam on the traced main | Binding and remaining ownership |
| --- | --- |
| api_host.hpp CommandDispatcher::execute and CommandHandle | Serialized bounded command handoff. The generic account route is not an announcement registration and grants no authority. Bind command parsing and execution to the owning management route when composed. |
| core/effective_permissions.hpp PermissionCatalog, PermissionRequest and evaluate_effective_permission | Use the catalog's current operation definitions and same-snapshot authority facts. The current announcement header declares no registered operation or resource key. A wire or catalog spelling is an explicit contract decision before enrollment. |
| reference-http-v1 committed view and permission gate | Sibling ordering: establish session and disclosure authority before consulting protected presence. An unavailable authority lookup cannot release a management view. |
| event_announcement_producer.hpp ManagementCommit and OwnerTurn | Private owner facts only. Resolve serialized authority and start facts for the current queue and owner. No request chooses these facts. |
| api_host_elapsed_linux.cpp native_ws::ElapsedSource | Checked monotonic nanoseconds. #294 owns binding a source and its lifetime to the producer's elapsed-ms domain; this route may borrow the resulting qualified cut. A scheduling clock, UTC timestamp, request elapsed or stored former lifetime does not qualify it. |

## Logical contract for review
The trusted operation table distinguishes management disclosure,
Cancel, and Resume. Each operation is resolved on the selected
installation. An authorization decision for one operation grants
neither another operation nor another installation. Current
authorization uses the current decisions at the serialized turn.
Cancel and Resume require both grants as specified in 832.6.
Do not expose queue identity, presence, Hold or start facts while
authorization is denied or unestablished. Authorization to view
management does not itself authorize Cancel or Resume.

Authorized management returns the opaque #294-issued owner-observation
reference and the existing producer result for the coherent owner turn: exact stuck head, Hold with optional
next head and stuck flag, or no stuck announcement. Keep the Hold
reference and exact head identity as opaque request preconditions.
An unavailable observation must not fabricate an empty queue. The
public projection continues to own the current presentation only.

Both commands echo the owner-observation reference. Cancel accepts the
exact EventAnnouncementAction as expected head,
and the closed choice hold or continue_queue (omission means hold).
Resume accepts an exact Hold reference and either an exact expected
next action or an explicit empty queue. A post-read arrival behind
the same head does not invalidate Resume. A new head, different Hold,
or a replaced installation owner cannot use the old request. In-place restart follows 832.1. Before
Cancel acts, recheck that the current exact head is still stuck with
the current start facts. A denied, unavailable or changed basis
cannot be reported as a successful command.

Bind each command to the authority and queue comparison in its
serialized owner turn. Admission and presentation require neither a
caller-authored success acknowledgment nor a caller-provided elapsed
sample. Publish the component outcome only after the checked owner turn.
Durable success requires its own acknowledgment or exact readback.
Neither checked admission nor the legacy pre-call completion flag
supplies that acknowledgment.

OwnerTurn supplies the same owner lifetime and current start facts
for comparison, mutation and progression. Cancel requires no elapsed
sample. An applied exact Resume clears Hold even when elapsed is
missing or unusable. No presentation starts until qualified advance,
as pinned by #792's ResumeRechecksCommandAuthorityAndNeedsQualifiedStartTurn.
After an applied Continue, advance in the same serialized turn when
qualified, preserving 237's no-extra-gap rule. A missing or regressing
sample cannot start a presentation. #294 owns the deployed adapter
for lifetime, start facts and checked whole-millisecond elapsed.
Contract tests can supply those logical inputs as synthetic owner
facts. Actual host enrollment needs that adapter.

The normal serialized owner progression turn advances with current
start facts and captures a detached management observation immediately
afterward, before yielding to another owner operation. Bind the
observation to installation owner, exact producer lifetime, and the
same queue and start-authority basis. A newly admitted authorized
head does not count as stuck merely because its start facts have
yet to be checked. A queue mutation, owner replacement, restart or
change to relevant start facts invalidates the captured observation
before another read may disclose it. Tests can supply attributable
owner turns and an observation that is current, missing or superseded.
A read alone does not invoke advance or refresh eligibility.

Establish current disclosure authority before selecting stored
management presence. Known denial or an authority decision that
cannot be established yields Undisclosed, independent of presence.
An authorized request with unavailable or superseded owner
observation yields binding-produced Unavailable. The shipped
producer never fabricates an empty queue to express unavailability.

Spec v0.45 requires unique operation IDs for duplicate-safe retries.
The owner binds an ID to the exact authorized installation, operation
and intent. An authorized exact retry with a recorded result returns
that outcome without applying the producer again. The owner must
reject a changed intent for a used ID and reconcile uncertainty
before publishing success. Durable replay and audit follow 832.2. The standalone component
does not claim operation journal replay or durable audit.
| Boundary case | Expected observation |
| --- | --- |
| View denied with stuck head, with Hold, or with neither | Same undisclosed result and no protected projection |
| Management allowed, public presentation absent | Authorized exact management result; no public fallback |
| Session valid but corresponding operation grant withdrawn while queued | No queue or Hold effect and no protected disclosure |
| Unknown permissions | Undisclosed before inspecting protected presence |
| Authorized read before owner advance, or after queue or start facts change | Unavailable until a new coherent observation |
| Newly admitted eligible head after coherent progression | Do not disclose it as stuck merely because it was newly admitted |
| Exact stuck head becomes eligible before Cancel | No removal and no new Hold |
| Exact Cancel, omission vs explicit Continue, while already held | Hold preserves same identity; Continue clears it |
| Resume exact empty Hold, then arrival before command turn | Stale, Hold stays |
| Resume exact next head with arrivals behind it | Clears same Hold; progression still uses current start and elapsed facts |
| Former owner with numerically equal visible identities | Stale; no operation on replacement |
| Durable stage: exact operation ID replay after applied command | Return recorded outcome with no second producer call |
| Exact Resume with no elapsed sample | Clear Hold; no start until the next qualified turn |
| Durable stage: known rollback | No applied durable effect or audit |
| Durable stage: unknown commit acknowledgment | No public success before exact readback; effect may already be committed |

## Numbered readings (832.5 approves round 3, 832.6 approves round 4, 832.7 approves round 5, 832.9 approves round 6, no split)
### 832.1 · Restart and owner identity
Producer::restart inside the same live installation owner retains
the exact Hold and carried-over action identities. Process loss
is separate under 832.7. Both logical intents bind the installation owner identity observed
at management read. That identity survives in-place restart. A
pre-restart request may still act only with current authority and the exact stuck-head or
Hold-and-next-head checks on the current owner turn. Unproved waiting
disposition stays stuck under #792/234 without creating a Hold. A failed check leaves any existing Hold
in place. A replaced installation owner carries no targets across.
The deployed #294 adapter supplies distinct installation-owner and
producer-lifetime identities. On in-place restart the clock lifetime
changes while the installation-owner identity remains the same.
Replacement changes the installation-owner identity, so equal
visible Hold and head values cannot reauthorize the old request.
### 832.2 · Checked command outcome, replay and audit
Add a typed checked owner entry point returning applied, stale,
refused or unavailable. The void Cancel and Resume entry points keep
their shipped semantics. No durable commit is inferred from comparing
management projections. An applied component outcome identifies the
effect executed inside its serialized owner fence. The component
uses real checked producer calls with synthetic admitted turn facts.
Component admission is authorization to execute the checked owner
transition in memory. It supplies no durable acknowledgment.
| Component outcome | Required cause |
| --- | --- |
| Applied | Exact admitted command executed its checked transition. Resume may clear Hold without a start. |
| Stale | Different observed installation owner, changed Hold or next head, different Cancel head, or Cancel head now eligible. |
| Refused | Known command or management.read denial, or malformed command after authority (InvalidInput). |
| Unavailable | Owner, authority or required Cancel start facts cannot be established, the turn is unadmitted, or a necessary Hold reference cannot be issued. |

Apply both 832.6 authority gates before comparing private queue state. Follow 832.5 for which facts admit the checked transition. Missing
elapsed alone is neither an unavailable turn nor a refusal. Only
applied may trigger same-turn Continue advance. A decline does not
change the queue or Hold. Refreshing start eligibility is owner
observation work distinct from the command effect.

The milestone interruption journal is a precedent, not storage for
these commands. Its records require the milestone installation/track
key and one of its existing kinds. No announcement or #294 command
journal exists on traced main. Durable cancellation and Resume
therefore need separate storage custody. The component tests execute the checked producer using synthetic
owner facts. They claim no durable replay.

For the durable part, establish both 832.6 authorities before journal lookup.
Bind each operation ID to installation, operation, actor/authority
custody and exact intent. A same-key exact authorized retry replays
retained result bytes without re-deriving state or invoking the
producer. A different intent conflicts, and current disclosure authority still
gates any protected retained result. An authenticated unused ID in a
complete journal can proceed as a fresh command. A used ID whose
required retained effect, audit or result cannot be proved fails
closed. An unknown journal read cannot establish an unused ID.
Check the exact current queue basis before
staging the effect. A durable applied result, exact effect and
sensitive-operation audit record commit in one writer unit.
Rolled-back or unacknowledged effects do not publish speculative
success. Unknown acknowledgment requires fresh exact readback before
publishing. A separate logical storage contract and independently
reviewed unbound SQL are gates. Physical binding is Blocked on #609.
### 832.3 · Operation catalog declarations
Use the dotted qualifier and action spelling of timer.snapshot.read
and roles.edit on main. These are proposed numbered declarations:
| Operation key | Class | Resource slots | Quantity slots |
| --- | --- | --- | --- |
| event.announcement.management.read | ordinary | installation | none |
| event.announcement.management.cancel | ordinary | installation | none |
| event.announcement.management.resume | ordinary | installation | none |

Resolve the installation from the trusted current owner and authorize
each key separately. All three have no helper target slot and no scene
binding. #294 owns authoritative product-catalog registration.
### 832.4 · Component staging
The component stages may merge with synthetic OwnerTurn and fake
authority and publication adapters. OwnerTurn carries current
lifetime, current start facts and optional qualified elapsed. #294
owns the deployed command registration, catalog and owner-turn
adapter. Durable journal and audit binding alone wait on #609.
Public scene selection and retained presentation restart stay in
their existing owners.
| Added example | Required outcome |
| --- | --- |
| In-place restart, exact carried Hold/head and current authority | Checked Resume or Cancel can apply against that exact state |
| In-place restart, known withdrawn command authority or exact state check fails | Refused for withdrawal, stale for changed basis; Hold stays |
| Durable stage: operation ID authorized exact replay after lost acknowledgment and confirmed readback | Retained exact result; no second effect or audit |
| Durable stage: same operation ID with changed after-cancel choice | Conflict before owner effect |
| Durable stage: authenticated unused operation ID, complete journal | Continue to fresh checked command |
| Durable stage: used operation ID with missing retained result | Unavailable; no second effect |
| Durable stage: applied command's audit cannot be staged | Rollback; no credited effect |
| Component-only typed result | Applied certifies the serialized producer effect, without durable replay credit |

### 832.5 · Checked turn admission and start facts
The checked entry point takes a private authorized current owner-turn
admission. It has no durable completion flag. It reports applied only
after the checked transition occurs. The void legacy entry points keep
their pre-call ManagementCommit::committed semantics. A durable
acknowledgment is separate from both.

Cancel needs a StartFact for the exact head on the current producer
lifetime’s OwnerTurn. Retained disposition and duration remain
producer-private facts. Missing attributable start facts return unavailable and nothing is deleted. Attributable
facts that establish existing stuck criteria may permit Cancel under
independent command authority. A known withdrawn action grant and an
unresolved retained disposition are distinct from a missing fact set.
An exact head now eligible is stale. Continue or Hold remains the
closed choice, with Hold the default.

An exact Resume clears Hold independently of facts used only by
advance. A start still requires attributable current start facts
and a qualified elapsed cut.
| Case | Required component outcome |
| --- | --- |
| Exact Cancel with no attributable current facts for that head | Unavailable; queue and Hold unchanged |
| Exact Cancel with attributable current StartFact and a withdrawn action grant or unresolved retained disposition | Applied under independent command authority; default Hold |
| Exact Cancel with current facts confirming eligibility | Stale; head preserved |
| Exact Resume with no progression start facts or elapsed sample | Applied Hold-only effect; no start until qualified advance |

### 832.6 · Disclosure before command execution
Milestone interruption requires both can_command and can_disclose
before work (sqlite_milestone_interruption.cpp:708–712, 1178–1186).
Likewise fresh Cancel and Resume and exact durable replay require
current authorization for the specific command and for management.read
in the same owner turn. Known denial gives Denied (component refused),
and unestablished authority gives Unavailable. Refuse before queue
inspection, transition or journal lookup or write. Return no head,
Hold or state detail. Read permission alone grants no command.
| Case | Required outcome |
| --- | --- |
| Command allowed, management.read denied | Denied before lookup or transition, regardless of queue presence or prior result |
| Command allowed, management.read unknown | Unavailable before lookup or transition, without queue or retained result details |
| Both allowed | Check queue basis or replay the exact retained result under 832.2 |
| Management.read allowed, command denied | Denied before command work |

Tests review maps the private checked declarations to 832.2 and 832.5
and verifies the legacy void API is unchanged. Record the approved
digest on #832. After component merge, keep #832 open with the durable
part Blocked on #609.
### 832.7 · Process recovery and outcome precedence
Hold persistence and readback belong to #832 durable storage, Blocked
on #609. After process loss, a fresh owner without authenticated
recovery reports management Unavailable after disclosure authorization.
It claims neither a Hold nor an empty queue, and blocks progression
and management mutation until exact recovery. A first start or new
installation requires durable proof of fresh initialization.
Production use across process restart waits on durable recovery and #294.

Once the trusted command operation is known, both authority checks
precede malformed-shape InvalidInput. Known denial or unestablished
authority yields Denied or Unavailable, respectively, without detail.
| Case | Required outcome |
| --- | --- |
| Durable stage: process loss with no authenticated Hold/queue readback | Authorized management Unavailable; no progression or mutation |
| Durable stage: proof of first start or new installation | Known fresh initialization; no speculative recovery Hold |
| Trusted Cancel named, malformed choice and unestablished authority | Unavailable before shape or queue work |
### 832.9 · Owner observation binding
#294 issues a non-sensitive opaque reference to the exact installation
owner in the authorized management response. It survives in-place producer
restart and changes on installation-owner replacement. Cancel and Resume
echo that reference. The owner never substitutes the current reference.
After authority and shape, compare the reference before inspecting queue
state. Then compare the exact head/Hold basis, require Cancel start facts,
check eligibility, and finally attempt any necessary reference issuance.
#294 supplies distinct installation-owner and producer-lifetime identities.
| Case | Required outcome |
| --- | --- |
| Replaced owner, equal visible head or Hold, old echoed reference | Stale before queue inspection |
| Changed head and absent start facts | Stale before checking facts |
