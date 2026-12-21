# Stage 18.13 — native race scene production

For a production player, run the race audit without any queue switches.

```sh
python3 scripts/check_native_races.py --jobs 4 --audit-loops --audit-graphics player \
  --case rocket --case stunt --case impact --case derby
python3 scripts/check_native_races.py --case garage --audit-graphics player
```

The native camera produces ordered visibility directly. The adapters
consume that order for instances, trees, vehicles and static surfaces.
The primary view skips the original per-object dispatch at 004CA1F3 and
the entire projector loop at 004CA343. Vehicle gathering reads the
registry once and validates each projector before queue publication.
The two auxiliary camera queries still publish their lists to the
remaining guest consumers.

The race audit reconciles camera visits, sector selections, moving index
writes, object dispatch, queue records, tree reads and sorted groups.
Original queue snapshots and the per-frame reference comparisons have
been removed. The generated code retains the original calls for views
outside native ownership, including the off-camera RT collector.
The detail and billboard consumers still read native records through
the address adapter. This is a boundary of the scene producer.

On macOS, Rocket, Stunt, Impact and Derby covered 3,840 primary and
6,720 auxiliary views. The producer accounted for 4,029,169 records
across 2,965,224 sorted records and 1,063,945 tree records. All four
reported zero declined bindings and zero guest material loop entries.
The garage and a separate Stunt run with SSR and pause/resume passed.
The off-camera RT population check ran during the build. These results
do not cover an RT race or an iOS device.

The following sections are historical. The comparison flags and queue
switches documented there were retired in 18.13. Use revision `5044142`
to reproduce the old comparison runs.

# Stage 18.1 — who selects the race scene?

Baseline `f0b6c5c`, macOS production player. Stage 17.22 schedules the
commands that reach the frame graph. The original game still determines
which candidates enter many of those commands. A mesh rejected before queue
insertion is invisible to the native sorter and to the graph.

## Where decisions happen

| Boundary | Original game or guest memory | Native responsibility |
| --- | --- | --- |
| Frame and view | 004C9DC0 drives the race frame. Its call at 004CA1CA enters 004C9B80. Another caller, 004CBD10, enters at 004CBF03. | [Entry hooks](../runtime/guest/arm64_guest.h) observe both functions without skipping their bodies. [observeScene](../runtime/guest/scene_capture.inc) resets capture, checks race visibility, excludes secondary views and requires one view at context+0x1bc. It reads camera+0x80, lighting and the queue pointer at context+0x1b4. |
| Candidate selection | Node flags, distance, forced LOD, model, mesh eligibility, bucket and queue capacity can all affect membership before sorting. See the worked example below. | [Track](../runtime/guest/scene_track.h) supplies static geometry and extra vegetation. [Shadow collection](../runtime/guest/scene_shadows.h) can find off-camera casters and models a subset of node LOD rules. Neither enumerates every race object for the main view. |
| Queue order | The frame still invokes specific sorters and tree passes in game order. It supplies bucket contents, depth keys and material identity. | [SceneSort](../runtime/guest/scene_sort.h) orders the supplied records and forms groups. [SceneQueues](../runtime/guest/scene_sort.inc) dispatches them, resets the consumed end pointer and mirrors scratch, world and depth state. |
| Material and object | Group records refer to meshes, matrices or palettes and live material data. Some paths can invoke guest methods. | [Reader](../runtime/guest/scene_reader.h) builds [Frame](../runtime/scene/frame.h) snapshots. [Group submission](../runtime/guest/group_submission.inc) and direct packets resolve materials, geometry, deformation and pose. Additional box tests can drop selected instances. |
| Execution | Original code can still submit independent ranges outside the group scopes. | [Submission](../runtime/scene/submission.h), [opaque ordering](../runtime/scene/opaque_order.h), [live frame graph](../runtime/render/live_frame_graph.h) and [Metal](../runtime/d3d9_metal/scene_live.inc) operate on submitted work. They have no general record of missing candidates. |

### A concrete producer before sorting

In the lifted x86 comments for `sub_0054CD20`, 0054CD2D tests bit 1 at
node+0x10. The early exit skips the entire node. The code computes two
different values from the position delta at +0xb0..+0xb8. A dot product
provides a depth key. Euclidean distance scaled by the view's +0x11c
feeds 0054DEB0 at 0054CDAF. That selector uses the table at node+0xf0,
count at +0x108 and forced index at +0x10c. With the sentinel -1 it
advances while distance exceeds each threshold. A null model exits.

For the regular branch the mesh range is model+0x30..+0x34. At 0054CE40
the loop skips meshes with bit 0x10000 at mesh+8 and uses the low byte
as a bucket. At 0054CE5C a full bucket skips the mesh. The loop writes
mesh, node+0x80, depth and flags into a 16-byte record and publishes the
new end at 0054CE7D. The driver branch uses node+0x114 for the palette.
At 0054CDDE ESI changes to the queue base. Its +0x114 and +0x118
are the end and capacity of slot 17. It publishes at 0054CE09.
The regular shadow helper accepts at most three LODs. Keep that safety
limit separate from any assumptions about other producers.

The following candidates were found by scanning the generated C for a
load of end at +4, comparison with capacity at +8, a 16-byte advance
and a store to end. These are static instruction addresses. The scan
does not establish execution frequency or prove every writer was found.

| Function | Capacity test | Publish end | Evidence in the lifted instructions |
| --- | --- | --- | --- |
| 0054CD20 | 0054CE5C | 0054CE7D | Regular node branch above |
| 005538E0 | 00553A07 | 00553A2C | Index offset by 11, zero second word |
| 005538E0 | 00553A50 | 00553A6D | Another indexed range with a populated second word |
| 005A5300 | 005A53A9 | 005A53CA | Low byte selects a 16-byte bucket |
| 005A53E0 | 005A5427 | 005A5445 | Low byte selects a 16-byte bucket |

The heuristic uses short instruction windows and does not follow register
aliases or indirect calls. The driver branch above is a known omission.
Check the queue base against the captured view before attributing a writer.
004C9B80 itself contains indirect calls at 004C9BE9, 004C9BF5, 004C9CB9
and 004C9CC6. Establish runtime targets before assigning traversal ownership.

### How far native takeover extends

The primary frame body has eight direct call sites for 00553CA0, two
each for 00554670 and 00554380, one for 00555DC0, one for trunk 00555A60
and two for leaves 00555B60. Branches determine which execute. The queue
adapter accepts slots 0–19. The four sorters dispatch material 00557060,
two-pass 00557320 or driver 00557140 groups. Trees use slots 10–12
separately. Slot 17 carries a palette descriptor in the transform field.

Three dependencies survive even when every monitored group succeeds.

* Live capture requires an eligible view, matching queue, supported slot and
  available native scene. The hook skips an original body only after successful
  takeover. Verification mode deliberately retains the original sort.
* A declined group can rebuild the guest pointer list at queue+0x140 and
  call the original pass. The material interpreter can also call guest
  methods inside a successfully handled group. Preserve state at +0x14c
  and avoid replay after any side effects. See [known risks](renderer-defects.md).
* Frame batches represent selected instances. Snapshot-local object and
  transform keys do not provide durable identity across level reloads.
  A mesh may participate in several passes or be shared by multiple nodes.

## Production sample

[Loop audit](scene-loop-audit.md) totals below include only validated
120-frame windows. Entries count visits to the five group hooks, including
native dispatch and culls. Scope 21 counts accepted ranges outside both
material scopes. It does not identify a graphics API or a fallback.

| Scenario | Frames | Entries | Ranges | Scope 21 | Last sort queues | Last sort records |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,080 | 128,803 | 241,553 | 43,090 | 11,880 | 455,670 |
| Stunt | 960 | 92,160 | 1,453,525 | 39,445 | 8,640 | 2,094,720 |
| Impact | 1,080 | 87,926 | 67,582 | 33,818 | 9,720 | 309,139 |
| Derby | 960 | 120,078 | 68,648 | 34,878 | 8,640 | 478,902 |

Across 4,080 frames there were 428,967 visits, zero guest outcomes and
zero declined ranges. All four last native sort samples reported zero
declines and zero fallback groups. Sort totals are cumulative snapshots
with their own reporting cadence. Never sum successive snapshots or
interpret records as unique objects. View counters also tick independently.
Derby reported 1,080 primary views with 960 complete loop frames. The
last samples reported no secondary, multi or invalid views. Rare paths,
split screen and all pre-queue rejection counts remain unmeasured.
Garage passed its separate frontend check with 1,683 frames and zero
graphics dispatches. It has no race windows. These runs measure coverage
only and do not close intermittent issues in the defect log.

### Reproduce

Use the production player and matching generated sources. The runner
mutes audio. Substitute the race output directory printed by the first
command for RACE_DIR.

```sh
python3 scripts/check_native_races.py --jobs 4 --audit-loops --audit-graphics player \
  --case rocket --case stunt --case impact --case derby
python3 scripts/check_native_races.py --case garage --audit-graphics player
python3 scripts/scene_producer_audit.py --generated work/gen RACE_DIR/*/session.log
python3 -m unittest discover -s tests -p '*audit*.py'
```

## Handoff to 18.2

1. Start with a read-only mirror of regular nodes at 0054CD20 before
   the flag test. Capture view, node identity with a scene generation,
   bounds, transform, model alternatives, thresholds, forced LOD and
   material references. Keep guest addresses inside the adapter. A node
   reaching this function may already have passed upstream visibility tests.
2. Compare predicted records with actual appends before any sorter clears
   a bucket. Track skips by reason, including full buckets, and compare
   ordered records per view and slot with multiplicity. Inventory unmatched
   writers, projection lists, trees, driver palettes and moving or damaged
   parts separately. Preserve the existing rendering path during comparison.
3. Before independent culling in 18.3, reconcile this mirror with the
   loaded world and dynamic object lifecycle. Exercise camera turns,
   forced LOD, distance boundaries, despawn, level reload and queue overflow.
   Require explained differences and no duplicate submissions before
   changing visibility, moving ordering decisions or removing guest calls.

## Stage 18.2 — read-only primary view mirror

[CandidateView](../runtime/scene/candidates.h) owns the camera, regular nodes,
model alternatives, meshes, material handles, per-mesh local bounds when
available, ordered draws in 20 buckets and copied driver bone matrices.
Handles are valid only within one generation. A fresh frame or view clears
the adapter's address map. No guest pointers or Metal objects are required
to inspect a completed snapshot.

[NodeMirror](../runtime/guest/node_mirror.h) observes 0054CD20 before the
original flag test. Hidden nodes, driver palettes at node+0x114 and other
views have separate counters. For regular nodes it copies all three possible
levels up to the actual count. The native selector predicts a level and
depth using the scaled camera distance, forced index and original rounding.
The adapter predicts appends using mesh flags and free capacity, then checks
each changed bucket on function exit, including ordering, all four words
and duplicate entries. The original method always executes.

At the first matching sorter the adapter reads all 20 buckets once. A draw
receives a node index only after a match by slot, address and value. The
sentinel UINT32_MAX means the game already selected the mesh and the mirror
has no verified node for it. Slot 17 uses a bone palette. The snapshot
retains duplicate draws and owns its matrices. The complete flag describes
this queue snapshot only. It cannot establish visibility of objects that
never reached the producer, or account for writes later in the frame.

The observer is opt-in. The ordinary player keeps its existing draw path.
To exercise the comparison, use the production build and run

```sh
python3 scripts/check_native_races.py --jobs 4 --mirror-nodes --audit-loops \
  --audit-graphics player --case rocket --case stunt --case impact --case derby
```

The runner checks cumulative reports every 120 primary frames. The last
sample per race gives the totals below. A record is one bucket entry,
which may be repeated across views, objects and passes.

| Scenario | Views | Regular nodes | Predicted and matched | All bucket records | Matched share |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 157,171 | 263,369 | 1,360,188 | 19.4% |
| Stunt | 960 | 29,760 | 46,080 | 2,097,600 | 2.2% |
| Impact | 960 | 109,724 | 130,221 | 430,268 | 30.3% |
| Derby | 960 | 247,476 | 321,046 | 713,258 | 45.0% |

All regular predictions matched, including depth bits and order. The
sample contained no invalid reads and all sampled regular mesh alternatives
had bounds. Levels zero and one occurred. The third level, hidden flags and
capacity skips remain outside this race sample. The synthetic check covers
a full bucket, forced level, threshold equality, malformed input, repeated
meshes, independent palette storage and mismatches.

Rocket uses the isolated repeat. The parallel run also matched all 131,965
predicted appends but missed the separate packed reset and fade checks.
The repeat captured 1,212 faded paint and 101 faded driver draws in one
report. Garage passed with the observer off.

Before enabling independent culling, identify the producers behind the
preselected draws, starting with the large Stunt population. Keep these
draws in their original order until the source, lifetime and bounds are
known. The queue share above cannot measure GPU time or whole-world coverage.

## Stage 18.3 — track visibility and vegetation

The [camera selector](../runtime/scene/track_selection.h) traverses the
same [spatial index](../runtime/scene/shadow_gather.h) as shadow gathering
with a separate camera test. It rejects whole branches using their bounds,
checks the remaining boxes individually and emits visible indices in track
table order. Small or unindexed tables use the same test on every box.
The [live track](../runtime/guest/scene_track.h) reuses the result for
resident static geometry, trunks, leaves and distant foliage. Changes to
either matrix invalidate the result. Rebuilding the track replaces the
cache. Existing material, distance, duplicate and pass ordering rules apply.

The [mirror](../runtime/guest/track_audit.h) independently enumerates the
full static table at track+0x120 with count at +0x170. This covers more
materials than the resident opaque subset. Vtable 0067D558 points at
005A5460 in slot 1. Its capacity comparison at 005A5505 uses two registers,
so the 18.1 scan missed this writer. Each 36-byte record holds a surface
reference, box center and half extents. Project the center onto camera
forward and offset by 0.9 times the projected radius, adding for mesh flag
bit 31 and subtracting otherwise. Compare the float bits against the queue
key. The low byte selects the bucket.

With the 18.2 command, each report compares indexed visibility with a
full scan of the same resident boxes. It separately matches preselected
draws to static or tree candidates by mesh, material, bucket and identity
transform. Shared counts are unique per surface and view. Duplicates and
unclassified records by slot reconcile with the remaining 18.2 total.
A box inside the camera frustum can still be suppressed by game rules.

| Case | Views | Static visible | Static queued | Static shared | Trees visible | Trees queued | Trees shared |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stunt | 960 | 998,400 | 998,400 | 998,400 | 9,600 | 0 | 0 |
| Derby | 960 | 46,522 | 46,522 | 46,522 | 91,767 | 95,364 | 86,243 |
| Impact | 1,080 | 75,829 | 75,829 | 75,829 | 135,455 | 112,748 | 103,119 |
| Rocket | 1,200 | 276,841 | 109,803 | 109,803 | 1,259,749 | 279,535 | 270,980 |

Across these 4,200 views every indexed decision agreed with the exhaustive
resident test. All 1,230,554 matched static keys agreed bit for bit. Rocket
had 167,038 additional static candidates in the frustum. Keep the game's
membership and tree LOD rules while tracing these differences. 005538E0
uses scaled depth and category-specific fade thresholds. Frustum
membership alone cannot predict tree queues or billboard substitutions.

Rocket uses the isolated repeat after the parallel run missed the reset
fade. Garage passed with the mirror off. An intermediate Impact sample
reproduced [R7](renderer-defects.md) and the final run passed.
The remaining Stunt records are concentrated in slots 1 and 6 with
727,680 and 319,680 entries. Identify those producers before replacing
queue ordering. The comparison covers only the first matching sorter
of each primary view.

## Stage 18.4 — track instances in slots 1 and 6

The primary loop reads eight-byte entries between context+0x1ac and
context+0x1a8 at 004CA1F3. It dispatches the second virtual method at
004CA26A. Type 6 entries with vtable 0067D550 reach 005A5300. These are
placed instances with their own transform and a referenced model table.
The static surface writer at 005A5460 and the regular node method at
0054CD20 remain distinct producers.

The [guest reader](../runtime/guest/instance_audit.h) samples the visible
list at the first matching sorter. It copies flags at node+0x0c, the
matrix referenced at +0x14 and the alternatives at *(node+0x1c)+0x10.
The [portable planner](../runtime/scene/track_instances.h) only requires
the normalized nodes, mesh ranges, camera and distance scale. It can
rebuild the sequence after clearing the observed buckets. The selector
uses the same distance thresholds and forced level as regular nodes.
005A5300 includes all selected meshes, even when mesh flag 0x10000 is set.

The observer compares the ordered subsequence per bucket, preserving
duplicate entries. It checks mesh, material, transform identity and
matrix, depth bits and flags. The existing --mirror-nodes command also
requires every predicted record to match and no unexplained records
in slots 1 or 6. The 18.2 unmatched count still means outside the
regular-node path. It now reconciles with instance matches, static
surfaces, trees, duplicate surface draws and remaining records by slot.

Only the comparison runs in diagnostic mode. The game still supplies
the visible list and the production queues. Interleaving across producers,
queue exhaustion and the separate caller of 005A53E0 at 00596418 remain
outside this comparison.

| Scenario | Primary views | Instances | Matches in slot 1 | Matches in slot 6 |
| --- | ---: | ---: | ---: | ---: |
| Stunt | 960 | 1,041,600 | 727,680 | 319,680 |
| Derby | 960 | 44,543 | 44,543 | 0 |
| Impact | 960 | 60,206 | 60,206 | 0 |
| Rocket | 1,080 | 114,781 | 116,576 | 32,625 |

All three LODs occurred. Every predicted record matched and slots 1 and
6 had zero unexplained draws. The table counts only the newly attributed
instance draws, excluding regular nodes and static surfaces. The final
production run passed all four races and garage with Impact run separately.
An earlier parallel Impact run reproduced [R7](renderer-defects.md)
with 8,564 and 8,597 projection inputs over 1,080 frames. Both outputs
matched their inputs. The largest remaining group in Rocket is slot 15.

## Stage 18.5 — vegetation detail and distance transitions

The primary [visible list reader](../runtime/guest/node_mirror.h) now
partitions instance and tree nodes in a single traversal. Vtable 0067B190
selects 005538E0. The [tree adapter](../runtime/guest/tree_audit.h) copies
the two categories' live settings at 0069BA70, the rounding mode and each
tree's transform, part handles and materials. The matrix begins at +0x10,
as loaded at 00598E7F. Slots 13 and 14 carry the address of the node itself.
The diagnostic snapshot follows that offset before copying the matrix.

The [portable planner](../runtime/scene/tree_lod.h) computes signed depth
along the camera's forward axis, multiplied by the camera scale. Beyond
the category limit it emits nothing. Inside that limit a tree with a
distant mesh fades between the two representations according to the
category's start, end and rate. The near and distant alpha bytes sum to
255. A missing distant mesh keeps the near parts up to the limit.

| Slots | Mesh source | Key and flags |
| --- | --- | --- |
| 10 | Trunk at +0x5c | Zero key and flags |
| 11–12 | Leaves at +0x60 | Depth and near alpha over white |
| 13–14 | Additional near mesh at +0x64 | Depth and near alpha, tree transform |
| 15–16 | Distant mesh at +0x0c | Depth and distant alpha |

The 18.2 command verifies all seven ordered sequences, including repeated
draws. It checks mesh, material, transform, depth bits, alpha and flags.
Slots 10–12 still count toward the resident tree surface totals. Only
13–16 add to the reconciliation with the 18.2 unmatched count. The planner
can rebuild these passes from the snapshot with the observed queues removed.
The comparison is diagnostic. The game still supplies the primary visible
list and executes the original queue writer. Capacity exhaustion would
appear as a mismatch. The live distant foliage extension runs later.

| Scenario | Primary views | Near only | Blended | Far only | Rejected | Draws 10–12 | Draws 13–16 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stunt | 960 | 0 | 0 | 2,880 | 3,840 | 0 | 2,880 |
| Derby | 960 | 16,232 | 31,589 | 2,782 | 0 | 95,642 | 82,192 |
| Impact | 1,080 | 925 | 58,586 | 12,106 | 0 | 119,022 | 130,203 |
| Rocket | 1,200 | 91,986 | 91,661 | 360,793 | 199 | 305,769 | 526,000 |

Across 4,200 primary views all 1,261,708 predicted draws matched, including
741,275 in slots 13–16. Only slots 4 and 17 still had unclassified records
in these runs. Garage passed with the mirror disabled.


## Stage 18.6 — projection and driver queues

At 004CA343 the primary view walks the projector registry at 008DC890
after the visible list. It calls 004C1DF0 with mask 0x3f. The
[adapter](../runtime/guest/vehicle_audit.h) copies the bounds and both
embedded mesh descriptors from each entry before sorting. The
[planner](../runtime/scene/vehicle_draws.h) computes a nonnegative depth
key and submits each part with a nonzero vertex count to slot 4 in order.
The emptyA and emptyB counters distinguish missing geometry from a
discrepancy between the plan and the populated queue.

For slot 17 the node hook snapshots the pose before 0054CD20 executes.
The selected driver level contributes every mesh up to capacity, including
duplicates and meshes with the regular suppression bit. The check compares
the ordered records and a second copy of each palette at inventory time.
Driver draws already count toward node coverage. Only slot 4 adds to
the reconciliation of unmatched records.

The race runner with --mirror-nodes now requires both queues to be exercised
and no unclassified records in any complete sample. Original writers still
run and supply the actual sort inputs. This check covers the primary view
and cannot detect objects omitted before registration or node traversal.

| Scenario | Primary views | Registered projectors | Slot 4 | Slot 17 | Bone matrices |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stunt | 960 | 1,920 | 1,920 | 960 | 10,560 |
| Derby | 1,080 | 9,720 | 17,280 | 8,640 | 95,040 |
| Impact | 960 | 8,640 | 15,360 | 3,532 | 38,852 |
| Rocket | 1,080 | 9,720 | 17,280 | 4,473 | 49,203 |

All 51,840 projection draws and 17,605 driver draws matched across 4,080
primary views. All 4,609,216 records had an identified source. Each
projector part had 4,080 empty entries in aggregate. Impact had 960
empty entries per part and 15,360 submitted records. R7 did not recur
in this run. Garage passed with the mirror disabled.

## Stage 18.7 — assemble the primary queues

[PrimaryQueues](../runtime/scene/primary_queues.h) builds 20 ordered
buckets from the camera, candidate models, surface indices, traversal
order, capacities and tree and vehicle plans. Regular models and track
instances can share a bucket with static surfaces. Replay their visits in
the order of the primary list at 004CA1F3. This preserves duplicates and
tie order for stable sorting. The builder never consults observed draws.

[PrimaryQueueAudit](../runtime/guest/primary_queue_audit.h) resolves the
visible list against the node snapshots and the static table. Before the
first sorter, compare every bucket position by mesh, material, transform
or palette handle, depth bits and flags. A missing or extra record also
invalidates the entire view. The mirror observes original writers and
still relies on the game's visibility decisions.

* `--mirror-nodes` checks the assembly while the sorter reads the game records.
* `--primary-queues` enables the mirror and sets `FO2_PRIMARY_QUEUES=1`.
  After a successful comparison the material, depth and two-pass sorts
  read reconstructed records. Only the original address span may consume
  a verified bucket, once. If verification or binding fails, the sorter
  reads game records and the race check fails.
* Tree slots 10–16 use dedicated passes outside these sorts. The test
  reconciles their counts with the native sorted total in every report.
  Materials, geometry and downstream group readers still use guest memory.
  Leave `FO2_VERIFY_SORT` unset for this experiment.

```sh
SDL_AUDIODRIVER=dummy work/venv/bin/python3 scripts/check_native_races.py \
  --jobs 4 --primary-queues --audit-loops --audit-graphics player \
  --case rocket --case stunt --case impact --case derby
```

| Scenario | Primary views | Matched records | Native sort inputs | Tree records |
| --- | ---: | ---: | ---: | ---: |
| Stunt | 960 | 2,097,600 | 2,094,720 | 2,880 |
| Derby | 960 | 632,629 | 369,980 | 262,649 |
| Impact | 960 | 478,025 | 235,060 | 242,965 |
| Rocket | 1,200 | 1,520,197 | 666,527 | 853,670 |

All 4,728,451 records matched, with 3,366,287 sorted from the host
sequences and zero declined bindings. The parallel Impact run failed
the separate projection baseline [R7](renderer-defects.md#r7--impact-projection-input-count).
Garage passed. A comparison-only Stunt control matched 2,097,600 records
with zero host sequences consumed by the sorter.
An isolated repeat of Impact passed with 15,360 projections and 469,015
matching records in 960 views, including 270,252 native sort inputs.

## Stage 18.8 — consume sorted host records

With `--primary-queues`, each sort entry retains its original index
through the stable sort passes. [SceneGroup](../runtime/guest/scene_reader.h)
uses that index to resolve the mesh, transform or pose, raw depth bits and
flags from the verified host bucket. This applies to material, depth,
two-pass and driver groups, including faded drivers. Their record readers
need no guest bucket descriptor, group list or record address.

The host buckets live through synchronous dispatch. Clear each bucket
after the last group, keeping the active bucket available to shadow
gathering. [Shadow selection](../runtime/guest/scene_shadows.h) and the
off-camera car duplicate check use the same pending records. The group
counter advances only on successful direct dispatch. The race check
requires consumed and sorted totals to agree and exercises native shadow
inputs. Comparison-only runs retain the original record readers.

The guest still populates queues for verification. The sorter checks
the guest range and updates the guest pass state, and declined groups
can still use the original addresses. Materials, vertex data, matrices
and palettes still come from game memory. Specialized tree draws retain
their own readers.

| Scenario | Primary views | Verified records | Sorted and consumed | Native shadow gathers |
| --- | ---: | ---: | ---: | ---: |
| Stunt | 960 | 2,097,600 | 2,094,720 | 960 |
| Derby | 960 | 371,623 | 193,948 | 960 |
| Impact | 960 | 409,620 | 263,638 | 960 |
| Rocket | 1,200 | 1,387,136 | 567,418 | 1,200 |

The stage 18.7 command matched 4,265,979 records. All 3,119,724
sorted records reached direct consumers and no bindings were declined.
The remaining 1,146,255 records belonged to tree slots 10–16. Garage
passed separately.
A Stunt control with only `--mirror-nodes` matched 2,097,600 records
over 960 views with zero native sorts, consumers or shadow gathers.

## Stage 18.9 — tree queue consumers

The stage 18.7 command now enables host records for all seven tree slots.
The same per-view verification and one-time range binding apply to each
pass. The comparison-only mode keeps the original readers.

* Slots 10–12 supply the trunk and two leaf passes in
  [Track::trees](../runtime/guest/scene_track.h). They read mesh handles
  directly from the verified records. Existing material, cutout, frustum
  and distant extension rules still apply. The counter includes valid
  culled inputs. It excludes extra geometry from the extension.
* Slots 13–14 feed the detail loop at 005548A0. Slots 15–16 feed the
  billboard loop at 00554FA0. [Build hooks](../scripts/refresh_guest_hooks.py)
  redirect 24 record loads, including unrolled loops and their tails.
  The original pointer sort still runs. [TreeInput](../runtime/guest/primary_queue_audit.h)
  converts each address to a checked offset into the host bucket.
  It checks the number of depth and alpha reads against the bucket size
  before crediting the pass. Mesh data, transforms and vertex generation
  still use the original game routines.

The race check reconciles each slot independently at every reporting
interval. The counters measure queue inputs before final visibility
and batching decisions.

| Scenario | Primary views | Trunks and leaves | Detail | Billboards | Other sorted inputs |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stunt | 960 | 0 | 0 | 2,880 | 2,094,720 |
| Derby | 960 | 95,650 | 47,825 | 34,386 | 194,467 |
| Impact | 960 | 103,674 | 51,837 | 63,232 | 301,400 |
| Rocket | 1,200 | 305,200 | 70,779 | 450,520 | 559,618 |

All 4,376,188 verified inputs were accounted for, including 1,225,983
tree records and 3,150,205 sorted group records. No binding was declined.
Garage passed separately. A Rocket control with only `--mirror-nodes`
matched 1,475,587 records over 1,200 views with zero native tree reads.

The original writers still supply reference records and queue ranges.
Before disabling them, provide the range and drain state independently
for the four lifted tree slots, including the empty-bucket case.

## Stage 18.10 — native primary queue production

Stage 18.12.5 made this the production default. The explicit switches
`--native-queues` and `FO2_NATIVE_QUEUES=1` still work. Use `--primary-queues` for
a separate comparison run. It still executes the game writers and
checks the 20 sequences against their output. The new mode has no
reference records and reports production and consumption separately.

The [dispatch hooks](../scripts/refresh_guest_hooks.py) at 004CA26A
and 004CA359 preserve the caller's flag updates and the three-argument
stack cleanup. The main single-camera race view bypasses five writers
when the queue, camera and object type match.

| Original method | Source | Host input |
| --- | --- | --- |
| 0054CD20 | Regular and skinned nodes | Capture transforms, model choices and poses at dispatch |
| 005A5460 | Static track | Resolve visible surface indices in traversal order |
| 005A5300 | Track instances | Gather external transforms and model tables |
| 005538E0 | Trees | Gather LOD bands, transforms and parts |
| 004C1DF0 | Projectors | Walk the registered projector list |

Before the first sorter, [TrackAudit::produce](../runtime/guest/track_audit.h)
requires all 20 guest spans to be empty. It assembles the host buckets
without inventorying any draw records. Each consumer uses the host count
and the original base as an address token. The physical guest spans remain
empty. In particular, both the emptiness test and the sort length in each
lifted foliage loop use the same host count. Each successful pass clears
its host records. The next view checks for undrained buckets.

This is an opt-in diagnostic mode. Once native production starts, a failed
binding or declined group cannot safely replay an empty guest queue.
The run stops on such failures. The original game still controls visibility,
the visit order, object flags and pass scheduling. Guest range bases,
capacities, materials and mesh data remain in use. Secondary views and
the ray tracing path retain their original producers.

```sh
SDL_AUDIODRIVER=dummy work/venv/bin/python3 scripts/check_native_races.py \
  --jobs 4 --native-queues --audit-loops --audit-graphics player \
  --case rocket --case stunt --case impact --case derby
```

| Scenario | Primary views | Bypassed writer calls | Produced | Records in sorted groups | Tree records |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stunt | 960 | 2,079,360 | 2,097,600 | 2,094,720 | 2,880 |
| Derby | 960 | 212,827 | 373,994 | 195,903 | 178,091 |
| Impact | 960 | 331,535 | 512,817 | 296,974 | 215,843 |
| Rocket | 1,200 | 1,005,151 | 1,450,494 | 570,232 | 880,262 |

Across 4,080 primary views, 3,628,873 original writer calls were skipped.
The native producer emitted 4,434,905 records. Sorted consumers accepted
3,157,829 and tree passes consumed 1,277,076, with no declined bindings.
All four races and the separate garage check passed. These runs measure
queue coverage. Frame rate and pixel equality were outside this check.

A separate `--primary-queues` control compared 4,443,491 records against
the game writers in 4,200 views across the same four scenarios. All
matched within that run. Start timing and vehicle motion vary between
runs. Stunt also passed with `--native-queues --pause`, opening the pause
menu at frame 1,122 and resuming at 1,212.

## Stage 18.11 — visibility for the primary race camera

The [scene traversal](../runtime/scene/view_traversal.h) walks the static
binary tree in child order and filters surfaces with the current sector
bitset. The dynamic pass walks the four-way tree, tests bounding spheres
and applies the projected size cutoff. Both carry the remaining frustum
plane bits down the tree. Each result contains an object and its clip mask.

The [guest adapter](../runtime/guest/scene_visibility.h) reads the planes
and sector mask after 0058AEA0 and starts the dynamic pass after 0059E240
refreshes the index. Camera setup, sector selection and index maintenance
remain in the game. With `--native-queues`, the main race view skips
0058B060 and the traversal body of 0058B830. It publishes the combined
list once for the original object flag callbacks before queue production.
Secondary cameras and split screens keep their existing paths.

With `--primary-queues`, the game builds its own list. Before dispatch,
the adapter compares length, order, object identities and clip masks for
every view. The race checker requires a visibility sample for each group
of 120 reported primary views, with separate counts for native publication
and comparison. A native run has no reference list.

Across Rocket, Stunt, Impact and Derby on macOS, the comparison run
matched 3,440,379 ordered pairs in 4,080 views. A separate native run
published 3,775,064 pairs in 4,080 views with zero invalid traversals.
Timing differs between runs. Both garage checks passed. Impact reproduced
[R7](renderer-defects.md#r7--impact-projection-input-count) in the parallel
native run. Its two programs received and emitted 7,609 and 7,642 records
in 960 views. An isolated repeat passed all checks across 1,080 views
with the same thresholds.

## Stage 18.12 — direct primary visibility dispatch

In `--native-queues` mode the main camera keeps the ordered object and
clip mask pairs in [ViewTraversal](../runtime/scene/view_traversal.h).
The guest list stays empty. The adapter updates the high-water count at
context+0x1B8 and bypasses 004CA1F3 through 004CA279. The original buffer
is still allocated for secondary views, which build their own lists.

[Dispatch](../runtime/guest/scene_capture.inc) processes each entry in
order, including repeated objects. Kinds 1 and 6 use different flag source
offsets. A dirty source with a query available suspends the host loop for
0058A870 on the original stack. The loop resumes on the same entry, packs
the updated bytes into the object flags, then captures the node. Unknown
object types stop this opt-in path. Projectors still use the separate
004CA359 hook. Off-camera shadow selection receives the same native list
even when it is empty.

The control run uses `--primary-queues` and checks each original dispatch
at 004CA258 for object, clip mask and any packed flag write. Both modes
require the number of dispatched entries to equal static plus moving
visibility. Native mode also checks the sum of all four object categories
and one completed dispatch loop per primary view.

The macOS native run processed 3,799,761 entries in 4,080 primary views,
wrote 1,857,337 flag words and requested 40,633 spatial queries. It
produced 4,789,123 queue records with zero declined bindings.
Rocket, Stunt, Impact, Derby and the separate garage passed. The parallel
control run matched 3,382,930 entries and 1,622,316 flag words in 4,200
views. Rocket missed the reset group and fade checks in that control run.
An isolated 1,200-view repeat passed both checks unchanged.

## Stage 18.13 — native ground queries during primary dispatch

When an object's flag source is dirty and the map is available, the
primary native loop now performs the ground query inline. It clears the
dirty byte and updates both channels before capturing the object. This
removes the per-query return to 0058A870 from that loop.

The [guest reader](../runtime/guest/ground_query.h) traverses the game's
static collision index for mask 8, decodes all six triangle encodings
and preserves the 512-candidate limit. The [probe](../runtime/scene/ground_probe.h)
casts down from half a unit above the pivot, selects the nearest front
face within 16 units and interpolates its UVs. The two packed channels
are sampled separately with wrap and bilinear filtering. Both fade to
255 between distances 8 and 16. A miss returns 255 for both channels.
The native path rejects a winning face without UVs, for which there is
no defined map sample. This change leaves general physics queries and
the ownership of the collision index and map in the game.

With `--primary-queues`, the hook immediately after 004CA242 checks the
dirty byte and the two sampled bytes against the original result. In
Rocket, Stunt, Impact and Derby on macOS, 22,165 queries matched across
4,080 primary views, including 557 misses. All six encodings appeared.
A separate `--native-queues` run handled 26,803 queries with 26,243 hits
in 4,080 views. Both runs passed all four races and the garage check.

## Stage 18.12.1 — primary camera and frustum

This continues the original stage 18.12 plan. The preceding ground query
work was recorded under a provisional stage 18.13 label. Removal of
comparison code is still scheduled for the original stage 18.13.

[ViewCamera](../runtime/scene/view_camera.h) takes the gameplay pose,
lens bounds, field of view and viewport dimension. It builds the inverse
rigid view, projection, combined matrix, six normalized clipping planes,
absolute coefficients and projected-size scale. Static and moving walks
use this snapshot. Native primary queue assembly and scene packets also
use its projection. The shared projection for other effects and cameras
is still maintained by the game.

In `--native-queues`, the hook at 004C9D3A skips the original projection,
scale and visibility routine. It retains sector selection (0058AEA0)
before the static walk and index maintenance (0059E240) before the moving
walk. The primary planes stay on the host. Split views and secondary
cameras retain their existing code.

In `--primary-queues`, the hook compares the temporary view and projection
before multiplication, then the combined matrix, both plane arrays and
the scale. The checker requires exactly one comparison per primary view
at each stage. It separately compares the draw projection at queue
assembly and during packet construction. All comparisons use exact float
equality. The macOS control run covered 4,080 primary views, 233,766
packet projection reads and 3,483,274 ordered visible entries without
differences across Rocket, Stunt, Impact and Derby.

Native mode prepared 4,080 cameras and dispatched 3,768,541 entries.
Both garage runs passed. Impact reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
in the parallel native run. Both projection programs emitted all 7,607
and 7,661 inputs respectively. An isolated 960-view repeat passed the
unchanged checks.

## Stage 18.12.2 — moving index bounds

The [moving index adapter](../runtime/guest/moving_index.h) reads the
dirty bitset and leaf lists maintained by gameplay. For each marked,
occupied leaf, [ViewTraversal::refit](../runtime/scene/view_traversal.h)
unions the objects' bounding spheres and calculates the center and half
extents. The first upper Z bound retains extra precision until replaced
or subtracted, matching 0059E240. Empty leaves retain their old bounds.
Object transforms, sphere membership and list links remain game-owned.

In `--native-queues`, the adapter validates the write ranges before
updating shared bounds, clearing the bitset and finally clearing the
dirty flag. Other cameras then see the same updated tree. An auxiliary
race pass may reach 0058B849 before the primary view, so that site also
uses the adapter without replacing its camera or traversal.

In `--primary-queues`, the adapter stages a prediction without writing
to the index. After 0059E240 it compares every marked 32-byte cell,
including links and empty leaves, and checks the cleared mask and flag.
The index counters include clean visits. `dirtyViews` counts visits with
the dirty flag set, `refitted` counts occupied leaves and `vacant` counts
empty leaves. Both modes require one update check per primary view plus
one per auxiliary visit.

Across Rocket, Stunt, Impact and Derby on macOS, the comparison run
checked 4,080 primary and 2,187 auxiliary visits. Of these, 3,211 had
pending updates. All 12,786 occupied and 1,376 empty marked leaves matched
byte for byte. The independent native run handled 7,200 visits, including
3,212 with pending updates, and passed all four races and the garage.
The parallel control run reproduced [R7](renderer-defects.md#r7--impact-projection-input-count)
in Impact. The two projection programs received and emitted 7,599 and
7,633 records in 960 views.
An isolated 960-view repeat passed the unchanged projection threshold
and matched all 1,920 index visits.

## Stage 18.12.3 — sector visibility

The primary camera classifies its position in the track partition and
expands the compressed visibility row into a bit per static surface.
Static traversal reads that mask directly. The guest adapter publishes
a changed mask and sector together for other consumers. The two race
camera call sites at 0058B041 and 0058B2B7 share this selection logic.
Their surrounding auxiliary camera setup and traversal remain separate.

In `--primary-queues`, every query checks the sector and the entire mask
after 0058AEA0, including cache hits. In `--native-queues`, the selector
reuses the current mask for an unchanged sector. Tracks without a table
retain the initial mask. Outside the partition all bits are set, while
a missing row inside the partition clears all bits. The audit requires
at least one selection per index visit and accounts for every request
as a missing table, a cache hit or a sector change.

On macOS, Rocket, Stunt, Impact and Derby passed in both modes, as did
the garage smoke check. The control run matched all 10,512 selections
over 4,080 primary views, including 3,600 decoded masks on Rocket.
The independent native run handled 12,600 requests over 4,200 primary
views. It retained 9,000 masks on tracks without tables, reused 3,593
cached masks on Rocket and decoded seven rows after sector changes.

## Stage 18.12.4 — auxiliary race cameras

The two callers in recomp_0023 now share the primary frustum math but
keep their own traversal storage. At 00596335 the mixed view uses the
caller's scale (128), refits the moving index and walks both trees.
At 00595031 the partition view overrides the far plane, visits overlapping
children in heap order and stores each visible surface's far depth.
A world without a partition skips that query before touching the sector
or planes. The original consumers still read the guest list and depths.

In comparison mode the adapter checks the planes, output pointer, list
end, ordered object/mask pairs and depth bytes. In native mode it checks
all destinations before copying the results and advancing the list end.
The audit reconciles mixed views with auxiliary index visits and both
kinds of query with the sector count. Empty partitions are counted apart.

Rocket, Stunt, Impact, Derby and the garage passed in both modes on macOS.
The control run matched 2,160 mixed and 4,080 partition views, including
98,067 object/mask pairs and 66,762 depths. The separate native run
published 7,320 lists with 103,193 pairs and 68,571 depths. Impact ran
the mixed view only in the native run. Neither run exercised a world
without a partition.

## Stage 18.12.5 — native race queues by default

The macOS and iOS Metal players built with `FO2_NATIVE_ONLY` now select
native race queues at startup. The existing per-view checks still apply,
including track ownership, body and tree support, and the RT exclusion.
Reference builds keep their original default. Queue selection is cached
before the first frame. Set diagnostic overrides before launching.

| Mode | Environment | Race runner |
| --- | --- | --- |
| Native | No override | No queue flag |
| Original writers and verified native consumption | `FO2_PRIMARY_QUEUES=1` | `--primary-queues` |
| Observe original queues | `FO2_MIRROR_NODES=1` | `--mirror-nodes` |
| Original queues without observation | `FO2_NATIVE_QUEUES=0` | Manual run |

Sort verification disables native consumption. Comparison and mirror
requests take precedence over native production. Normal native play
does not print the 120-view queue reports unless statistics or loop
auditing are enabled.

The following run checks native production and visibility without
setting any of the queue environment variables.

```sh
python3 scripts/check_native_races.py --jobs 4 --audit-loops --audit-graphics player \
  --case rocket --case stunt --case impact --case derby
```

On macOS this covered 4,200 main and 7,440 auxiliary views. All 4,634,611
records were accounted for, including 3,402,521 sorted records and
1,232,090 tree records. No queue binding was declined. Garage passed
separately.

Stunt with SSR used native production in all 960 sampled views. Explicit
comparison on Rocket (1,200 views) and mirror-only on Stunt (960 views)
both used the original writers with zero visibility mismatches.
