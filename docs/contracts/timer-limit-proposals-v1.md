# Timer limit proposals v1 · Revision 1

Part A of #1845 reads and calculates only. No running command calls this operation yet. Later parts own authorization, the record, commit, restart, HTTP and desktop controls. An accepted proposal is a calculation only.

On the caller’s Qt writer session, read the installation’s configured timer through LiveClockStore::editable. Without a head and slot there is no started timer. Propagate an inconsistent or pending cut as a failed work. Use the current bound maximum and timer configuration, which still come from Start. Keep the checked cut and the complete editorial snapshot together for this work alone.

The revision is the raw SHA-256 digest of ASCII timer.limits.rev.v1 followed by the framed installation, timer, timer lineage, configuration reference and head token, then the root revision, the optional maximum and the optional fixed end, in that order.

Frame each byte string with its unsigned four-byte big-endian length. Each optional number starts with a presence flag of 0 or 1 in one byte. Encode every present number and the root revision as eight big-endian bytes, using two’s complement for signed values. Durations and UTC are whole milliseconds.

Use the complete committed head before observation. A heartbeat advances generation and supplies elapsed evidence without moving that head. Any semantic head move invalidates the revision even if both settings are identical. Never use the signed correction revision for this purpose.

Accept only a cap or deadline command and the caller’s current whole-command access fact. Reject other command kinds before projection.

Compose the checked snapshot with a qualified LiveCut from the same work. Require matching head token, clock lineage, pause state and exact durable heartbeat prefix if present, followed on Active by one nonnegative remainder at the sampled UTC and pause state. A Finished cut has no heartbeat or steps. For core only, supply it one zero step at that UTC and pause state. Reject mismatched cuts without a proposal.

Use timer-editorial-commands-api-v1 stages 0–8 with reference_bytes 256 and the remaining defaults. Supply the original command, actor, reason and preview unchanged. Use the head once with the ordered steps under the old settings. Where observed, require agreement with the live advanced timer and ordered observation transitions. Retain the complete result including separate editorial transitions. Conflict and access refusal yield no observed values or transitions. Propagate typed failures. Never stage, commit, publish or infer an authorization from a choice. Nothing in the shipped program calls this operation yet.
