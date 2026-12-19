# Stage 19.1 — remaining scene renderer dependencies

See the [architecture audit and proposed stage 20](architecture-20.md) for the status after 19.7.

Baseline `eb21943` with the dependency counters in this change. Measurements
are from macOS at 960×540. A guest function here means recompiled original
game logic executing on ARM. These counts do not measure API calls, time
or FPS. The iOS and multi-view paths were not exercised.

For the current RT path see [the 19.4 follow-up](#194-follow-up--shared-raster-producer-for-experimental-rt).

## Main race path

The producer selects the camera, traverses the scene, builds the 20 queues
and orders the records natively. Original game code still initiates the
passes and consumes some of their outputs. The original loop counter covers
only 00557060, 00557320, 00557140, 00555A60 and 00555B60. It misses both
tree loops below, the auxiliary list readers and the off-camera RT writer.

| Scenario | Primary views | Detail records | Billboard records | 32-bit tree reads | Auxiliary lists | Object/mask pairs | Depth writes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 77,389 | 465,319 | 1,782,902 | 2,400 | 65,296 | 55,182 |
| Derby | 960 | 49,370 | 74,304 | 469,762 | 1,920 | 7,800 | 0 |
| Impact | 1,080 | 30,999 | 49,892 | 304,671 | 2,160 | 5,594 | 0 |
| Stunt | 960 | 0 | 2,880 | 8,640 | 1,920 | 33,600 | 14,400 |
| Total | 4,200 | 157,758 | 592,395 | 2,565,975 | 8,400 | 112,290 | 69,582 |

The first parallel Rocket run missed both reset and fade coverage. The
table uses its passing isolated repeat with unchanged checks. The other
three rows use the parallel runs. An additional Stunt SSR run passed
960 views with the same tree counts as standard Stunt.

Of 4,621,987 produced records, 750,153 (16.2%) passed through the two
lifted tree consumers. The 438,400 direct sorted groups had zero sorter
fallbacks. The separate method callback inside
[scene capture](../runtime/guest/scene_capture.inc) ran zero times. Neither
observation establishes that the fallback is dead for other materials.

## Stage 19.2.1 — native billboard geometry

For owned slots 15 and 16, [00554FA0](../scripts/refresh_guest_hooks.py)
skips the original pointer arrays, depth sort and quad loops. The adapter
reads each mesh once, supplies the normalized camera direction and writes
the locked buffer. [BillboardBatch](../runtime/scene/billboard.h) sorts
back to front with stable ties. Its 96-byte quads use the original atlas
grid (coordinates 0 through 16), RGB and per-record alpha. Non-owned
views still execute the original code with ordinary guest memory loads.

A temporary comparison at 00555932 matched 489,468 quads byte for byte
across Rocket, Derby, Impact and Stunt. Batches divisible by four branch
directly to 00555938 and were outside this comparison. The production
build removes the comparison. It checks all batch sizes against consumed
records and reports quads per window, including those full batches.

| Scenario | Primary views | Native quads | Remaining detail word reads |
| --- | ---: | ---: | ---: |
| Rocket | 1,200 | 508,119 | 315,875 |
| Derby | 960 | 54,444 | 349,775 |
| Impact | 960 | 66,825 | 327,925 |
| Stunt | 960 | 2,880 | 0 |

Rocket is the isolated repeat after [R9](renderer-defects.md#r9--rocket-native-group-refusal).
Each row matches slots 15 + 16 exactly. All remaining word reads match
five times slots 13 + 14. At the old three reads per billboard, these
same records would have required 1,896,804 more bridge reads. This is
a count of avoided calls, not a timing comparison between races.

## Stage 19.2.2 — billboard submission

For owned queues the [entry hook](../scripts/refresh_guest_hooks.py) at
00554FC6 now rejoins at 00555A42 for descriptor cleanup. The guest still
initiates the pass. [The adapter](../runtime/guest/group_submission.inc)
resolves camera, mesh, material and shared buffer handles. It uploads
one sorted batch to the vertex ring and reuses the same indexed range for
both [pass descriptions](../runtime/scene/billboard.h). The depth-writing
pass uses threshold 192. The blended pass uses the material threshold
and disables depth writes. Both leave the source material unchanged.
The adapter resets the world key and restores depth mode 4 on completion.
Non-owned views retain the lifted code.

Parallel production macOS audit, same four cases and flags as 19.1.
All four passed in one run. The quads counter advances after both draws.

| Scenario | Primary views | Nonempty batches | Slot 15 | Slot 16 | Submitted quads |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 2,400 | 318,234 | 139,659 | 457,893 |
| Derby | 960 | 934 | 38,378 | 0 | 38,378 |
| Impact | 960 | 960 | 50,570 | 0 | 50,570 |
| Stunt | 960 | 960 | 2,880 | 0 | 2,880 |

This covers 5,254 uploads and 10,508 draws. The audit checks submission
and queue coverage. It does not compare the framebuffer pixel by pixel.

## Stage 19.2.3 — detailed foliage

Owned slots 13 and 14 bypass 005548C8 through 00554F7A. The adapter
sorts the full list by descending depth, preserving ties, then expands
up to 64 instances per batch. [Foliage geometry](../runtime/scene/billboard.h)
uses the instance matrix, width, height, per-quad color and record alpha.
Each batch uses the same ring upload and two material passes as distant
billboards. The [queue audit](../runtime/guest/primary_queue_audit.h)
retires input records after both passes. The old per-word bridge is gone.
Non-owned views retain the original loops and ordinary memory reads.

A temporary comparison before buffer unlock at 00554E5D matched all
5,469,505 reported quads byte for byte (4,641,310 in slot 13 and 828,195
in slot 14). The table shows the separate production run without the
comparison. All four parallel macOS cases passed.

| Scenario | Primary views | Slot 13 | Slot 14 | Detail batches | Detail quads |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,080 | 5,799 | 47,951 | 2,008 | 1,073,004 |
| Derby | 960 | 71,350 | 0 | 1,920 | 2,611,088 |
| Impact | 960 | 70,790 | 0 | 1,494 | 2,621,954 |
| Stunt | 960 | 0 | 0 | 0 | 0 |

All 195,890 input records were accounted for. Rocket covers both detail
slots. Stunt exercises the empty path. Logs now report detailRecords,
detailBatches and detailQuads in place of treeWords. The audit reader
continues to accept older logs.

## Stage 19.3 — auxiliary visibility readers

On the owned race path [AuxiliaryView](../runtime/guest/auxiliary_view.h)
lends synchronous read-only arrays to [both readers](../scripts/refresh_guest_hooks.py).
00595000 consumes stable descending depth order without building the two
guest stack arrays or calling 005513B0. Repeated references share the
last depth of that object. 00596110 reads fixed and moving object/mask
pairs in traversal order. At this point both drawing and object
callbacks still ran. The adapter rejects nested use and checks the consumed count before
releasing each list.

The original list descriptor still supplies capacity. The adapter no longer
publishes the planes, output pointer, pairs, depth fields or end cursor.
Sector and moving-index publication remain shared with other readers.
Non-owned and experimental RT views retain the original path.

A temporary comparison matched 70,002 sorted references and 32,401 mixed
pairs against the old consumers, including partial reporting windows.
Impact reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
during comparison (7,622 and 7,680 inputs, 15,302 outputs). All four
parallel production runs passed after removing the comparison. The table
uses completed windows only. The AUX log now reports completed reads
instead of writes. Empty results count as completed lists.

| Scenario | Completed lists | Sorted references | Mixed pairs |
| --- | ---: | ---: | ---: |
| Rocket | 2,400 | 51,484 | 12,162 |
| Derby | 960 | 0 | 0 |
| Impact | 1,920 | 0 | 6,072 |
| Stunt | 1,920 | 14,400 | 19,200 |

## Stage 19.4 — off-camera vehicles for experimental RT

The [collector](../runtime/guest/offcamera_car_runtime.inc) reads the
ordinary view before its first material sort. It excludes visible nodes
and queued world transforms, including detached parts already present.
[Draws](../runtime/guest/offcamera_draws.h) rebuilds a separate list
using the current hierarchy, camera, LOD and hidden flags. It groups by
material with a private transform cursor. Submission still uses the
renderer material callbacks for live buffers, textures and deformations.
The per-node 0054CD20 call remains only in the lifted regression fixture.
At this stage the RT branch still used the original raster producer.

A temporary comparison matched 175,747 records against the old append
path (88,000 in slot 1, 61,318 in slot 2 and 26,429 in slot 7). The
production collector no longer appends these records. During the separate
developer runs below, the audit compared all 20 ordinary queue descriptors
before and after each submission. Each completed view produced one list.

| Case | Lists | Native nodes | Submitted draws | Metal trace samples | Sampled ray-only hits |
| --- | ---: | ---: | ---: | ---: | ---: |
| Derby | 720 | 50,946 | 67,222 | 3 | 28 |
| Impact | 840 | 98,509 | 102,367 | 3 | 12 |

In new dependency logs rtNodes counts captured nodes. rtLists and rtDraws
distinguish these logs from the old guest-call counter. Metal filters the
submitted draws for tracing. Hit counts cover sampled frames only.
No detached draws appeared in the six samples. The CPU fixture checks
detached transforms, duplicate exclusion, hidden meshes and reattachment.
[R8](renderer-defects.md#r8--rt-water-mask-in-derby) remains open.

## 19.5 — indexed primary raster queues

[PrimaryQueueAudit](../runtime/guest/primary_queue_audit.h) validates mesh
and transform handles once and lends read-only views of the plan to the
consumers. The plan owns the records and the node mirror owns the handle
table until the view finishes. The 65,536-draw view limit applies independently
of guest slot capacities. Sorting stores zero-based indices. Tree passes
bind by slot before reading any guest list. Ordinary and two-pass material
groups share a local world key across groups within each sort.

The queue pointer still identifies the view at entry. Mesh, material,
pose and dynamic buffer reads, material callbacks and depth changes still
cross the adapter. Auxiliary lists have their own capacity rules. Unowned
views, including the experimental RT raster path, retain descriptor access.

Four parallel macOS production runs covered 4,200 completed views with
zero invalid views or declined sorts. Sorted and consumed counts matched
for Rocket (669,359), Stunt (2,094,720), Derby (436,281) and Impact (239,345).
Impact reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
with 7,601 and 7,633 inputs and 15,234 outputs. The isolated rerun passed
with 7,680 inputs per program and 15,360 outputs.

Developer RT checks passed for Derby and Impact, each with 960 lists in
960 frames and four Metal trace samples.

## 19.6.1 — standalone overlays and meshes

[Two entry points](../scripts/refresh_guest_hooks.py) account for the remaining
standalone submissions observed in the four player scenarios. Both use
[packed submission](../runtime/guest/group_submission.inc) synchronously
at the original call site. The adapter can decline before making changes.
Unowned views and developer RT keep the original calls.

* Scope 22 replaces the material pass loop in 005AB5D0. The game still
  fills and binds the quad buffers and resets the batch. 005AB480 and
  005AB780 share that flush. For a missing effect the adapter follows
  005AB710 and uses renderer slot 15 without modifying the material.
* Scope 23 replaces the call from 005ACF00 to 005AD450. This includes
  meshes submitted by auxiliary readers. The caller still sets up the
  active material, transforms and depth. The extra 16-byte vertex layout
  is restricted to indexed strips with format 0x42 and the Water program.
* Scope 21 retains the caller audit. The producer report sums scopes
  21–23 for comparability with the previous outside count.

| Player case | Views | Overlays | Standalone meshes | Other |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,320 | 32,731 | 9,919 | 10,764 |
| Derby | 1,080 | 32,755 | 3,116 | 4,336 |
| Impact | 960 | 24,803 | 2,635 | 3,840 |
| Stunt | 960 | 31,757 | 5,691 | 1,920 |

All four parallel macOS runs passed with zero declined ranges. Symbolizing
the remaining 20,860 ranges found only fo2_tree_pass through 005548A0
(9,696) and 00554FA0 (11,164). The player audit checks their total against
two passes per detail batch or billboard list. It also checks one Flare
and one Water (Stunt) or Masked (other races) range per camera frame.
[Stage 21.3](renderer-defects.md#r11--derby-pause-standalone-count)
accounts separately for views where pause hides the minimap.
These counts cover completed 120-view windows and exclude menus.

## 19.6.2 — native overlay buffer preparation and binding (commit ec27b10)

The [flush hook](../scripts/refresh_guest_hooks.py) now enters at 005AB5E5,
after saving registers and before the original buffer request. On owned
views the [adapter](../runtime/guest/group_submission.inc) reads the batch
from renderer + 0x1A8. It checks the material, vertex source, ring and quad
index handle before uploading up to 256 quads at 96 bytes each. It shares
stride alignment, wrap handling and the binding cache with mesh submission.
For renderer table 0067D560 the skipped method at +0x8C is 00546E20,
which only pops its argument. Both paths use the original 005AB6F3
cleanup. A decline before submission leaves the complete original path
available. No partially uploaded batch can be replayed.

The game still builds the CPU-side quads, chooses flush boundaries and
owns the shared ring descriptor. Sections 19.6.3 and 19.6.4 cover batching
and standalone mesh material setup.

The audit compares input batches, native uploads and accepted scope 22
ranges. Derby and Impact can omit flares. Before this change, the 19.5
captures had 0 Flare ranges in 1,080 Derby frames and 34 in 960 Impact
frames. The audit now compares the requested effect (renderer slot 23)
to the submitted Flare program. Since [21.2](renderer-defects.md#r10--rocket-flare-count)
each camera must also account for the original flare visibility decision.
[21.7](renderer-defects.md#217--derby-flare-intensity-verified) also
checks bright elements against uploaded flare quads in each view.
Derby, Impact and Rocket allow a dim skip only when every element was
tested and the highest intensity byte was at most 1.
Rocket permits projected-depth skips with positive draw coverage.
Stunt still requires one flare per view.

Four parallel macOS player runs had zero declined ranges. Each batch
count below matched both the upload and accepted range counts.

| Case | Camera frames | Batches | Quads | Flare inputs and draws |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 31,202 | 126,088 | 1,200 |
| Derby | 960 | 18,775 | 73,299 | 0 |
| Impact | 1,080 | 27,358 | 116,495 | 1,080 |
| Stunt | 960 | 31,800 | 313,368 | 960 |

In the stationary Stunt scenario the resource lock counter fell from
50.0 to 16.0 per frame across 960 race frames in both builds. This
counter includes other producers. The parallel tests measure coverage,
not frame time.

## 19.6.3 — native overlay batching (commit d385446)

On owned views [OverlayBatch](../runtime/scene/overlay_batch.h) holds
up to 256 quads in producer-local memory. 005AB4C0 supplies 96 bytes
per quad. 005AB510 supplies nine 32-bit words for a rectangle, UVs and
color. A temporary CPU comparison with the lifted stores at 005AB52E
through 005AB5A8 matched all 96 output bytes for 100,000 random inputs.

The next append after 256 quads submits the previous batch first.
[Entry hooks](../scripts/refresh_guest_hooks.py) also drain before each
material assignment (005AB780), scope exit (005AB480) and explicit flush
(005AB5D0). A repeated material assignment still separates batches.
The game selects materials and issues these boundaries. The native path
keeps its own count and writes no guest quad array. If validation declines
before upload, the adapter restores the array, count and cursor for the
original consumer. Unowned and developer RT views retain guest batching.

| Case | Frames | Raw quads | Rectangles | Batches |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 28,498 | 73,710 | 28,557 |
| Derby | 960 | 7,322 | 75,075 | 25,116 |
| Impact | 1,080 | 12,597 | 72,838 | 22,801 |
| Stunt | 960 | 36,731 | 276,637 | 31,801 |

All 583,408 inputs matched the uploaded quad count. All 108,275 batches
matched scope 22 ranges. The parallel Impact run reproduced
[R7](renderer-defects.md#r7--impact-projection-input-count) with 8,563
and 8,596 projection inputs and 17,159 outputs. The isolated repeat
passed with 7,680 inputs per program and 15,360 outputs.

## 19.6.4 — standalone material setup for effects and water

The [adapter](../runtime/guest/group_submission.inc) now opens supported
standalone materials via the same packed state, sampler, texture and
register setup as sorted geometry. The [entry hooks](../scripts/refresh_guest_hooks.py)
cover 005AB710 (begin), 005AB760 (select pass), 005ACF00 (draw) and
005AB740 (restore). The draw hook runs before the original transform
and depth updates. Each draw uses the current matrices, even when several
meshes share a material. The binding is local to the producer thread.
Unrecognized setups, unowned views and developer RT keep their original
material callbacks.

| macOS case | Camera frames | Native material starts and ends | Draws under a selected native pass |
| --- | ---: | ---: | ---: |
| Rocket | 1,200 | 9,487 | 8,478 |
| Derby | 960 | 4,482 | 2,691 |
| Impact | 960 | 4,133 | 2,450 |
| Stunt | 960 | 5,759 | 5,698 |
| Stunt SSR | 960 | 5,759 | 5,748 |

All final player runs matched material requests to starts and ends.
Every accepted scope 23 range had a selected native binding. The two
Stunt runs each included 960 Water ranges. The first Impact run reproduced
[R7](renderer-defects.md#r7--impact-projection-input-count) with 7,603
and 7,665 inputs and 15,268 outputs. The final run passed with 7,680
per program. Separate developer RT checks passed for Derby and Impact,
each with 720 frames, three trace samples and no native material starts.

## 19.6.5 — native standalone pass control

The [caller hooks](../scripts/refresh_guest_hooks.py) replace four complete
sequences, including water in 004CDA10. The [adapter](../runtime/guest/group_submission.inc)
checks material, mesh, program and buffers before opening a single pass.
At eight other sites the original producer still determines when geometry
is ready and when a batch ends. It writes the vertices and transforms
between native calls. The adapter selects the pass and handles submission
and restore, including empty batches and the shared pass at 00597920.
Unowned views, unsupported variants and developer RT retain compatibility
calls. This change does not replace the auxiliary object callbacks.

The player audit checks planned starts, draws and ends independently against
the material totals and scope 23. Final complete windows on macOS:

| Case | Views | Native starts and ends | Native draws | Water draws |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 9,484 | 8,677 | 0 |
| Derby | 1,080 | 5,050 | 3,197 | 0 |
| Impact | 1,080 | 4,802 | 2,909 | 0 |
| Stunt | 1,080 | 6,479 | 6,411 | 1,080 |
| Stunt SSR | 960 | 5,759 | 5,706 | 960 |

All five passed, with no scope 23 draws outside planned passes. The first
Rocket run and isolated repeat missed the separate flare expectation in [R10](renderer-defects.md#r10--rocket-flare-count).
Developer RT Derby and Impact passed with 840 views each, three and four
trace samples respectively, and zero planned passes.

## 19.3 follow-up — auxiliary object callbacks

The mixed reader in 00596110 now hands the entire visible list to
[AuxiliaryQueues](../runtime/guest/auxiliary_queues.h) before 005963C9.
It bypasses the guest cursor reset and per-object dispatch through 00596426.
The three producers are static surfaces (005A5460), current instance
models (005A53E0) and distant foliage (00553AD0). Other object kinds
remain excluded by this camera. Each bucket preserves traversal order
and stops accepting records at its own capacity. The adapter checks all
destinations before publishing records and cursors to the 20 guest
descriptors consumed by the remaining draw passes. The sorted reader
in 00595000 has no such per-object callbacks. Its geometry loop is unchanged.
Non-owned views and developer RT still use the original dispatch.

A temporary side-by-side comparison checked the end cursor and every
record byte for each bucket, including partial reporting windows.
Rocket matched 12,442 records from 12,407 inputs and Stunt matched
15,008 records from 21,440 inputs. One object can emit zero or more
meshes. The final producer audit checks that the new objects counter
equals pairs minus depths in each cumulative sample.

Final macOS runs without comparison used these complete camera windows.

| Case | Views | Mixed objects | Published records |
| --- | ---: | ---: | ---: |
| Rocket | 1,200 | 10,124 | 9,728 |
| Stunt | 960 | 19,200 | 13,440 |
| Stunt SSR repeat | 960 | 19,200 | 13,440 |
| Derby | 960 | 0 | 0 |
| Impact | 960 | 760 | 760 |

The parallel Impact run reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
with 7,622 and 7,680 projection inputs. All 15,302 outputs matched. The
isolated repeat passed but had no mixed objects. The first SSR run did
not report scenario readiness. The repeat passed, as did both developer
RT runs (960 views and four trace samples each).

## 19.4 follow-up — shared raster producer for experimental RT

The macOS developer configuration with FO2_NATIVE_SCENE=1 and
FO2_REFLECTION_MODE=rt now uses the same primary and auxiliary producers,
material groups, standalone passes, unified HDR and post gate as the
player. Earlier statements about RT using guest raster queues describe
the baseline at the time of those measurements.

[Scene capture](../runtime/guest/scene_capture.inc) invokes the off-camera
collector after primary assembly and before sorting consumes any bucket.
It excludes visible nodes and pending transforms from the native view.
The extra ray-only population still uses material callbacks to capture
live resources. Those draws never write the raster targets. Non-owned
views retain the compatibility route.

[LiveTraceScene](../runtime/render/live_trace_scene.h) snapshots current
packet vertices, indices and UVs, retaining the unjittered nativeVS
transform. Packed materials provide clip rows directly. Both sources
share the target, projection and geometry budgets. A native paint hit
shader uses current damage, normals, lighting and cube maps. Secondary
shading approximates the visible paint without local probes or cascaded
shadows. The existing 64-material limit applies across visible and
ray-only vehicles. Less important surfaces may keep only base color.
This is experimental coverage. Cutouts, windshields and unlit packets
are excluded from packet capture. The [R8](renderer-defects.md#r8--rt-water-mask-in-derby)
water mask still requires a separate visual check.

| Final macOS RT run | Views / lists | Native sorted records | Ray-only draws | Guest loop entries | Declined ranges | Trace samples |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Derby | 600 | 255,321 | 41,387 | 0 | 0 | 3 |
| Impact | 720 | 199,158 | 98,432 | 0 | 0 | 3 |

The audit checks native visibility, sort, population source, pass
coverage, post bypass and visible paint pixels as well as actual
secondary hits. The early geometry-only run with zero secondary hits
and the intermediate run with zero visible paint pixels both fail the
new checks. Final trace samples had 3,050–3,620 car pixels each.
The ordinary production player also passed Rocket, Stunt, Stunt SSR, Derby and Impact.

## 19.7 — remove raster group replay

The native sorter takes only primary buckets. It no longer reads guest
ranges, allocates a temporary pointer list or re-enters a guest pass.
A declined native group stops the view. Projection and two-pass materials
cannot retry via renderer methods. The callback sink remains in use for
extra ray-only vehicles. Views outside native ownership keep their original
sorter and observers. The historical 19.7 and 19.8 overlay commits
correspond to 19.6.2 and 19.6.3 above.

The audit checks planned groups against successful dispatches and counts
guest entries at 557060, 557140 and 557320 separately. Historical logs
retain their original methods and fallback fields. The following macOS
runs had zero guest group entries and zero declined draw ranges.

| Run | Complete views | Planned and dispatched groups |
| --- | ---: | ---: |
| Rocket | 1,200 | 212,408 |
| Stunt | 960 | 89,280 |
| Stunt SSR | 960 | 89,280 |
| Derby | 1,080 | 118,006 |
| Impact (parallel, R7 input shortfall) | 960 | 66,074 |
| Impact (isolated rerun, passed) | 960 | 74,057 |
| Derby RT | 960 | 118,643 |
| Impact RT | 960 | 76,244 |

## Other draw ranges before 19.6

The scope 21 stacks captured 162,424 accepted ranges outside the tracked
material scopes. These ranges overlap the consumers above. Symbolizing
against the exact binary found 19,882 with 005548A0 or 00554FA0 and 3,220
with 00595000 or 00596110. The other 139,322 include 129,900 DefaultStatic,
4,200 Flare, 3,240 Masked, 1,022 Color and 960 Water ranges. The six-frame
stacks show original call sites feeding native batches. They do not prove
that each range requires a separate renderer rewrite. In particular,
004B88D0 and 00552B90 can appear in the same stack. Count each stack once.

## Experimental RT baseline before 19.4

The [production selector](../runtime/render/reflection_mode.h) accepts
standard and SSR only. The macOS developer player previously used a distinct
raster path. The [collector](../runtime/guest/offcamera_car_runtime.inc) enters
at 00553CA0 and previously called 0054CD20 once per selected extra node. During Derby
it made 122,880 calls over 960 views (128 per view). The five monitored
loops recorded 89,912 guest entries. Native tree bridge counts were zero
because this path bypasses native queue ownership. Do not compare this
run to the production player as an isolated cost of ray tracing.

Four completed Metal traces contained secondary hits. The developer build
uses CPU-readable textures and does not issue production STRICT windows.
The RT test checks the actual trace after scenario readiness and the
collector, not visual correctness. See [R8](renderer-defects.md#r8--rt-water-mask-in-derby).

## Reproduce

Run from the repository root with the usual game data and lifted sources.
The runner creates isolated sessions with dummy audio. Use the first path
printed by each run for the corresponding logs. Keep the exact executable
for symbolization.

```sh
python3 scripts/build_macos.py --production --host-only
python3 scripts/check_native_races.py --jobs 4 --audit-loops --audit-graphics player \
  --case rocket --case derby --case impact --case stunt
python3 scripts/check_native_races.py --audit-loops --audit-graphics player --case rocket
python3 scripts/check_native_races.py --audit-loops --audit-graphics player --case stunt --pass-inventory ssr
python3 scripts/scene_producer_audit.py "$race_dir"/*/session.log
python3 scripts/scene_loop_audit.py --binary work/production/fo2 "$race_dir"/*/session.log
python3 scripts/build_macos.py --host-only
python3 scripts/check_native_races.py --jobs 2 --audit-rt --case derby --case impact
python3 scripts/scene_loop_audit.py --binary work/metal/fo2-metal "$rt_dir"/derby/session.log
```

Dependency rows are per 120-view window. Producer, auxiliary and sort rows
are cumulative. Use their final values. Ignore partial tails. Older logs
without dependency counters return null for that field.
