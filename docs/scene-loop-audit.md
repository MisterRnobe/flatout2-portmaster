# Stage 15.1 — original scene loops

## What the counters mean

The production player can run the original CPU material loop and still
render every resulting draw through native Metal. An empty indirect-call
inventory does not establish that the scene producer is independent of
the original engine. In particular, `attempted` in the old scene summary
starts **after** material selection. It also excludes entirely culled groups.

The audit is opt-in. Run with the matching macOS production build and
replace the directory below with the runner's first output line.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/build_macos.py --production --host-only
python3 scripts/check_native_races.py --audit-loops --audit-graphics player \
    --case rocket --case stunt --case impact --case derby
python3 scripts/scene_loop_audit.py work/production/races-XXXXXXXX/*/session.log
```

* An **entry** is an invocation of one of four functions below. The hook in
  `runtime/guest/arm64_guest.h` skips the original body only after
  `fo2_scene_submitted()` succeeds. The opt-in observer in
  `runtime/guest/scene_capture.inc` classifies each entry as queued, culled
  or returned to the original body. An empty tree queue still reaches the
  original body, where a length check returns without drawing.
* A **range** is a separate call to `fo2QueueMaterialBatch` after the range
  and program have been resolved in `fo2_draw_range`. It can be accepted or
  declined. Ranges exclude direct scene packets, invalid inputs rejected
  before the call and other submission APIs. They do not measure GPU time.
  The material cleanup token tracks the enclosing 0x557060 queue slot
  across nested calls during auditing. Scope 20 is unresolved and 21 is
  outside that loop. A range outside it can still be guest-driven.
* The report uses complete windows of 120 scene boundaries with a primary
  race camera queue. It checks row totals against each window footer.
  Frontend, partial tails, other camera configurations and RT are outside
  this sample. The garage and startup movie need separate checks.
  `guest` keys are loop / slot / shader / family / blend / reason.
  4294967295 marks unreadable or absent material metadata.

## Static map

This is the historical stage 15.1 map. See the [stage 18.1 producer audit](scene-producer-audit.md)
for current queue writers, five group hooks and remaining guest decisions.

| Original entry | Function | What remains |
| --- | --- | --- |
| 0x4C9B80, 0x4C9DC0 | Camera and frame boundary | Observation only. The original code still controls the view and queue lifecycle. |
| 0x553CA0 | General sorter | Records the queue slot. Sorting and grouping still run, even for fully native groups. |
| 0x557060 | Sorted material group | Eight distinct call sites across multiple sorters. The hook recovers the slot from the first record when needed. |
| 0x555DC0 → 0x557140 | Sorted driver group | Two call sites. Ordinary drivers use native skinning. The direct driver classifier requires blend 0. |
| 0x555A60, 0x555B60 | Trunk and leaf loops | Called from 0x4CA5E8, 0x4CAF18 and 0x4CAFF8. Successful publication also consumes the queue and restores cached world state. |
| 0x5AB6E1, 0x5AD582, 0x5AD64E | Lower-level range submissions | Preserve indexed and non-indexed draw arguments. The consumer checks target, layout and state separately. |
| After 0x5AA3B2 | Postprocessing gate | Skips to 0x5AA71C only after native HDR claims the pass. See the separate POST counters. |

Call sites count unique original instruction addresses in the local lifted
sources. Several generated functions include copies of the same call.

## macOS production sample

34 complete windows, 4,080 camera frames. Counts in the last four columns
are per camera frame. Outside is a subset of ranges, with its share in
parentheses. Empty trees are a subset of original entries.

| Case | Frames | Queued entries (total) | Original entries | Empty trees | Ranges | Outside 0x557060 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 75,865 | 61.51 | 0 | 230.38 | 157.67 (68.4%) |
| Stunt | 960 | 63,360 | 13 | 3 | 1,514.09 | 1,483.09 (98.0%) |
| Impact | 960 | 56,008 | 17 | 1 | 63.34 | 47.34 (74.7%) |
| Derby | 960 | 60,779 | 17 | 1 | 60.16 | 44.16 (73.4%) |

All measured ranges were accepted. No unresolved scopes or fully culled
entries appeared. The separate player inventory reported zero indirect
graphics dispatches. All reported POST windows bypassed the original pass.
These checks cover routing. They cannot establish image parity or speedup.

* Slot 4 (shader 15, family 0, blends 5 and 6) is the common residual
  material path. ShadowProjection and Modulate each contributed eight
  ranges per frame in Rocket, Impact and Derby, one each in Stunt.
  In Impact and Derby this accounts for every nonempty original entry.
* Rocket also has 40,093 ranges in slot 7, 18,444 in slot 8, 5,715 in
  slot 5 and 3,800 in slots 1 and 2 combined. Preserve dynamic program
  selection for lamps (35,991 Lamp and 1,668 Directional). Keep the
  translucent reset case in regression runs. Blend 2 reached the original
  driver loop 100 times, with 100 Driver ranges outside the material loop.
* Stunt has 24,000 slot 8 ranges (22,080 Window and 1,920 Glass) and
  3,840 slot 7 Lamp ranges. Outside the loop, Static2x, Diffuse and Texture
  alone contribute 779, 474 and 192 ranges per frame respectively.
  Program IDs in the range records are GroupProgram values, independent
  of the original shader IDs. They do not identify the calling object.

## Migration chosen after 15.1

Start 15.2 by tracing the original callers of the three dominant outside
programs in Stunt at the range submission sites. Group by caller and
target before assigning ownership to a scene producer. For the first
bounded conversion, move both slot 4 variants together, preserving draw
order, target and state restoration. Compare captures and rerun all four
cases. Expect the corresponding original entries to disappear without
losing shadows. Keep the sorters until their queue and state side effects
are covered. Empty tree invocations alone do not justify a rendering change.

## Stage 15.2 — caller attribution and slot 4

On macOS, use the exact binary from the run before rebuilding it.

```sh
python3 scripts/scene_loop_audit.py --binary work/production/fo2 work/production/races-XXXXXXXX/*/session.log
```

With loop auditing enabled, outside ranges include six host return addresses
adjusted for ASLR. Lifted calls share a guest return sentinel. The symbolized
keys are program / color target ID / innermost to outermost host functions.
Target IDs are process-local storage identities, with zero for unknown or
unbound. Reused storage addresses can share an ID. The trace is expensive
and unsuitable for timing. Logs from 15.1 still work without caller data.

The Stunt trace identifies 1,442 ranges per camera frame on one target
through 4C9DC0 → 554380 → 557320 → 5ABA70 → (5ACF00 or 5B10C0) → 5AD450.
Static2x accounts for 776, Diffuse for 474 and Texture for 192. Rocket
also uses 557320 (110.77 ranges per frame in this sample). The camera
calls sorter 554380 with slots 19 and 6. The trace alone cannot separate
these slots. 557320 changes material fields and traverses the list in
reverse before another pass. Preserve both traversals and the state
transitions when replacing it.

For the two slot 4 variants, material_group.h now owns iteration over
passes and validated frame instances. It updates the cached transform key
before binding or resetting the world matrix. Effect setup, mesh draw and
cleanup still use the renderer's original methods. A failure before the
first callback can retain the original loop. A failure after that point
must propagate to avoid duplicate rendering. For these groups, queued in
the audit means the host loop handled the entry via material ranges, not
that a direct scene packet was constructed.

Across 4,320 complete camera frames (1,200 Rocket, 1,080 Stunt, 960
Impact and 1,080 Derby) both programs retained the baseline per-frame
counts, 27,000 accepted ranges each. No slot 4 entry fell back. In
Impact and Derby only the empty leaf queue still entered an original
body among the four monitored functions. Comparisons of the captured
Stunt and arena views showed shadows under the cars. Race timing,
vehicles and lighting vary between runs, especially in Rocket, so these
are visual checks, not pixel-exact comparisons.

## Two-pass groups (557320)

The 554380 sorter still builds groups. For slots 6 and 19 the host now
validates each sorted list using appendGroup in a separate reusable frame.
This keeps its entries out of the main camera's instance budget. The two
traversals share the pass and transform loop with slot 4 in
`runtime/guest/material_group.h`. The original renderer callbacks still
bind effects and submit geometry. The active effect determines the program
at each range. No fixed shader is inferred from a queue slot.

The material state setup at 5ACF70 maps +0x14 to blending, +0x18 to the
alpha test reference and flag bits 0x40 and 0x02 at +0x68 to alpha testing
and depth write suppression, respectively (states 27, 24, 15 and 14 in
graphics_abi.h).

| Traversal | Material state | Transform key in queue +0x14c |
| --- | --- | --- |
| Last to first | Disable blending, enable alpha test with reference 192, use the renderer's depth write setting | Publish the final key at the end of each pass |
| First to last | Restore blend mode and reference, retain alpha test and disable depth writes | Publish each changed key before binding the matrix |

The second traversal sets bit 0x02 on the current flags, including updates
made by the first traversal's callbacks. Each traversal has its own effect
pass count. Failure after the first write or callback propagates rather
than replaying the group. Merging both traversals would change depth and
blending semantics without an equivalent replacement.

The audit now counts five entry points. Scope 21 excludes both 557060 and
557320. Compare the old 557320 caller totals with the new slot 6 and 19
range totals. Raw guest-entry counts across these versions have different
denominators. The player audit checks that two-pass groups ran without
fallback and verifies the stationary Stunt program counts per camera frame.

| macOS player case | Camera frames | Host groups | Slot 6 ranges | Slot 19 ranges |
| --- | ---: | ---: | ---: | ---: |
| Stunt | 1,080 | 18,360 | 1,557,360 | 0 |
| Rocket | 1,200 | 5,215 | 96,316 | 40,616 |
| Impact | 1,080 | 3,124 | 13,196 | 0 |
| Derby | 1,080 | 3,598 | 13,036 | 0 |

All 30,297 groups ran on the host without entering the original loop.
Stunt retained exactly 776 Static2x, 474 Diffuse and 192 Texture ranges
per frame. No range was declined. Visual comparisons included the Rocket
reset, the arena grids and the Stunt start. The runs are not frame-locked
and the audit does not measure FPS gains.

## Stage 15.4 — direct packed material submission

For the supported groups in slots 4, 6 and 19 the host now handles the
material setup, texture selection, blend/depth/sampler state, declaration,
shader parameters, transform changes, geometry binding and draw ranges.
The shared traversal in `material_group.h` calls a typed sink. The packed
sink in `group_submission.inc` uses the existing material pack and producer
FIFO. Transform rows go directly to the FIFO without a guest stack frame.
The slot 4 program stays explicit. Other groups still resolve their active
program at submission, including the second traversal.

The guest boundary still reads the sorted list, wrapper type and material
layout and maintains the engine's binding caches. The resource layer still
owns the buffers. `group_geometry.h` checks resident ranges and models the
shared upload cursors. Streaming vertices are aligned when the stride
changes. Streaming indices use 16-bit units. The first upload after wrap
discards the previous contents, later uploads append. Both upload types
use the same queued resource lock and unlock services as other producers.
Do not reset these cursors between materials.

Unknown wrapper variants, additional material parameters, dirty resident
vertices and unrecognized upload layouts retain the callback path. The
decision is made for the complete group before any draw. Once submission
starts, errors propagate to prevent duplicate rendering. Register reference
runs intentionally keep the callbacks for comparison.

In an audited player run, inspect `group_routes` in the JSON report.
Each key combines the queue slot and the submission route. A queued loop
entry on its own only confirms host traversal. The player check also
requires direct submission for the observed two-pass and projection
groups, the reference projection count per frame, no declined ranges and
the three Stunt reference program counts.

| macOS production | Camera frames | Slot 4 groups | Slot 6 groups | Slot 19 groups |
| --- | ---: | ---: | ---: | ---: |
| Stunt | 960 | 1,920 | 16,320 | 0 |
| Rocket | 1,200 | 19,200 | 4,054 | 1,200 |
| Impact | 960 | 15,360 | 3,731 | 0 |
| Derby | 960 | 15,360 | 2,880 | 0 |

All 80,025 measured groups in these slots used direct submission. The
producer accepted 1,603,402 ranges across those groups. Stunt retained
the three program counts from 15.2. Captures showed the projected vehicle
shadows and translucent Rocket after reset. The arena layout and timing
vary between runs. This sample establishes routing and visual smoke
coverage only, without device performance measurements.

## Stage 15.5 — remaining vehicle groups and the faded driver

The host now visits single-pass groups in slots 1, 2, 5, 7 and 8 when
the direct scene classifier has no base color. Existing direct packets
retain priority. The packed path resolves the active program per range,
so a lamp can still switch between Lamp and Directional. Material variants
outside the supported layouts retain the original body.

For resident meshes with pending CPU changes, 5AD4DA updates a range
starting at (base vertex + minimum vertex) × stride. Validate the entire
group first. Lock only the changed range, upload it, unlock and clear the
dirty bit. A repeated entry checks the live bit before copying again.
Dynamic ring uploads retain their separate cursor logic.

The normal driver continues to use the scene skinning path. For a faded
driver (slot 17, shader 26, blend 2), 557140 provides a bone descriptor
instead of a world transform. The host snapshots the palette before
submission, transposes the view-projection and bones and sends the rows
starting at c32. It mirrors the descriptor in the object without touching
the queue's world transform cache. The existing Metal driver shader handles
skinning. Scope 17 now identifies these ranges in the audit.

The player audit checks for returns to both original material loops and
the driver loop. Rocket also requires faded paint and driver coverage.
A Rocket run produced 1,000 projection entries and 960 modulation entries
in one 120-frame window. The projection check now matches each program to
its observed input count and enforces the prior minimum per program.

Across 4,200 complete macOS camera frames (1,200 Rocket, 960 Stunt,
960 Impact, 1,080 Derby), the newly covered slots submitted 86,103 packed
groups and 119,931 ranges. Rocket exercised 78,423 of these groups and
Stunt 7,680. Impact and Derby exercised the existing paths. Rocket
submitted 1,313 faded paint ranges and 101 faded driver ranges. Both
Lamp and Directional occurred. No measured range was declined and there
were no material or driver fallbacks. The remaining observed original
entries were empty tree queues and one nonempty leaf loop in Rocket.
Snapshots included the Rocket reset, Stunt start and arena collisions.
These runs do not establish pixel equality or device performance.

## Stage 15.6 — scene queue sorting and grouping

For the primary camera, the host now consumes four queues at their sorter
entry points. The slot number and queue address follow the original ABI.

| Entry | Ordering | Group consumer |
| --- | --- | --- |
| 553CA0 | Material key, vertex buffer, masked flags, ascending depth | 557060 |
| 555DC0 | Same order, with the driver pose descriptor preserved | 557140 |
| 554380 | Two-pass material key, descending depth | 557320 |
| 554670 | Descending depth only | 557060 |

The depth pass is stable and uses the original float bit transform.
First use in that order assigns transient material numbers in host memory.
Only consecutive records with the same material form a group. The guest
vector remains reusable by other passes. The host reserves space for the
largest group, resets its end after each group and consumes the source
queue. Two-pass rendering still resets the world and restores depth mode.
The observer still enters the existing pass hooks through callGuest.
Other sorters, secondary views and the off-camera RT path are outside
this replacement. Invalid ranges and unsupported keys keep the original
sorter. Empty tree queues return immediately. Valid tree queues with no
visible records are consumed without submitting an empty packet.

For a same-frame comparison prefix the race command above with
`FO2_VERIFY_SORT=1`. The host predicts the sorted groups and lets the
original sorter run. Each pass checks the consumer, material, length
and every record address. An unfinished prediction fails at the next
sort or camera boundary. The cumulative `[FO2 SORT]` counters cover
nonempty queues and report every 120 primary camera frames. The player
audit requires records, zero declined sorts and zero guest loop entries.

Across Rocket, Stunt, Impact and Derby on macOS, the native run processed
38,964 nonempty queues containing 3,069,777 records in 4,080 complete
camera frames. No sort declined and no audited pass returned to its
original body. The four passing comparison runs checked 3,191,701 records.
The initial Impact comparison also matched order but failed the existing
projection coverage minimum. In window 7 the two programs received 887
and 942 inputs against a minimum of 960 each. All inputs were submitted.
The repeat passed with the same threshold. Race positions and collisions
vary between runs. The same-frame comparison checks order and grouping,
not pixels or frame rate. The fully culled leaf case is covered by a
synthetic test. The rare nonempty leaf fallback from 15.5 was not reproduced.

## Stage 15.7 — producer-owned lists and geometry writes

The four primary sorters hand each consumer a synchronous view into the
sorted entries. SceneGroup validates the source queue and each record
before capture. The view expires on return. No pointers to the plan are
queued for rendering. The producer preserves the material audit scope,
world cache and depth restore. Only a declined group materializes the
original pointer vector and enters the guest pass, skipping a duplicate
capture. Original callers and sort verification still read the guest list.
The player audit checks cumulative direct and fallback group counts.

Packed deformations and ring uploads use fo2UploadGroupGeometry. It checks
bounds and lock ownership, maintains any existing readable guest mirror,
tracks the revision and hands the bytes to the render FIFO. This avoids
creating a guest mirror just to perform the write. Buffer handles and ring
cursors are still shared with original code. Other producers still lock
buffers. Run the production player with `--metal-check-memory` to exercise
out-of-bounds writes, discard, partial updates, source reuse and handle
retirement with and without a mirror.

The macOS audit covered 4,200 primary frames across Rocket, Stunt, Impact
and Derby, with 437,977 groups dispatched directly and zero fallbacks from
the four sorters. The sorted lists held 3,210,614 entries. No audited
loop or range was declined. In an intermediate run before direct writes,
Impact missed the projection coverage floor in one window. The final
four-case run passed the original thresholds. The reported buffer locks
per frame changed from 82.0 to 49.8 in Rocket, 55.0 to 51.0 in Stunt,
68.8 to 42.7 in Impact and 67.4 to 34.4 in Derby. These are separate
runs with different player positions and collisions. The groupWrites
counter measures direct uploads independently from lock counts.

Forcing the original driver loop with FO2_SCENE_DRIVERS=0 exposed a
separate rejection of opaque drivers with depth writes and no blending
in both sort modes. The driver shader now accepts that state as well
as faded drivers with blending and no depth writes. Both require alpha
testing off. A forced Rocket run exercised 6,232 fallback groups in
1,200 frames with zero strict draw rejections. This diagnostic intentionally
uses the original pass and is separate from the direct group totals.

## Stage 15.8 — native geometry ownership

The synchronous and asynchronous player paths create vertex and index
storage through `backendAllocateGeometry`. Its inputs are byte size, index
width (0, 2 or 4) and dynamic usage. The bridge stores each handle's
serial and guest reference count. Its lookup key is the storage address.
Querying the same binding returns the live descriptor
again, or publishes a new descriptor for the same retained storage after
the previous handle expires. These paths no longer acquire a Metal
VertexBuffer or IndexBuffer compatibility object.

The final guest release invalidates the descriptor and retires its mirror.
In threaded mode it moves the strong storage reference into the command
arena. OpRelease destroys that reference after earlier commands have used
their borrowed pointers. Stream and index bindings retain independent
references. Synchronous retirement drops the handle's reference directly.
The separate Metal compatibility API still supports its own legacy queries.
Texture and surface ownership are unchanged.

A new dynamic buffer does not allocate guest bytes until a lock requests
them. The first lock sees zeros for fresh or discarded storage. A first
read after direct writes obtains the ordered revision. The memory checks
cover a 32-bit index buffer, invalid format and size, a first read after a
direct update, and weak references before and after consuming queued
vertex and 16-bit index writes. The GPU check exercises live identity and
reacquisition after guest release.

Rocket, Stunt, Impact and Derby on macOS covered 4,200 camera frames,
381,920 directly submitted groups and 3,116,886 sorted records. There
were no audited declines or pass fallbacks. Rocket and Stunt also passed
with `--small-fifo` (1,024 commands) over 2,160 additional camera frames.
The CPU memory check passed both with default settings and with
`NFSU2_ASYNC_BUFFERS=0`. These checks do not measure peak memory or FPS.

## Stage 15.9 — texture and cube ownership

Guest texture IDs retain native image storage. A face and mip identify a
view. A weak cache gives repeated requests for a live view the same identity.
The view keeps its image alive after the texture ID is released. Pixel locks
retain their mapping until unlock or teardown, including compressed uploads.

## Stage 15.10 — attachments and readback

Render targets, depth buffers and offscreen surfaces use native surface
storage. Copies, locks and readback address the selected face and mip.
The render FIFO retains the resource until its release command executes.

## Stage 15.11 — programs, layouts and state

The bridge creates native shader storage, vertex declarations and recorded
state directly. Guest queries can retrieve the original shader bytes and
declaration elements. Prepared race materials did not create guest shaders
or state blocks in the four runs below. The Metal checks exercise these
paths separately, including partial state restore and texture bindings.

## Stage 15.12 — resource ownership audit

The player graphics audit reads cumulative [FO2 STORAGE] reports. It requires
zero legacy resource publications in every report and positive final counts
for textures, cubes, surfaces, layouts and geometry. Adapter and device
interfaces are excluded. Guest IDs and ABI conversions remain at the bridge.
The counters measure issued handles. For example, Rocket issued 14,163
surface handles, including reacquisitions after a previous ID expired.
This count cannot be used to estimate GPU allocations.

The macOS Rocket, Stunt, Impact and Derby runs covered 4,080 camera frames,
3,184,861 sorted records and 426,152 directly submitted groups. All four
passed the storage audit with zero legacy publications and no observed
scene declines. Rocket also passed over 960 camera frames with a small FIFO
and FO2_ASYNC_SURFACE_LOCKS, FO2_ASYNC_TARGETS, NFSU2_ASYNC_TEX and
NFSU2_ASYNC_TEXTURES set to zero. CPU memory and Metal checks passed,
including 2D and cube view identity, parent retirement and readback.
These results do not establish an FPS or memory improvement on iOS.

## Stage 16.3 — packed group submission

After PackedGroup::prepare, the producer opens a scope for one sorted group.
It writes typed raster, sampler, declaration and register updates directly.
The shared GroupPacket holds ordered material runs, geometry uploads, buffer
bindings, draw ranges and material capture/restore operations. Both traversals
of a two-pass group share this scope. The consumer sees no guest addresses.

Packets inherit the current render targets and prior state. They cannot be
sorted independently. Guest-side cache updates still run in traversal order
because other producers can observe them. The generic ExecuteGroup sink
uses the existing backend functions. This changes CPU queue traffic without
merging GPU draws.

A full 1,024-step page, another FIFO operation or an arena drain seals the
current span. The next span continues in order. Separate pages for the two
frame arenas survive until the Present fence or a complete drain. Texture
replacement pins borrowed storage even when the ring is empty and the only
reader is a pending group. FO2_FIFO_BASELINE disables group collection as
well as the existing material compaction.

The player audit reports groupPackets, groupSteps, groupDraws, groupUploads
and groupMaterials over whole 120-present race windows. The material run
total includes standalone runs, command prefixes and in-group runs exactly
once. Camera window counts are reported independently. Tests cover page
growth, partial pages, two-pass order, cube texture retirement and ordering
across a standalone command. The standalone FIFO test also passed with
AddressSanitizer and UndefinedBehaviorSanitizer.

Final silent macOS checks covered 4,080 camera frames. Rocket and Stunt
opened and resumed the pause menu. Impact and Derby used --small-fifo.
All four passed with zero program mismatches and no reported drops.
Across 3,840 whole-window race presents, 147,026 groups produced 148,706
packets with 1,512,394 draws and 99,414 geometry uploads. Stunt needed
extra spans for long groups. The earlier intermittent Impact HDR failure
is tracked in [R6](renderer-defects.md#r6--intermittent-hdr-handoff-in-impact).

For a queue traffic comparison, the 16.2 Stunt capture used 2,090 ring
slots per frame. The first 16.3 run without pause used 418 with the same
56.84 KiB of material fields per frame. This comparison does not measure
total memory, frame time or iOS performance.

## Stage 16.4 — scene objects and shared submission

OpScene now carries mesh submissions, compiled object groups and single
material batches with existing bindings. This supersedes the stage 16.3
OpGroup command. GroupBuilder on the producer folds repeated keys and
overlapping parameter writes into per-object geometry, shared material
descriptions and native MaterialState slices. It distinguishes an explicit
texture unbind from inheritance across all 16 slots. Uploads and binding
capture/restore boundaries stay ordered, including boundaries without draws.

Metal resolves the objects against a private copy of the incoming pass state
and publishes the resulting state once per group. Numeric mirrors remain for
compatibility reads and restores. Targets and unspecified values still come
from the pass. Mesh shading remains specialized, individual bound batches
still use current bindings and OpDraw handles ordinary compatibility geometry.
This stage does not make all objects independently reorderable.

The player audit compares compiled objects with nonempty geometry against
submitted group draws in every complete FIFO window. It also checks for mesh
and bound batch traffic. Counts below cover whole race windows of 120 presents
each, independently of the camera audit.

| macOS run | Camera frames | Race presents | Mesh packets | Compiled draws | Bound batches |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket, pause | 1200 | 1200 | 89250 | 237141 | 115865 |
| Stunt, pause | 960 | 960 | 63324 | 1414080 | 61001 |
| Impact, small FIFO | 960 | 720 | 35526 | 21112 | 60068 |
| Derby, pause | 960 | 960 | 39019 | 26034 | 71294 |

All four runs above passed with zero program mismatches. An additional
Impact run with pause missed the projection input floor, tracked in
[R7](renderer-defects.md#r7--impact-projection-input-count).
The Metal memory and GPU checks passed, including cube texture restoration
in slot 14. The standalone material test passed under ASan and UBSan.
No device performance measurements were taken.

## Stage 16.5 — independent object resolution

See [the resolution contract](renderer-dependencies.md#stage-165--independent-object-resolution).
The silent macOS production runs covered 4,320 camera frames, with zero
declined ranges and zero reported program mismatches. The FIFO audit matched
1,732,714 grouped object descriptions to submitted ranges in 4,080 presents
from complete race windows. These counts do not measure GPU draw calls.

| Run | Camera frames | Race presents | Compiled objects | Bound batches |
| --- | ---: | ---: | ---: | ---: |
| Rocket, pause | 1200 | 1200 | 259574 | 115326 |
| Stunt, pause | 960 | 960 | 1414080 | 61005 |
| Impact, small FIFO | 1080 | 960 | 30260 | 75783 |
| Derby, small FIFO | 1080 | 960 | 28800 | 79382 |

Both Impact projection programs matched all 8,640 inputs each. R7 remains
open. CPU memory checks, the Metal check and the ASan/UBSan material FIFO
fixture passed. Performance and iOS behavior remain unmeasured.

## Stage 16.6 — single material draws

[Single-object capture](renderer-dependencies.md#stage-166--single-material-draws)
replaces the bound material route. The production macOS audit covered 4,200
camera frames. All four scenarios passed with no declines or reported
program mismatches. Across 3,960 presents in complete race windows, all
321,494 single draws supplied their stream and any required index binding.

| Run | Camera frames | Race presents | Grouped objects | Single objects | Inherited geometry |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket, pause | 1200 | 1200 | 249216 | 114481 | 0 |
| Stunt, pause | 960 | 840 | 1237320 | 54399 | 0 |
| Impact, small FIFO | 960 | 960 | 30766 | 74837 | 0 |
| Derby, small FIFO | 1080 | 960 | 28800 | 77777 | 0 |

CPU memory, Metal and the ASan/UBSan material FIFO checks passed.
These measurements cover submission and binding completeness. They do
not quantify the cost of copying constant rows or retaining resources.

An additional Stunt run with --fifo-baseline disabled grouping and material
compaction. It passed over 1,080 camera frames. Across 960 complete-window
presents, 1,478,400 single objects carried explicit geometry, with zero
grouped objects, declined ranges or program mismatches.

## Stage 16.7 — material-local sampling

[MaterialScope](renderer-dependencies.md#stage-167--material-local-textures-and-samplers)
replaces the FIFO capture/restore pair. Silent macOS production runs covered
4,200 camera frames. Each passed with zero declined ranges and zero reported
program mismatches. Across 3,960 complete-window race presents the producer
opened and closed 369,565 local selections. The audit counted 1,878,402
material draw submissions inside those selections. All four runs reported
zero captures, restores and raw draws with local bindings.

| Run | Camera frames | Race presents | Local selections | Draws in selections |
| --- | ---: | ---: | ---: | ---: |
| Rocket, pause | 1200 | 1080 | 153872 | 280621 |
| Stunt, pause | 960 | 960 | 87242 | 1459023 |
| Impact, small FIFO | 1080 | 960 | 63479 | 69905 |
| Derby, small FIFO | 960 | 960 | 64972 | 68853 |

The Stunt pause run averaged 289.3 FIFO entries per present compared with
405.7 in the 16.6 capture. The runs have different sample counts. The
comparison measures queue traffic only, excluding sampling descriptor
storage, CPU cost and GPU time.

The material FIFO fixture passed under ASan and UBSan. It checks immutable
sharing across draws, replacement after a write, explicit null bindings,
arena rollover and local overrides on grouped and single draws. Memory and
Metal checks passed, including the synchronous compatibility restore test.

The garage passed over 1,691 frontend frames including car selection.
It recorded no glass draws. An additional Stunt run with grouping disabled
passed over 1,080 camera frames. Its 960 complete-window presents included
90,240 local selections and 1,462,080 draws inside them, again with zero
captures, restores or raw draws inside selections.

## Stage 16.8 — numeric cache removal

See [float storage and measured structure sizes](renderer-dependencies.md#stage-168--float-constants-and-numeric-caches).
Four silent production runs passed over 4,200 camera frames. There were
zero declined ranges or program mismatches. Across 3,960 complete-window
race presents there were no synchronous state reads, material captures,
restores or draws inheriting geometry.

| Run | Camera frames | Race presents | Grouped objects | Single objects |
| --- | ---: | ---: | ---: | ---: |
| Rocket, pause | 1200 | 1080 | 209193 | 102080 |
| Stunt, pause | 960 | 960 | 1414080 | 61005 |
| Impact, small FIFO | 1080 | 960 | 28904 | 83099 |
| Derby, small FIFO | 960 | 960 | 34000 | 88557 |

The memory and Metal checks passed. Four C++ fixtures passed under ASan
and UBSan, including both 256-row round trips, overlapping bone and water
fields, a group upload spanning mapped and unmapped rows, and partial
state-block capture, replay and recapture. The non-production Metal adapter
also passed a syntax-only compile with the optional translator enabled.

Garage selection passed over 1,687 frontend frames. No glass draws were
reported there. The first additional Stunt register comparison had zero
mismatches but failed the harness's group FIFO expectation. Register
verification uses effectEvalMode 2 and group_submission.inc only enables
grouping in mode 1. The audit now requires zero groups and explicitly bound
single draws in verification mode while retaining the normal player check.
The repeat passed over 960 camera frames. Across all complete log windows
the comparison verified 838,139 vertex updates and 354,167 material updates
against the lifted writers with zero mismatches.

## Stage 16.9 — native drawing boundary

On macOS the production runtime, CPU resource and Metal checks passed.
The developer adapter and material drawing also compiled in syntax-only
mode. The suite ran 136 tests with one skip for a missing raw/prepared
scene capture pair. Compiler dependency checks passed for material_draw.cpp
and renderer.mm.

| Scenario | Camera frames | Race frames | Graphics dispatches during race |
| --- | ---: | ---: | ---: |
| Rocket with reset and pause | 1,200 | 1,219 | 0 |
| Stunt with pause | 1,080 | 1,081 | 0 |
| Impact with small FIFO | 1,080 | 1,083 | 0 |
| Derby with small FIFO | 960 | 995 | 0 |

All four loop audits reported zero guest loops, declined submissions and
rejection reports. Garage selection recorded 1,693 frontend frames with
zero graphics dispatches. Its eight car windows contained no glass draws.
These counters cover the observed intervals. Compatibility code remains
in the process and serves resource and state operations.

## Stage 16.10 — native target save and restore

Full 120-present race windows on macOS, with a pause for Rocket and Stunt
and a 1,024-slot FIFO for Impact and Derby. Stage 16.9 had two target
queries per race frame in each case. The runs have different lengths.

| Scene | Sampled frames | Target queries | Native pairs | Texture level queries per frame |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,080 | 0 | 1,080 | 10 |
| Stunt | 960 | 0 | 960 | 3 |
| Impact | 960 | 0 | 960 | 10 |
| Derby | 960 | 0 | 960 | 8 |

All four passed the loop audit with zero indirect graphics dispatches.
Garage passed over 1,619 frontend frames. CPU and Metal checks passed,
including restoration of a cube mip after release and an absent depth view.
The 137-test suite had one skip for a missing raw/prepared capture pair.

Two earlier Rocket runs timed out in menu navigation before any native
target restores. The automatic route now waits for at least 120 presented
frames between the second, third and fourth confirmations. A scenario
test reproduces a stalled profile transition. The subsequent full run
passed with ordinary menu timing, so the slow path was exercised only
in the scenario test.

## Stage 16.11 — transient texture targets

The macOS player used the standard reflection setting. Rocket and Stunt
included pause. Impact and Derby used the 1,024-slot FIFO. Counts cover
complete 120-present race windows of the passing runs.

| Scene | Frames | Direct texture binds | Guest level queries | Guest target queries |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,080 | 10,800 | 0 | 0 |
| Stunt | 960 | 2,880 | 0 | 0 |
| Impact repeat | 960 | 7,680 | 0 | 0 |
| Derby | 960 | 7,680 | 0 | 0 |

All 29,040 direct binds were 2D. Metal checks separately exercised cube
face 5 and 2D level 1, invalid subresources, immediate texture retirement
and release after the queued binding was consumed. Garage passed with
1,540 frontend frames. Startup still issued explicit level queries.
The suite ran 139 tests with one skip for a missing capture pair.

The first Impact run reproduced [R7](renderer-defects.md#r7--impact-projection-input-count).
Its two programs matched all 7,608 and 7,666 inputs over 960 camera frames.
Both were below the required 7,680. That run had 7,794 direct binds and
zero guest level queries. Repeating the same case passed with 7,680 inputs
per program. The input coverage threshold remains unchanged.

## Stage 16.12 — startup and scene transitions

Cumulative guest surface handle counts include startup, menu and race
through the last reported inventory window. The macOS player used a cold
surface cache and 1,024 FIFO slots for Derby and Impact, and ordinary
caching with pause for Rocket and Stunt.

| Scene | Stage 16.11 handles | Stage 16.12 handles | Direct uploads | Camera frames |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 45 | 0 | 43 | 1,200 |
| Stunt | 44 | 0 | 42 | 960 |
| Impact repeat | 44 | 0 | 42 | 960 |
| Derby | 44 | 0 | 42 | 960 |

All 169 converted uploads in the four passing runs used texture destinations.
The garage run recorded another 24 and passed over 1,697 frontend frames.
The garage has no cumulative loop inventory. Explicit descriptor queries
and whole-texture copies still occur. These counts describe guest handles
and do not measure graphics memory, loading time or FPS.

A separate Derby run of fo2-effects with FO2_VERIFY_PACKED_SURFACES and
FO2_VERIFY_STARTUP_SURFACE_CACHE compared 39 uncompressed conversions with
the original import, with zero byte mismatches. Two compressed cache hits
matched recomputation. Metal checks covered 2D and cube mip readback and
initial attachment capture. Of 141 tests, one lacked a real capture pair.

The first Impact run reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
with 7,622 and 7,680 inputs, all accounted for. The repeat matched 7,680
per program over 960 camera frames without changing the coverage threshold.

## Stage 16.13 — texture operations during loading and play

Muted macOS player runs include all complete 120-present counter windows
from startup. Impact and Derby used cold surface caches and a small FIFO.
Rocket and Stunt included pause and resume.

| Scene | Level counts | Mip dimensions | Whole-texture copies | Generic queries / copies |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 281 | 0 | 134 | 0 / 0 |
| Stunt | 242 | 0 | 271 | 0 / 0 |
| Impact | 219 | 0 | 271 | 0 / 0 |
| Derby | 219 | 0 | 271 | 0 / 0 |
| Garage | 89 | 22 | 254 | 0 / 0 |

All four race audits passed over 4,080 camera frames combined, with zero
guest loop calls and zero published surface handles. Garage covered
1,691 frontend frames. Only garage exercised dimension reads. The player
audit requires direct count reads and copies and rejects generic queries
or copies even during startup. These counters measure dispatch routing.

CPU and Metal checks passed, including invalid descriptors, out-of-range
mips and transfer readback. Compiled C fixtures exercised all four
dimension call sites with hooks enabled, declined and disabled. Of 143
tests, 142 passed and one lacked a real capture pair.

## Stage 16.14 — full and partial texture writes

The first Impact probe queued one full write and used ordered mappings for
271 more. The intro movie updates 1024×576 pixels of a 1024×1024 texture.
A full-width row path handled those writes but still left 73 ordered maps
in one Rocket run with a 320×240 menu video. Rectangular uploads now honor
both the guest pitch and the number of bytes actually written per row.

The player audit sums complete 120-present windows, including startup.
It checks matching begins and ends, no open spans at the final window,
zero generic rectangle calls, zero ordered maps and evidence of pinned
uploads. Reads count waits for prior pixels. A pinned upload can still
require an ordered read before writing. Pinned bytes include row padding
and measure cumulative payload size, not peak memory or bandwidth saved.

| macOS scenario | Pinned writes | Prior reads | Ordered maps | Arena copies |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 137 | 135 | 0 | 0 |
| Stunt | 272 | 271 | 0 | 0 |
| Garage | 279 | 255 | 0 | 0 |
| Impact | 272 | 271 | 0 | 0 |
| Derby | 272 | 271 | 0 | 0 |

Rocket and Stunt included pause and resume. Garage covered 1,691 frontend
frames. Impact and Derby used cold caches and a 1,024-command FIFO.
An intermediate Impact run reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
with 8,582 and 8,640 projection inputs. The final run matched all 8,640
inputs per program without changing the coverage threshold.

CPU memory and Metal checks passed. The Metal fixture holds the consumer
back, checks that the original span is still live, then verifies readback
after retirement. It also writes through row padding in a 2×2 rectangle
inside a 4×4 mip and checks all surrounding pixels. Compiled C tests cover
all six sites, including a declined call, error status, disabled hooks,
graphics tracing and the tail return. Of 145 tests, 144 passed and one
lacked a real capture pair.

## Stage 17.1 — render pass inventory

See [frame passes and texture dependencies](render-pass-inventory.md) for
the macOS measurements, trace commands and limits on reordering.
