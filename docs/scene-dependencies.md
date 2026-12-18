# Stage 19.1 — remaining scene renderer dependencies

Baseline `eb21943` with the dependency counters in this change. Measurements
are from macOS at 960×540. A guest function here means recompiled original
game logic executing on ARM. These counts do not measure API calls, time
or FPS. The iOS and multi-view paths were not exercised.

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

## Work remaining in dependency order

1. **19.2 — tree consumers.** 005548A0 (slots 13–14) bound 4,440 nonempty
   detail lists. 00554FA0 (15–16) bound 5,400 billboard lists. Their
   pointer sorts fetch native records through [24 load sites](../scripts/refresh_guest_hooks.py)
   and [TreeInput](../runtime/guest/primary_queue_audit.h). Slots 10–12
   already submit natively. Start with billboards on Rocket, then detail.
   Preserve equal-depth ordering, alpha transitions, transforms and
   material grouping. Check that the corresponding slot records still
   drain and that bridge reads disappear. A zero queue is not proof.
2. **19.3 — auxiliary consumers.** 00595000 calls the partition query at
   00595031, then reads the returned list and per-object far depths.
   00596110 calls the mixed query at 00596335 and consumes the ordered
   list including moving objects. [AuxiliaryView](../runtime/guest/auxiliary_view.h)
   publishes planes, list pointer, pairs, depths and end to guest memory.
   Move each reader before dropping its writes. Keep sector and moving
   index publication until shared readers have been checked.
3. **19.4 — RT.** See the separate developer run below. Start by adding
   off-camera nodes to a dedicated native list. Preserve pose, detached
   parts and ray-only provenance without inserting duplicates into the
   raster queues.
4. **19.5 — address dependencies.** [The producer](../runtime/guest/track_audit.h)
   still reads a 20-slot descriptor and uses guest addresses for capacity,
   mesh and transform handles. [The sorter](../runtime/guest/scene_sort.inc)
   updates guest list cursors, world and depth state. Replace synthetic
   record addresses with array indices after migrating the remaining
   consumers. Keep the gameplay pose, dynamic buffer and resource inputs
   separate from renderer-owned state.
5. **Before 19.6 — account for other submissions.** Resolve the remaining
   caller chains below, including overlays, effects and water. Retain
   compatibility entries for uncovered views and unsupported material
   cases. Model loading and the effects compiler are separate cold paths.

## Other draw ranges

The scope 21 stacks captured 162,424 accepted ranges outside the tracked
material scopes. These ranges overlap the consumers above. Symbolizing
against the exact binary found 19,882 with 005548A0 or 00554FA0 and 3,220
with 00595000 or 00596110. The other 139,322 include 129,900 DefaultStatic,
4,200 Flare, 3,240 Masked, 1,022 Color and 960 Water ranges. The six-frame
stacks show original call sites feeding native batches. They do not prove
that each range requires a separate renderer rewrite. In particular,
004B88D0 and 00552B90 can appear in the same stack. Count each stack once.

## Experimental RT

The [production selector](../runtime/render/reflection_mode.h) accepts
standard and SSR only. The macOS developer player has a distinct rendering
path. The [collector](../runtime/guest/offcamera_car_runtime.inc) enters
at 00553CA0 and calls 0054CD20 once per selected extra node. During Derby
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
python3 scripts/check_native_races.py --audit-rt --case derby
python3 scripts/scene_loop_audit.py --binary work/metal/fo2-metal "$rt_dir"/derby/session.log
```

Dependency rows are per 120-view window. Producer, auxiliary and sort rows
are cumulative. Use their final values. Ignore partial tails. Older logs
without dependency counters return null for that field.
