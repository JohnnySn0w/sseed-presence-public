# T-7581: fail-safe reply ducking (approved design)

Scope: a false talk-over is a brief attenuation, a real one still interrupts (ADR-239). The Echo→device protocol gaps are out of scope; they belong to agent_a's protocol-amendment ticket. Those gaps are: per-synthesis stream id (chunk 0 resets per synthesis invocation), EOS on the legacy batch path, server-visible receipt expiry, and a client epoch on acks. The audio-task-posted global stop race (PTT and talk-over) also stays, now under T-8128's widened scope. Both remain open, and this ticket neither fixes nor worsens them.

Rulings carried: the table's receipt, retirement and sender machinery is dropped (agent_a, D6 accepted). Kept: `s_segs` per-chunk tags, the open-session identity, post-write credit (main's), the predicate, and its coherent tuple.

## The contract (one line)

**The fallback is main, byte for byte, triggered exactly where main triggers: `MUSE_GATE_OPEN && replying` (sseed-presence `c13d3cff`, `firmware/muse-185b/muse_sseed_voice.c:786-793`). Leaving a duck because attribution was lost only releases the gain; it never adds a stop main would not have issued.**

Consequences:
- The only point where this branch can differ from main is that trigger: main stops there; this branch ducks instead, if and only if the reply is attributable.
- After that point there are exactly two outcomes besides Echo's own events:
  - **release** (the gain returns; never a stop);
  - the **1500 ms confirm deadline**: the capture task runs main's own stop block verbatim, under main's own condition (still replying), so a real interruption gets main's exact stop only later (section 3).
- Everything else follows main's code unchanged: the PTT stop (`ptt_capture`), Echo's `tts.killed` flush and receipt, reconnect, failed writes, drains, credit and receipts.

## 1. Onset (at main's trigger only)

At `MUSE_GATE_OPEN && replying`:

- **Attributable** (section 2), seen by capture in a fresh tuple whose gen equals the gen at the speaker and whose epoch is current: **duck** that gen. The uplink runs as on main (`s_barge = true`). No stop.
- **Not attributable** (any clause fails, the tuple is stale or torn, or the gen at the speaker is 0, the chime or cue): main's code at that line runs unchanged (`s_reply_muted = true; s_flush_req++`). This includes the chime and cue, so gen 0 behaves as main and nothing new is added for it. It is never ducked.

There is no other onset. In particular a successor reply that starts while the gate stays in SEND (with no fresh `MUSE_GATE_OPEN`) is neither ducked nor stopped, exactly as main does nothing at that point.

## 2. Attribution A(G): evaluated by playback, published per event

Playback computes A(G) under `s_play_mux` and publishes the tuple `{gen, attributable, resumes, epoch}` through a seqlock that only playback writes.

**When it publishes:**
- after every successful write: `{G, A(G), resumes(G), epoch}`;
- with `attributable = false` on each invalidating event it owns: a write failure, any drain or flush (Echo kill, PTT, local stop), a natural close at idle, and metadata desync (section 4). An ordinary underrun of the same reply (ring empty, session still open, record exact) republishes A(G) for that reply instead, so a duck, its hold and its confirm window carry across it (code review round 1, MUST 6).

Every published verdict carries the stamp it was computed from (`{epoch, inval, flush}`, read under the lock before A(G) is evaluated). Capture trusts a verdict only while the stamp is still current and main has not muted; any change off the playback task that can turn A(G) false bumps `inval` under the lock (see "Code review round 1 resolutions").

Disconnect happens in the MQTT task: it bumps the atomic `s_mq_epoch`. Capture compares the tuple's epoch with the current `s_mq_epoch`, so a disconnect invalidates even before playback's next publish.

**A(G) is true only if all of these hold:**

1. G ≠ 0, and G is the chunk just written (from the `s_segs` head, with metadata in sync; section 4).
2. The open session is active and `s_session_gen == G`.
3. No `kill_pending`, and `s_reply_muted` is false.
4. No PTT flush pending (`s_flush_req == s_flush_seen`).
5. The session's cid is not in the recent-cid ring (the last 8 cids that opened a session this boot). This guards an observed known-cid chunk-0 reopen (resynthesis) and any T-7585 mid-reply reopen. It replaces "chunk_index/base zero means new", which the protocol does not guarantee.
6. The session opened in the current `s_mq_epoch` (no reconnect since).
7. No chunk of another cid was refused as "stale or overlapping" while this session was open.
8. No write failure, and no failed silence write, for this session.

## 3. While ducked: release, restore, resume, or the confirm deadline

Capture keeps `{duck_gen, speech_ms, silence_ms, remote_hold, seen_resumes}`.

| capture observes | action |
|---|---|
| The tuple is not attributable, the gen differs from `duck_gen`, the epoch moved, or `replying` is false while the gen changed | **release** (gain request cleared). No stop. The gate state is untouched. |
| Silence ≥ 300 ms | **restore** (gain up); the duck ends |
| The resume count for `duck_gen` rises | **restore** and set `remote_hold` (the continuing SEND does not re-duck; only the next `MUSE_GATE_OPEN` does) |
| An underrun (gen unchanged) | nothing consumed; the hold kept |
| Speech accumulated ≥ 1500 ms | **the confirm deadline**: the duck ends, and if a reply is still playing (`replying`) the capture task runs main's stop block verbatim |

**The gain is revalidated by playback.** Playback applies the duck gain to a chunk only if the gain request's gen equals the chunk's gen **and** A(chunk gen) is true at that write. Otherwise the target is unity.

**Unity versus smooth restoration.** Release, restore and any invalidation clear the target, and the gain ramps back to unity over `MUSE_RESUME_RAMP_MS` (30 ms) within the same reply. The gain snaps to unity immediately only when the chunk's gen differs from the last chunk written: a different reply (or the chime or cue) never starts at another reply's gain. A drain or flush plays nothing further, so no ramp is owed there.

**The confirm deadline (agent_a smaller cut, mail 01796990116435706734).** Nothing in playback decides a stop. When the speech has continued for the confirm window during an attributable duck, the audio task runs main's existing stop block verbatim (the `MUSE_GATE_OPEN && replying` code, `c13d3cff` `muse_sseed_voice.c:786-793`) under main's own condition (still replying), and clears the duck state. A real interruption therefore gets main's exact stop and main's exact receipt, kill and flush handling, only delayed by the confirm window. Its residual race is main's own (T-8128). If no reply is playing at the deadline (it ended, or an underrun has left nothing at the speaker), there is no stop, as main's condition is false.

**The deadline's two guards (agent_a, smaller-cut REBOUND at `914f4d3a`).** Main stops only at an onset, so a deadline stop must be justified by the duck it ends. Before main's block runs, the audio task requires both of these:
1. **Coherent and current.** The view is a stable read, its stamp is current, and it still attributes the same gen the duck began on. A torn or stale view, or another gen, means no stop: the duck is released (unity ramp) and the deadline dropped. A later fresh onset is decided from its own view as usual.
2. **Resume veto.** The MQTT task's count of accepted resumes, an atomic the capture task reads directly rather than playback's publication, has not moved since the duck began. Resumes are accepted only for the open reply. A resume accepted just before the threshold chunk therefore vetoes the stop even before playback publishes it, and the duck is released.

Only when both pass does main's block run, verbatim, under main's `replying` condition.

**Residual: the sample-to-stop window (agent_a disposition at `5734dbb3`, mail 01796992232938939073).** The audio task samples the view and the resume count, evaluates the guards, then runs main's block. Three orderings fall inside that window:
- A matching resume accepted just after the count sample, before the deadline is evaluated.
- A matching resume accepted after the evaluation, just before the stop effects.
- An overlapping cid refused after the attribution stamp was sampled, which invalidates that view before the evaluation.

In each case the guards pass on the sampled state and main's stop runs. The outcome is main's onset stop, with main's receipt path, on the reply that is still playing. Main issues exactly that stop at every onset during a reply, so these orderings are never worse than main, and the fail-safe contract holds.

The window is not closed. Closing it from the audio task would need either the audio task to take `s_play_mux`, which the T-7623 capture-ring rule forbids, or a playback-committed stop, the machinery the smaller cut removed because it did not converge. It is the same class as main's audio-task-posted global stop race, and T-8128 owns it. Test `residual_sample_to_stop_is_main_stop` drives all three orderings and asserts the same stop, mute, flush, queue, writes and receipts as main's onset stop on the same reply. Any gate reset or bypass (PTT, forced uplink, link down) releases the duck and with it the pending deadline: there is no request that could outlive it.

## 4. Tag order and metadata desync

`s_segs` records `{gen, frames}` in byte order. Each rule below keeps the audio path identical to main.

- **Reply chunk to the ring or the spill:** pushed in the same critical section as the enqueue. Main's `refill_playback` moves spill to the ring in FIFO order, so the tag order holds.
- **Chime or cue while spill is empty:** a gen-0 tag pushed with the ring write.
- **Chime or cue while spill is non-empty:** main writes it straight into the ring, ahead of the spilled reply audio (`c13d3cff` :882 and :1394, no spill check). This branch keeps that audio behaviour. Because the tag order would then lie, it sets **desync**.
- **Short frame** (`got != CHUNK_BYTES`, main :1469): sets desync.
- **Segment saturation** (more than 16 segments): the push fails and sets desync.
- **Any drain** (main's flush, a failed write's drain): clears `s_segs` and the desync together. The queue is empty, so tags are exact again.
- **Idle** (ring and spill empty, playback inactive): clears `s_segs` and the desync.

While desynced, a chunk's gen is "unknown", A is false (published as such), nothing is ducked, and every onset is main's hard stop. Audio, credit and receipts are main's throughout, because none of them read the tags. Attribution returns only after the queue has emptied and a later onset finds a session opened after that (A's clauses 2, 5, 6).

## 5. Acceptance: differential tests against a model of main

The host model runs a **main oracle** (main's stop, flush, credit and receipt logic as at `c13d3cff`) and **this branch** on the same event sequence. The sequence covers speech, gate actions, chunks, EOS, kills, resumes, writes succeeding or failing, disconnects, PTT and cue.

For every fallback scenario it asserts that the stop events (mute and flush posts), the measured receipts (rendered/total) and the absence of receipts are identical. For duck scenarios it asserts both of these:
- no stop is issued except main's own block (at a non-attributable onset, or at the confirm deadline while replying);
- receipts are identical to main wherever Echo kills.

**Falsification tests** named by the reviewer:
- **Invalidation:** attribution lost during SEND, and during silence (a kill, a PTT flush, a disconnect, a write failure, idle). Expected: release only, with zero extra stop posts compared with main.
- **Successor without a fresh OPEN:** A ducked, A ends, B starts while the gate stays in SEND. Expected: B is not ducked, and no stop (main issues none there either).
- **Write failure and drain:** while ducked. Expected: release; then main's drain and receipt, identical.
- **Matching resume before the deadline:** Echo's resume is accepted just before 1500 ms. Expected: a restore, and no stop.
- **Known-cid reopen:** cid X reopens with chunk 0 after a resynthesis, or mid-reply after a reconnect. Expected: not attributable; main's hard stop at onset.
- **Cue, spill and flush:** a cue enqueued while spill is non-empty, then an onset. Expected: desync, so main's hard stop. After the flush, tags are resynced, and the next session is attributable again.
- **Saturation:** 17 segments. Expected: desync; audio and receipts identical to main.

**Attributable cases** (differential against main where Echo acts):
- D1: a false trigger is ducked, then restored on silence; receipts are untouched.
- D2: a real talk-over is ducked, and at the 1500 ms confirm deadline (both guards passing) the audio task runs main's stop block verbatim: the same stop, receipts and writes as main's onset stop moved to that tick.
- D3: a resume restores and holds; the continuing SEND does not re-duck; the next OPEN does.
- D4: an underrun while ducked: the hold is kept and no resume is consumed.
- D5: a torn or stale tuple at onset gives main's stop; a torn read mid-duck changes nothing.
- D6: one mutant per A(G) clause and per invalidation event must fail a test.

**Source checks:**
- main's trigger block (`:786-793`) is unchanged except that the attributable branch is added ahead of it;
- the PTT, kill, reconnect, failed-write, drain, credit and receipt code is byte-identical to `c13d3cff`, apart from the tag pushes and the invalidating tuple publishes;
- capture takes no lock;
- the tuple is written only by playback.

## SHOULDs

- **Gen 0** is not a new immunity: it falls back to main's hard stop exactly as main does. It is only never ducked.
- **The protocol gaps and T-8128** are retained and stated in the scope line above; this ticket neither fixes nor worsens them.
- **Footprint:** `s_segs` (16 × 16 B), the recent-cid ring (8 × 37 B), the tuple and a few flags. That is static internal RAM, about 0.6 KB, with no allocation.

## Binding rulings at approval (agent_a, final CHECK disposition)

These rulings supersede the matching text above wherever they differ.

1. **Superseded by the smaller cut (agent_a, mail 01796990116435706734): the playback-committed confirmed stop is removed; see section 3, "The confirm deadline".** The text as amended at code round 2 (mail 01796988784039823977), kept for the record: "A confirmed stop commits only while A(G) holds AND only G's audio is queued (muse_reply_tags_only), drains in the same critical section that revalidated A(G), then performs main's own stop effects (mute, drain, flush post) and main's unchanged flush pass; with anything else queued it only releases the duck." That is the fail-safe contract (never worse than main), and the only residual is main's post-gap race, already T-8128.
2. **Seen-before is checked before insertion (MUST 2).** At admission, `muse_recent_cids_seen_then_add` latches "seen before" before recording the cid. An observed reopen of a known cid with chunk 0 again is not attributable. A repeat already evicted from the 8-entry ring is protocol scope.
3. **The desync fence and the gain/publication split (MUST 3).**
   - Clearing a desync records the admission sequence. Attribution returns only for a reply whose admission sequence is greater than that value, both taken under `s_play_mux`; a same-session underrun never re-enables it.
   - Gain eligibility is decided before the write. The attributable view is published only after a successful write.
4. **Receipts are judged by actual writes (SHOULD).** Receipt accounting, and the absence of a receipt, are compared under each branch's actual successful writes, not by sample equality with main's earlier stop. The differential probes are acceptance tests: B against the confirmed drain, a fully rendered A, an immediate cid replay, cue/spill desync with a same-session underrun and a new admission.

Echo facts are cited at echo-prismatic `4328b079`. Main's behaviour is cited at sseed-presence `c13d3cff`.

## Code review round 1 resolutions (agent_a, REBOUND 1 at `2f9983db`)

How each MUST is met. The host probe that drives each interleaving is named.

1. **Idle receive versus tag reset (MUST 1).** The idle path rechecks the ring and spill under `s_play_mux` before resetting the record. A chunk the MQTT task queued after the receive came back empty keeps its tag. Probe `r1_m1_queue_between_empty_and_reset`.
2. **Kill pending and a successor after the confirmed stop (MUST 2).** The confirmed stop no longer has a scoped-stop state of its own (`s_attr.stopped` and the scoped discard are gone). It is main's stop, so a pending `kill(A)`, a successor B and A's owed receipt follow main's code exactly. Inside main's reply gap, B is refused and A's receipt is delivered and truthful. After the gap, in the one-iteration window between the post and the flush pass, the branch matches main's own stop under the same interleaving. That window is main's audio-task global-stop race, which agent_a moved to T-8128. Probe `r1_m2_kill_pending_and_b_after_confirm` covers both cases.
3. **Coherent snapshot (MUST 3 and MUST 5).** A verdict is computed from a stamp read first under the lock and published with that stamp. Capture trusts it only while every stamp field is current and `s_reply_muted` is clear. Overlap, open, kill or completion, abandon, reconnect drop, desync, natural close and the confirmed stop all bump `inval`. Probes `r1_m3_overlap_before_republish` and `r1_m3_epoch_between_verdict_and_publish`.
4. **Silence-write failure after the confirmed stop (MUST 4).** This is main's flush pass, unchanged. The branch therefore never acks where main would not. Probe `r1_m4_silence_fail_with_kill` (differential against main's own stop under the same failure).
5. **Each onset decides from its own view (MUST 5).** `muse_duck_step` re-decides on every onset. An unprovable view resets the duck and takes main's stop. A duck continues only on the same reply with the same resume count. Every hands-free gate bypass (PTT, forced uplink, link down) also releases the duck. Unit `onset_own_view_unit` and probe `r1_m5_onset_after_gate_reset`.
6. **Underrun is not closure (MUST 6).** See section 2. Probe `r1_m6_same_gen_underrun_keeps_hold`, with a natural-close control.

**Superseded.** The confirmed-stop machinery that the MUST 2 and MUST 4 resolutions above (and their probes) describe was removed by the smaller cut. Those paths are now main's own stop block at the confirm deadline. MUST 1, 3, 5 and 6 stand.

## Smaller cut (agent_a final disposition after the `605a6cb1` review)

The delta at `605a6cb1` was sent back on adjacent orderings of the same two MUSTs. Both lived in the playback-committed confirmed-stop machinery (the request and its seq, the verdict, the NOT_HERE hold and the rejection), which carried state across writes, underruns and gate bypasses. Per agent_a's disposition (mail 01796990116435706734) that machinery is removed, with its tests and mutants.

- **Kept:** the attributable-duck predicate and coherent view, per-chunk generation tags, the onset duck, release on invalidation, silence, gate bypass and PTT, Echo resume handling, the 30 ms ramp, and main's unchanged fallback at a non-attributable onset.
- **The confirm deadline:** see section 3.
- **Tests:** `d2_deadline_is_main_stop_shifted`, a differential in which main's onset stop is moved to the tick of the branch's deadline: same stop posts, receipts, writes and queue. `d2_cue_queued_no_special_case`: a cue queued behind A at the deadline behaves as main. `deadline_after_ptt_bypass_no_stop`, `deadline_after_reply_ended_no_stop`, `deadline_during_underrun_no_stop`, and `probe_resume_before_deadline`. The model now applies the gain to the samples, so the floor and unity assertions observe real levels.
