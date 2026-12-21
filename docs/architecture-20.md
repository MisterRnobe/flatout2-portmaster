# Architecture after 19.7 and the stage 20 proposal

Baseline `54e2ed6` on `codex/native-scene-renderer`. Stage 20 is a proposal.
The production player uses Metal. The remaining architectural constraint
is the order in which the game supplies passes, bindings and mutable data.
Make the inputs of each owned raster pass explicit before attempting a new
backend or changing scheduling.

## Scope and evidence

Inventory of all 847 tracked files, including 346 runtime files outside
`runtime/sdk`, 155 test files and 71 scripts. This was a structural scan
with targeted source review of the paths below. The scan also looked for
hook sites in 41 local generated game C units. Source occurrences include
conditional and reference code. They cannot establish runtime coverage.
SDK and third-party internals were outside the detailed review.

The existing macOS player passed `python3 scripts/check_renderer_dependencies.py`.
Its 10 direct libraries include Metal, MetalFX and SDL2. The check rejects
selected legacy symbols and libraries and requires the state read/write
interface. See [the checker](../scripts/check_renderer_dependencies.py).
This is a check of the available binary, without a fresh build. No new
game runs, iOS builds, network sessions or GPU timing measurements here.

## System map

| Area | Responsibility and boundary |
| --- | --- |
| [Build](../scripts/build_macos.py) and [iOS target](../ios/CMakeLists.txt) | Generated ARM code for the 32-bit game, site patches and host runtime. Both production targets select FO2_NATIVE_ONLY. macOS links the effects compiler separately and omits the lifted D3DX objects from the player. Developer and model reference binaries have different coverage. |
| [Preparation](../scripts/prepare_content.py) and [content](../runtime/content) | Build-time effects, model tables, streams, texture variants and track data. [Model resources](../runtime/guest/model_resources.inc) still use game factories and allocation. Keep validation, BFS and format recovery for uncovered assets. See [content audit](content-audit.md). |
| [Host](../runtime/host/main.cpp) and [iOS host](../runtime/host/ios_host.mm) | Window, events, controller and touch input, lifecycle and startup. [GuestBootWorker](../runtime/guest/guest_boot_worker.h) runs game startup separately. iOS exposes standard and SSR and disables experimental RT options. |
| [Game runtime](../runtime/guest/guest_runtime.cpp) and [native support](../runtime/native) | Original simulation, object lifetime and pass entry points survive recompilation. The runtime integrates guest memory, threads, files, resources, SDL audio, sockets and input. Native support includes video. Keep rendering changes out of these services and preserve pause, resume, movie, input and save behavior. |
| [Scene](../runtime/scene) and [capture](../runtime/guest/scene_capture.inc) | Native traversal, visibility, LOD, primary buckets, lighting and geometry. Original game hooks initiate work. The producer resolves game memory and material variants. |
| [Render](../runtime/render) | Typed inputs, pass declarations, resources, scheduling, uploads, geometry, material selection and trace data. Core headers avoid the guest graphics ABI. Scene and render still include each other's types. |
| [Bridge](../runtime/guest/d3d9_bridge.cpp) and [compatibility](../runtime/compat) | Translate game calls, maintain observable state, manage resources, prepare commands and resolve draws. This code still runs in production. |
| [Metal](../runtime/d3d9_metal) | Encoders, shaders, heaps, image history, shadows, HDR, water, AA, SSR, presentation and experimental tracing. [Live graph](../runtime/d3d9_metal/live_frame.inc) issues and verifies work incrementally. |

### What happens to a draw

1. [Capture](../runtime/guest/scene_capture.inc) claims a primary view only
   when the camera and track path is eligible. [PrimaryQueueAudit](../runtime/guest/primary_queue_audit.h)
   owns the live plan as well as counters. Its name understates its role.
   [SceneBucket](../runtime/guest/scene_records.h) resolves mesh and
   transform handles through a frame-local address table. The synchronous
   reader still needs game memory.
2. [SceneQueues](../runtime/guest/scene_sort.inc) sorts owned buckets and
   dispatches groups. A refusal stops the owned path. There is no guest
   list replay. Other views can still run original sorters. Mixed auxiliary
   cameras publish 16-byte records for existing consumers.
3. [Mesh submissions](../runtime/scene/submission.h) capture images and
   geometry. [Packed groups](../runtime/guest/group_submission.inc) translate
   materials and cache writes through [GroupBuilder](../runtime/guest/group_builder.h).
   Separate draws can become one-object packets. Both packet families
   use OpScene. Transfers, state updates, queries and Present have
   independent ordering requirements.
4. [Render FIFO](../runtime/guest/d3d9_render_thread.inc) uses one producer,
   one consumer and two frame arenas. A synchronous read or release can
   seal a group early. Present governs arena reuse. GPU completion in
   [renderer.mm](../runtime/d3d9_metal/renderer.mm) governs in-flight Metal
   work. These are separate lifetimes.
5. [drawMeshes and drawObjects](../runtime/compat/metal_adapter.cpp#L4168)
   read the current targets or pass state. Each object resolves against
   the same entry state. [ObjectGraph](../runtime/render/object_graph.h)
   segments at uploads and prepares up to 16 objects at once. The last
   object may publish compatibility state. The [live frame graph](../runtime/render/live_frame_graph.h)
   owns pass boundaries. Late bindings, blending order and CPU writes
   constrain rescheduling. See [stage 17](render-pass-inventory.md).

## Findings that determine the sequence

* **Pass inputs are implicit at the FIFO boundary.** In
  [GroupPacket](../runtime/compat/group_packet.h) an omitted texture
  inherits a binding and an explicit null clears it. The complete
  [ResolvedObject](../runtime/render/resolved_object.h) exists after
  resolution. Moving a packet ahead of state changes can change the
  image even with identical geometry. A mesh also depends on the active
  attachments and viewport. Preserve compatibility reads independently.
* **Avoid a full state copy per queued draw.** Local ARM64 C++17 sizes in
  bytes were 1,904 for DrawState, 4,112 for MaterialState, 6,048 for
  ResolvedObject and 104 for SceneObject, excluding referenced allocations.
  Stunt recorded 1,414,080 group draws over 960 views. Storing a complete
  resolved object for each would represent about 8.5 MiB per view before
  resource data. This is a hypothetical layout cost. Current scratch
  storage is bounded. Prefer shared pass data and compact object overrides.
* **The original ABI extends past the bridge.** [PackedGroup](../runtime/guest/group_submission.inc)
  checks function addresses and writes numeric caches. The adapter's
  State derives from [guest GraphicsState](../runtime/guest/graphics_state.h).
  Separate game-visible writes from rendering inputs. A rename or deleting
  SDK headers cannot achieve that separation.
* **Module dependencies run in both directions.** Direct quoted includes
  at baseline give eight scene-to-render and eight render-to-scene edges,
  plus seven guest-to-compat and eight compat-to-guest edges. Counts use
  unique include strings per source file before preprocessing. These are
  directory dependencies, not necessarily header cycles. Extract only
  the shared data needed by the first converted pass.
* **Three distinct failure policies remain.** An owned group can throw.
  A strict racing mesh may log a rejection and skip the packet. Outside
  strict racing a rejected mesh can set unavailable until Present.
  [Strict mode](../runtime/scene/strict.h) excludes RT. [PostGate](../runtime/scene/post_gate.h)
  can retain original postprocessing after an unseeded bypass. A successful
  enqueue alone proves neither execution nor visible pixels.
* **Coverage has gaps.** [AuxiliaryQueues](../runtime/guest/auxiliary_queues.h)
  silently accepts a full bucket without adding the record, matching
  [the existing test](../tests/scene_auxiliary_check.cpp). Count this before
  changing semantics. The primary path tracks dropped records separately.
  [Extra RT cars](../runtime/guest/offcamera_car_runtime.inc) still use
  material callbacks. The generic submit helper in scene/frame.h appears
  in a test. It is not the production entry point.

## Rechecked evidence from 19.7

Reparsed the eight saved macOS session logs listed in the [stage 19
report](scene-dependencies.md#197--remove-raster-group-replay) with
[scene_producer_audit.py](../scripts/scene_producer_audit.py). These include
the failed parallel Impact run and its isolated repeat. Count only complete
120-view windows and take the final cumulative sort row per log.

| Observation | Result | Limit |
| --- | ---: | --- |
| Camera views | 8,040 | Includes SSR and developer RT |
| Scheduled / directly dispatched sort groups | 843,992 / 843,992 | Producer groups, not GPU draws |
| Observed guest loop entries / guest group entries / declined ranges | 0 / 0 / 0 | Instrumented sites only |
| Standalone planned opens / closes | 43,401 / 43,401 | All observed opens and closes |
| Standalone planned / observed draws | 33,901 / 33,901 | Does not establish unused hooks across all game modes |
| Ray-only draws in 1,920 RT views | 153,653 | Outside the raster group counters |

Impact R7 had 7,603 and 7,633 inputs against 7,680 expected per program.
Outputs matched every input. The repeat met the baseline. Keep the failing
case. The [defect backlog](renderer-defects.md) tracks R1–R10 independently.

## Proposed stage 20 — explicit raster pass inputs

**Exit condition.** An owned mesh or material group can be executed from
its pass description, ordered resource versions and object data after
changing unrelated adapter state. Game queries still see the expected
final values. The test is equivalent output and ordered side effects.
Keep the existing FIFO and Metal graph.

| Step | Work | Acceptance |
| --- | --- | --- |
| 20.1 | Instrument pass entry and failure. Record view, slot, material, route, target, reason and the last upload sequence immediately on refusal. Count inherited fields by family, explicit clears, auxiliary overflow, HDR claims and actual seeds. | A forced rejection leaves a useful record before the 120-view window closes. Count missing inputs separately from lost outputs. Keep R6, R7, R9 and R10 reproducible without weakening thresholds. |
| 20.2 | Define a small backend-independent pass description. Start with attachments, viewport, scissor and stable resource identity. Define capture, release and invalidation on a target change, barrier, upload or Present. | Test target replacement, same-handle overwrite, aliasing, release and arena reuse. Check R1, R2 and R5 with dedicated fixtures. No guest or Metal types in the new contract. |
| 20.3 | Pilot the description on MeshScene. Compare the captured inputs with drawMeshes at the FIFO sequence point. Switch one path, then remove its live target lookup. | Changing the adapter viewport or targets after capture leaves the intended draw intact. Verify HDR seed, feedback rejection, auxiliary views and shadow passes. |
| 20.4 | Capture material defaults once per group. Apply typed overrides, including absent versus cleared bindings. Start with projection, then two-pass materials and driver palettes. | Compare resolved inputs before issuing a single draw. No duplicate draws or writes. Test R3 and R4, partial constants, pass boundaries, ordered uploads and the 16-object split. |
| 20.5 | Convert single objects, overlays, particles, water and effects. Isolate final cache publication for game reads. | No implicit adapter reads for converted routes. Preserve blend order, effect counts, fade, reset, damage, HUD, pause, frontend and movies. |
| 20.6 | Extract the shared data types and separate compatibility publication from the Metal consumer. Add a headless C++ consumer for contract tests. | Enforce allowed includes for the new modules. Compare two executions with different ambient states. Remove temporary comparison code after parity. |
| 20.7 | Verify coverage and document remaining exceptions. | Run the matrix below, report skipped cases, archive discrepancies and record memory per pass, per object and peak arena usage. |

Start with 20.1 and a single failing fixture. Do not copy the full adapter
state into the producer. When a resource depends on an earlier FIFO write,
capture its identity and sequence and resolve its contents at the ordered
consumer boundary. A compile-time backend selection can specialize how
commands are consumed. It cannot determine runtime visibility, damage,
animation or upload order.

### Verification matrix

* Use the [muted race commands](scene-dependencies.md) for Rocket reset,
  Stunt, Derby, Impact, Stunt SSR and developer RT. Repeat with a 1,024-slot
  FIFO. Keep parallel correctness runs separate from isolated timing runs.
* Check matched camera captures, including transparent body, damage,
  turbine flames, water and HUD. Compare depth, motion and HDR buffers in
  addition to final color. Keep the R8 water-mask test separate.
* Exercise auxiliary overflow, camera switches, split views, menu to race
  and back, pause, restart and resource unloading. Add host-side lifetime
  tests under sanitizers. Validate iOS lifecycle and memory on device when
  device work resumes. Until then report Apple mobile parity as unverified.
* Verify production dependencies and test both prepared and recovery
  assets. Keep the extra RT vehicle collector, original auxiliary readers,
  content repacking, another graphics backend and FPS tuning as distinct
  follow-ups. No device performance claim follows from this audit.

### Local checks during the audit

All 42 unittest cases in these six selections passed. Several compile and
run additional C++ fixtures. The iOS tests here check packaging only.

```sh
python3 scripts/check_renderer_dependencies.py
for suite in test_render_capabilities.py 'test_*audit*.py' test_material_group.py \
             test_graphics_descriptors.py test_ios_materials.py test_graphics_sites.py
do
    python3 -m unittest discover -s tests -p "$suite" || exit 1
done
```

## 20.1 results — observed pass inputs

The [pass audit](../runtime/guest/pass_audit.h) samples final packet
overrides at FIFO publication when FO2_AUDIT_LOOPS is set. Use the
[muted race commands](scene-dependencies.md) and repeat the player runs
with `--small-fifo`. The runner also sets FO2_SCENE_INVENTORY. Run
`python3 scripts/scene_producer_audit.py "$race_dir"/*/session.log`
for the per-session breakdown.

* PASS ENTRY counts mesh packets borrowing target and viewport state.
  PASS INPUTS counts group and single draws separately. The audit skips
  state-only entries and applies local sampling overrides last. Missing
  fields count even when the pass default is null or a shader ignores
  that slot. A clear is an explicit null texture. Other null bindings
  are counted under unbinds. NoSlices means no mapped property slices.
  Partial updates can still inherit individual material properties.
* The census covers 16 texture slots, two programs, layout, vertex stream
  zero, indices for indexed draws, nine raster fields and 44 sampler
  fields. It measures dependencies at the packet boundary. It cannot
  establish which fields are live in the shader or how much CPU they cost.
* HDR WINDOW reads the previous arena after the Present fence. A claim
  bypassed guest post. A seed means the native scene started post.
  Each unseeded claim also emits HDR MISS immediately at that fence.
  The parser compares packet counts with SCENE FIFO. It keeps only full
  120-claim windows for the input census, including transition windows
  in HDR totals. Auxiliary counters instead follow the camera windows.
* GROUP FAILURE is flushed before the owned sorter stops. The target is
  the producer's color storage identity (zero if unknown or empty).
  Upload is the cumulative number of published buffer, texture, surface,
  block-chain and embedded group uploads, excluding unpublished work.
  It does not indicate GPU completion. Started tracks packed group entry.

Twelve macOS runs covered the four standard races, their 1,024-slot FIFO
variants, an isolated Rocket repeat, Stunt SSR and developer Derby and
Impact RT. Totals include the [R10](renderer-defects.md#r10--rocket-flare-count)
failure. The ordinary runs preceded the refinement of driver refusal text.

| Measurement | Result |
| --- | ---: |
| Full HDR windows / frames in census | 96 / 11,520 |
| Mesh packets | 742,785 |
| Group draws / inherited layouts | 5,021,221 / 2,339,199 |
| Missing group geometry bindings (vertex and index combined) | 3,273,354 |
| Single draws / missing program, layout or geometry bindings | 923,230 / 0 |
| Explicit single texture clears | 177 |
| HDR claims / seeds / missed claims | 12,685 / 12,685 / 0 |
| Auxiliary attempts / drops | 77,773 / 0 |

For 20.2, start with shared target and viewport identity. Keep omitted and
cleared bindings distinct. The single route already captures geometry,
programs and layout in this sample. Groups need shared defaults for those
families. The overflow fixture still drops one record at capacity.

### First-view rejection check

This negative test uses an isolated Derby session with drivers disabled.
The runner must return failure and print the refusal before any complete
camera window. The injected refusal tests diagnostics only. It does not
reproduce the unknown cause of R9.

```sh
PYTHONPATH=scripts python3 - <<'PY'
from pathlib import Path
import tempfile
import check_native_races as races
folder = Path(tempfile.mkdtemp(dir=Path('work/production').resolve()))
races.CASES['derby'][1]['FO2_SCENE_DRIVERS'] = '0'
result = races.run_case('derby', Path('work/production/fo2').resolve(), folder,
                        audit_graphics='player', audit_loops=True)
log = (folder/'derby/session.log').read_text(errors='replace')
assert not result and '[FO2 LOOP WINDOW]' not in log
assert '[FO2 GROUP FAILURE] view=1 pass=00557140 slot=17' in log
assert log.index('reason=drivers-disabled') < log.index('Native group declined')
PY
```

## 20.2.1 — owned raster pass inputs

[RasterPass](../runtime/render/raster_pass.h) contains two exact image views,
viewport including the depth range, signed scissor edges and the scissor
enable bit. The header depends only on common image and view definitions.
DrawState can export and apply these fields without changing unrelated
pipeline values. The first path requires color and allows an explicit
empty depth. Unknown producer bindings must be resolved at an ordered
boundary before capture. An unknown binding must never become an empty one.

* The producer can share the last immutable snapshot across consecutive
  packets while every input and the upload sequence match. Compare view
  identity for reuse. Check the underlying allocation for conflicts using
  [aliasesImage](../runtime/render/image.h). A mip or face change splits
  the pass even when both views name the same allocation.
* The snapshot owns image identity. FIFO ordering determines pixel contents.
  Do not read a consumer-owned version on the producer or replay old passes
  across intervening writes. The upload sequence in 20.1 excludes copies
  and clears. Invalidate explicitly across those writes, barriers, unknown
  state changes, target rebinding and Present.
* Invalidation releases the cache reference. Command references remain live
  until their arena retires after the CPU fence. GPU resource reuse still
  follows backend completion. Snapshot identity is independent of the
  shortened guest descriptor.
* [The CPU fixture](../tests/raster_pass_check.cpp) exercises replacement,
  a write to the same image, sibling views, failed capture, signed scissor,
  optional depth, applying the captured state and independent arena reuse.
  It passed with AddressSanitizer and UndefinedBehaviorSanitizer.

## 20.2.2 — bridge resource lifetime checks

The [memory check](../runtime/guest/d3d9_bridge.cpp) now exercises two
render worker lifetimes. Each queues 128 alternating texture and surface
writes followed by mapped reads and rejection of conflicting operations.
Invalid raw and decoded uploads execute in a synchronous slot to observe
the exceptions without stopping the game. Weak references check retirement.

Run after a production build with the following commands.

```sh
for locks in 0 1; do
  SDL_AUDIODRIVER=dummy FO2_QUEUE_BITS=10 FO2_ASYNC_SURFACE_LOCKS=$locks \
    work/production/fo2-diagnostics --metal-check-memory || exit 1
done
SDL_AUDIODRIVER=dummy FO2_QUEUE_BITS=10 work/production/fo2-diagnostics --metal-check
```

The macOS checks passed. Separate local memory runs instrumented
d3d9_bridge.cpp and metal_adapter.cpp with ASan and TSan. The fixture
exercises the FIFO and storage APIs directly in both configurations.
It does not drive every guest lock route or establish whole-game race
freedom. See [R1, R2 and R5](renderer-defects.md) for scope.

Seven muted macOS regressions passed on the current rendering path.
Rocket, Impact, Derby and Stunt used the 1,024-slot FIFO. Stunt SSR and
the developer RT runs for Derby and Impact used the default size. The
camera audit counted 6,960 views and 615,878 direct groups with zero
observed guest loop entries and zero declined ranges. Independent Present
windows counted 7,050 HDR claims with zero misses. These runs cover
resource changes and existing rendering. They do not measure performance
or validate the future MeshScene switch.

## 20.3 — MeshScene consumes the captured pass

[Scene publication](../runtime/guest/d3d9_bridge.cpp) seals prior object
uploads and captures a RasterPass before publishing MeshScene. The producer
uses the existing retained surface bindings and viewport, plus a mirror of
the scissor rectangle and enable bit. Recording a state block leaves these
scissor values alone. Applying one marks them unknown. A single ordered
query fills only missing fields on first use, reset or loss of knowledge.
Each scene group owns the snapshot through the existing Present fence.
The material prefix and geometry window still use the same FIFO slot.

[drawMeshes](../runtime/compat/metal_adapter.cpp) validates the captured
viewport, tests texture feedback against the captured color view and sends
the captured color and depth views to the renderer. The existing full-target
restriction remains. The snapshot includes scissor and depth range for
comparison. This step does not introduce new clipping or depth behavior.
Recording guards and rejection diagnostics still use the adapter. Object
materials and individual draws remain separate work for 20.4 and 20.5.

With FO2_AUDIT_LOOPS, compare at execution after the material prefix and
stop on the first mismatch. For each completed HDR window, the race check
requires the consumer count to match producer MeshScene submissions,
including partial race windows. The offline reader accepts older captures.
The Metal unlit test changes both live attachments and the viewport after
capture, invalidates the cache, checks the original target pixel and verifies
that the draw preserved the changed state. It also checks the feedback
predicate with the original color view bound as a sampled texture.

Final muted macOS runs passed for Rocket, Stunt, Derby and Impact with
1,024 FIFO slots, plus Stunt SSR and developer RT Derby and Impact with
the default queue. Completed windows covered 473,899 mesh comparisons
with no discrepancies, one ordered initial query per run, 7,217 HDR claims
and as many seeds. Auxiliary counters reported zero drops. Stunt SSR
verified the shadow graph. See [R10](renderer-defects.md) for the earlier
Rocket run. Both memory modes, the Metal check, the CPU pass fixture
under ASan/UBSan and the dependency check passed. No device timing or
iOS validation was performed.

## 20.4.1 — projection material defaults

The [group builder](../runtime/guest/group_builder.h) marks packets with
ShadowProjection or Modulate draws. State-only packets and single draws
stay on their prior routes. At FIFO execution, after the material prefix,
[executeObjects](../runtime/guest/d3d9_render_thread.inc) captures one
immutable [MaterialDefaults](../runtime/render/resolved_object.h) per
marked packet. Its lifetime spans all graph segments, including splits at
16 objects and intervening uploads. A barrier that seals a packet starts
a new inheritance boundary. Capturing on the worker preserves command
order without a synchronous producer query.

The snapshot includes native bindings and material rows, including the
driver palette. It excludes guest handles, numeric caches and adapter
ownership tables. Resource identities are retained while buffer contents
follow ordered uploads. Only the last cumulative state is published for
compatibility. The source of inherited values is still the adapter at
packet entry. The existing diagnostic and unclassified routes remain.

FO2_AUDIT_LOOPS builds a reference on a private adapter copy before each
projection draw. It applies the compatibility setters and local sampling,
then [compares native inputs](../runtime/render/material_parity.h) before
issuing the draw once. PROJECTION ENTRY and PROJECTION PASS must agree
for each program in every completed Present window. These counts include
transitions and are independent of the slot 4 camera coverage threshold.

The CPU fixture covers changing ambient values, partial matrix overrides,
omitted and cleared textures, packet reuse, 19 draws across a capacity
split and two ordered uploads with one final publication. Explicit R3 and
R4 guest preflight and state-block investigations remain open for 20.4.

Seven passing muted macOS runs covered 44,703 ShadowProjection and 44,644
Modulate comparisons with no differences, 566,487 mesh comparisons and
7,456 HDR claims with zero misses. The four standard races used 1,024
FIFO slots. Stunt SSR and developer RT Derby and Impact used the default
size. Rocket totals use the isolated repeat. See [R10](renderer-defects.md)
for the first run. The Metal check, dependency check, 43 unit tests and
ASan/UBSan material FIFO fixture passed. No device or performance tests.

## 20.4.2 — two-pass material defaults

[Sorted buckets 6 and 19](../runtime/guest/material_group.h) walk the
objects in reverse order with the temporary alpha threshold, then in
forward order with the restored threshold and blend settings. The
producer marks the traversal explicitly. Other users of the same
programs and depth modes, including foliage batches, remain unchanged.

[The bridge](../runtime/guest/d3d9_bridge.cpp) seals the reverse packet
including any trailing restore before submitting the forward depth
change. This adds a FIFO boundary without waiting for the worker. The
second traversal sees the first packet's published values even for
setters elided by the guest cache. Each sealed packet uses one immutable
snapshot taken at ordered execution. Barriers inside a traversal retain
its direction. Group exit and packet reuse clear the tag.

With FO2_AUDIT_LOOPS, TWO PASS ENTRY counts expected objects directly
from each batch before each traversal. TWO PASS CHECK counts resolved
draws after the compatibility comparison and before issuing GPU work.
The race reader requires equal reverse and forward totals and matching
producer and consumer counts in each completed Present window. Camera
checks for slots 6 and 19 remain independent.

[The FIFO fixture](../tests/render_material_fifo_check.cpp) crosses the
16-object split in both directions, restores alpha after the last reverse
draw, inherits a partial matrix update, clears a texture on the forward
pass and checks ordinary packet reuse. It verifies 34 draws and two
publications. The traversal test separately checks both buckets and the
world cursor, including flag changes made by callbacks.

Ten muted macOS runs across seven scenarios (Rocket, Stunt, Derby, Impact,
Stunt SSR, developer RT Derby and Impact) matched 1,578,581 draws in each
direction, 708,208 mesh checks and 10,412 HDR claims and seeds. Totals
include two [Impact R7](renderer-defects.md) failures and two passing
Impact repeats. The Metal check, both memory modes, 43 unit tests, the
ASan/UBSan FIFO fixture and renderer dependency checks passed. The
traversal fixture also rejects missing blend, threshold or flag inputs
before material writes. Full packed binding refusal and state-block
coverage remain open under R3 and R4. No iOS or timing runs.

## 20.4.3 — driver palettes

Opaque slot 17 drivers already use [native skinning](../runtime/guest/scene_pose.h)
and MeshScene. During a reset, the faded driver instead uses the packed
material path. The validated [palette](../runtime/guest/driver_palette.h)
now travels with that specific draw, independently of register deduplication
and intervening FIFO barriers. A failed palette read clears the valid count.
The external draw ABI is unchanged.

[DriverPose](../runtime/render/driver_pose.h) owns the scale, transposed
view-projection and 1 to 54 complete bone matrices. The group stores poses
by index so later allocations and reuse of producer scratch cannot change
a queued object. Lighting stays independent. The native resolver skips
slices covered by the pose and applies the active matrices directly.
Compatibility storage still receives the original rows for readback,
aliased material properties and the untouched tail of shorter uploads.
This temporarily duplicates active data. No performance gain is assumed.

Both Driver and DriverMask select ordered defaults, including single
packets. A mask issued without a slot 17 descriptor uses the captured
material rows. DRIVER ENTRY counts prepared uploads separately from draws.
DRIVER CHECK counts comparisons before drawing. The race reader matches
both streams by Present window and requires actual pose coverage in Rocket.

The CPU fixture resolves 18 objects across the graph split, changes
from 54 bones to one, tests a filtered upload with no slices, retires
scratch storage, and checks packet reuse and a standalone mask. Invalid
descriptors and non-finite transforms cannot reuse an old valid count.
The Metal fixture compares the complete mask and lit driver outputs of a
two-bone snapshot against the register fixture after clearing the source.

Across 12 completed muted macOS runs, the audit matched 404 faded driver
poses with 4,444 matrices and 372 driver masks. All 12,844 HDR claims
were seeded. Totals include completed runs with R7 or R10 failures.
One additional Rocket run stopped on [R9](renderer-defects.md) before
completion and is excluded. All seven scenarios passed at least once,
including Rocket reset with both FIFO sizes. The full-image Metal check,
both memory modes, 43 unit tests, ASan/UBSan FIFO fixture and renderer
dependency check passed. No device or performance tests. R3 and R4
still need dedicated guest-side coverage.

## 20.4.4 — packed group preflight and viewport checks

PackedGroup validates the batch bounds, active device, declaration, sampled
textures, vertex and index handles and upload ranges before setting
startedGroup. The bridge shares resource resolution, writable range checks
and draw eligibility with submission. Static bindings only need a matching
resource kind. Streaming buffers must cover the ring and allow writes.

Use the current clip W until a dirty transform or a world change would
replace it. Preview those changes in first traversal order, including the
reverse start of buckets 6 and 19. This repeats transform work on the CPU.
The queue still checks the actual constants. A late exception stops the
group without replay. There is no rollback of commands already published.

The Metal check feeds a vertex buffer as an index buffer, declaration
and sampled texture, checks an ignored slot and an overrun, and compares
orthographic refusal with queue submission. The FIFO head stays fixed.
The traversal fixture also throws on draw two of the reverse pass and
checks that the first draw stays unique and the forward pass never starts.

For the negative Derby run, use the first-view rejection check above with
the following settings in place of the driver switch and check the first
group failure for slot 4, route packed and `started=0 reason=geometry`.

```python
races.CASES['derby'][1].update(
    FO2_SCENE_LIT_MATERIALS='0', FO2_SCENE_DIRECT_GLASS='0', FO2_SCENE_HUD='0',
    FO2_SCENE_CAR_SHADOWS='0', FO2_SCENE_SPRITES='0')
```

With only the first three switches disabled, the strict audit reported
draw failures outside the packed path and no group refusal. Disabling all
five reached the intended refusal on view 1.

The viewport fixture drives both deferred calls and direct hooks with
normal deferred dispatch during recording. It drains the FIFO explicitly
and checks producer reads against the live adapter for recorded, pixel,
vertex and full blocks. Target 0 resets the live viewport during recording.
Capture, apply and release all agreed. No viewport behavior change needed.

On macOS, Rocket, Stunt, Derby and Impact passed 34 audit windows with
1,024 FIFO entries. Stunt with SSR passed eight more windows and 1,396
frame plans. Both developer RT scenarios passed. The Metal check,
both surface lock modes, 43 unit tests, ASan/UBSan material FIFO fixture
and renderer dependency check passed. No device or timing runs.

## 20.5.1 — standalone material objects

After the FIFO material prefix, resolveSingle combines the ordered native
state with the producer snapshot, local sampling and optional pose. It
rejects publishing packets, embedded uploads and anything other than one
nonempty draw. SinglePacket borrows the resulting ResolvedObject for the
synchronous scene call. The graph keeps its ordering and statistics. The
classified single draw uses the complete object without consulting live
adapter fields or publishing overrides. Buffer contents still follow FIFO
uploads. The adapter supplies the inherited inputs at command entry.

FO2_AUDIT_LOOPS builds an independent reference with compatibility setters
before each draw. SINGLE CHECK counts comparisons and calls to the
unclassified path. The reader matches checks against FIFO singles per
120 Presents, including transitions. The non-RT race check requires zero
such calls in full HDR windows. Strict rejections remain separate checks.
The CPU fixture changes live state and recycles the producer page while
retaining geometry, inherited rows, explicit clears and partial updates.

| macOS run | Full HDR windows | Single draws | Unclassified |
| --- | ---: | ---: | ---: |
| Rocket, Stunt, Derby, Impact with 1,024 FIFO entries | 33 | 314,453 | 0 |
| Stunt SSR | 7 | 57,120 | 0 |
| Developer RT Derby and Impact | 14 | 130,954 | 108,960 |

All 580,620 comparisons across completed windows, including mixed
frontend and race windows, agreed. The native frontend still enters
through unclassifiedDraw. Developer RT explicitly excludes lighting,
vehicle passes and overlays in [MaterialSelector](../runtime/render/material_selector.h).
These paths still need adapter state. Preserve the RT result separately
when converting overlays and effects. The counter measures dispatch,
not visible pixels or the cost of the fallback.

The SSR audit verified 1,439 frame plans. Both builds, Metal checks,
both surface lock modes, 43 unit tests, the ASan/UBSan material FIFO
fixture and renderer dependency checks passed. No device or timing runs.

## 20.5.2 — frontend, HUD and screen effects

Material draws now use the resolved bindings, properties and range for
the native frontend graph. Scene selection runs first to preserve the
16×16 visibility pass during transitions. A successful frontend draw
needs no state publication, temporary adapter swap or translator dispatch.
Raw bound and inline commands retain their existing frontend entry point.
An unsupported material is logged in production. Only the developer
translator needs a staged state and it skips a second frontend attempt.

[MaterialSelector](../runtime/render/material_selector.h) distinguishes
a camera using RT reflections from a ray-only collection. The former can
use the native HUD, overlays, flares and visibility filters. The latter
cannot emit screen geometry. Lighting and vehicle selection keep the RT
exclusions. Tests cover typed and identified overlays, perspective reuse,
stencil, missing depth, the small target and ray-only exclusion.

SCREEN CHECK counts actual single frontend, HUD, overlay and visibility
draws per 120 Presents. Their sum plus unclassified singles cannot exceed
the independently checked FIFO singles. Non-RT runs require zero single
fallbacks across completed windows, including mixed menu and race windows.
Strict draw rejections remain a separate failure. The garage audit enables
the same input comparisons and requires native frontend activity.

| macOS run | Checked singles | Frontend | HUD | Other overlays | Visibility and filters | Unclassified |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Derby, Impact, Stunt and Rocket repeat, 1,024 FIFO entries | 366,420 | 15,147 | 101,861 | 15,641 | 30,218 | 0 |
| Garage | 70,833 | 65,859 | 0 | 0 | 0 | 0 |
| Stunt SSR with pause | 62,050 | 1,174 | 26,618 | 3,977 | 12,350 | 0 |
| Stunt with startup movies | 73,749 | 5,651 | 30,161 | 5,038 | 13,390 | 0 |
| Developer RT Derby and Impact | 160,121 | 2,659 | 41,475 | 5,405 | 7,027 | 79,920 |

The difference includes other native materials. In full HDR windows only,
RT used the translator for 72,000 of 141,620 singles (50.8%), compared
with 108,960 of 130,954 (83.2%) in 20.5.1. The runs have different frame
counts. These are command shares, not GPU costs. Remaining RT fallbacks
need a material breakdown before changing lighting or vehicle selection.

The first parallel Rocket run pressed reset but missed fade and driver
coverage. The repeat recorded 1,326 faded paint and 102 driver draws.
The combined intro and garage run decoded video but missed car coverage.
The separate garage run reached paint and diffuse materials. Stunt with
startup movies decoded over 3,900 frames and entered the race. Inspection
of Stunt captures showed the darkened start prompt and resumed countdown.
The RT Derby capture showed the HUD and minimap. Both builds, Metal
checks, both surface lock modes, 43 unit tests, ASan/UBSan common,
frontend and material FIFO fixtures and the dependency check passed.
No iOS or performance measurements.

## 20.5.3 — sprites and particle streams

[SpriteDraw](../runtime/render/sprite_draw.h) holds the selected sprite
kind, clip rows, tint, draw range and geometry for the effect graph.
The ordered pass supplies textures and blend state. Packets with Static2x,
Tinted2x, Modulate or DefaultStatic capture defaults before graph execution.
DefaultStatic can also be HUD. The selector still checks projection, layout,
texture and pipeline before dispatch. The raw developer route shares the
same strip repair helper.

Read bytes at PrepareSprite so intervening uploads retain their FIFO order.
Check stream offset, first vertex and byte count in 64 bits before accessing
the buffer. A damaged strip owns a local rebased copy. Clean strips only
copy for diagnostic capture. Fixtures exercise nonzero offsets, a late
upload, clip and tint lifetime, indexed and orthographic exclusions, invalid
ranges, untouched sources, page reuse and doubled strip connectors.

SPRITE ENTRY and SPRITE CHECK compare candidate counts every 120 Presents.
Only actual sprite dispatches contribute to the blend and strip columns.
Additive and alpha here mean additive blend operation with destination One
and InvSrcAlpha respectively. Strips count non-indexed strips, including
ones that do not need repair. These counters cannot identify individual
emitters. They include static meshes sharing sprite materials.

| macOS run | Sprites | Additive | Alpha | Strips |
| --- | ---: | ---: | ---: | ---: |
| Rocket, standard FIFO | 110,229 | 2,012 | 62,019 | 1,991 |
| Stunt, stationary | 844,446 | 1,069 | 422,191 | 1,069 |
| Stunt, driving | 648,014 | 995 | 323,513 | 1,053 |
| Stunt, SSR with pause | 749,583 | 949 | 374,728 | 949 |
| Derby | 38,070 | 42 | 22,083 | 1,184 |
| Impact | 40,319 | 228 | 23,053 | 1,421 |
| Developer RT Derby and Impact | 63,491 | 197 | 36,929 | 2,425 |

Run the moving case separately from the stationary visibility baseline.

```sh
python3 scripts/check_native_races.py --case stunt --stunt-drive --audit-loops --audit-graphics player
```

The moving test confirms the tutorial, accelerates and brakes. It checks
paired visits for the same three programs and requires changed visibility
and three captures. The original fixed-camera counts remain mandatory for
stationary Stunt. The first moving trial failed that stationary count and
reached the next tutorial prompt before capture. Earlier captures at
5.6 and 6.5 seconds showed both turbine glows, sparks and smoke. Rocket
showed flames from both exhausts, impact sparks and the reset fade.

The first four Rocket runs hit [R10](renderer-defects.md#r10--rocket-flare-count).
All requested flares were submitted. The standard FIFO repeat passed the
unchanged threshold. Both macOS builds, both lock modes, Metal checks,
43 unit tests, ASan/UBSan common, geometry, sprite quad and FIFO fixtures
and the renderer dependency check passed. No device or performance tests.

## 20.5.4 — pool water and reflection inputs

At FIFO consumption, WaterDraw snapshots geometry, wave parameters,
camera and projection from the resolved object. The draw retains both
wave maps and both cube maps with their sampler settings. Pool shading
declares all four imports. Normal replay reads only the two waves.
Physical puddles still use track geometry and their own replay inputs.
The reflection algorithm is unchanged.

Completed 120-Present windows on macOS gave the following counts.
Requests, parameter checks and successful pool draws matched in each run.

| Stone Skipping | Pool draws | Valid SSR bases |
| --- | ---: | ---: |
| Standard | 950 | 0 (disabled) |
| SSR stationary | 1,069 | 1,069 |
| SSR driving | 1,070 | 1,070 |

The full SSR traces include partial windows. For 1,083 stationary and
1,076 moving pool draws, each trace had one surface, trace and composite
per pool, two copies and both read-after-write edges for each copy.
The race check now requires those totals. Derby and Impact had no pool
draws. Both showed HDR input to the physical water depth pass. Moving
Stunt captures showed 440 and 805 water pixels changed by at least three
levels relative to the same frame's base image.

Rocket and both developer RT runs passed. RT still used 37,560 single
fallbacks in Derby and 42,400 in Impact. Standard runs had none.
The parallel Impact projection check hit [R7](renderer-defects.md#r7--impact-projection-input-count)
and passed on isolated repeat. Both macOS builds, Metal and memory checks
with both lock modes, six ASan/UBSan fixtures and renderer dependencies
passed. No device or performance measurements.

## 20.5.5 — remaining material groups and final state publication

Every ObjectPacket borrows one immutable MaterialDefaults captured at the
FIFO boundary after prefix commands. The four program flags and nullable
defaults are gone. This includes ordinary effect groups, unknown programs
and packets containing only restores or uploads. Buffer revisions still
follow upload order. Producer storage is valid through the Present fence.

ObjectGraph now orders publication after the last target write. A failed
draw cannot commit the tail ahead of later draws in the same segment.
The adapter's publishGroup applies the cumulative tail and final numeric
raster and sampler keys once, including a trailing restore with no draw.
Local sampling and pose overrides stay local. Singles never publish.
The compatibility state still supplies the initial snapshot and game
queries. Diagnostic comparisons and the developer translator still read
the adapter. Moving publication outside the Metal consumer belongs to 20.6.

GROUP CHECK compares resolved objects against the compatibility reference
and matches publications to FIFO packets, including state-only packets.
Counts cover complete 120-Present windows including transitions.

| macOS run | Group draws | Publications | Group fallbacks | Single fallbacks |
| --- | ---: | ---: | ---: | ---: |
| Derby, small FIFO | 30,572 | 24,168 | 0 | 0 |
| Impact, small FIFO | 32,584 | 24,306 | 0 | 0 |
| Rocket, small FIFO | 224,408 | 85,851 | 0 | 0 |
| Stunt, small FIFO | 1,397,877 | 41,756 | 0 | 0 |
| Stunt, SSR with pause | 1,577,583 | 47,124 | 0 | 0 |
| Stunt, startup movies | 1,518,663 | 45,364 | 0 | 0 |
| Garage | 0 | 0 | 0 | 0 |
| Developer RT Derby | 31,800 | 25,440 | 8,480 | 42,400 |
| Developer RT Impact | 34,080 | 24,110 | 8,488 | 42,440 |

The seven production runs checked 4,781,687 grouped and 578,483 single
draws. The 268,569 packet publications wrote 599,574 raster keys and
66,748 sampler keys. Stunt decoded at least 3,900 movie frames before
entering the race. Garage reached 65,885 native frontend draws. Stunt with pause verified
1,444 frame plans. The developer RT counts include newly measured grouped
fallbacks. Earlier single-only counts cannot establish a change in those
groups. Both macOS builds, Metal and memory checks with both lock modes,
71 unit tests, ASan/UBSan material FIFO and renderer dependencies passed.
No device or performance measurements.

## 20.6.1 — shared material and scene packets

[MaterialGroup](../runtime/render/material_group.h) owns the typed
overrides, geometry upload descriptions, property slices, poses and draw
order. Resource types and their lookup operations are compile-time
parameters. All consumers use the same resolveObject and resolveSingle.
[ScenePackets](../runtime/render/scene_packet.h) describes the synchronous
mesh, group and single calls. References to defaults and resolved singles
expire when the call returns. FIFO resource retirement rules are unchanged.

The game specializes these types in [group_packet.h](../runtime/compat/group_packet.h).
Only that layer describes numeric query keys, unmapped row ranges and
the diagnostic counters. The extension adds two range indices per object.
On macOS arm64 the native object is 104 bytes and the extended object
remains 112 bytes. Publication still happens in the adapter until 20.6.2.

The boundary test compiles each header alone and checks transitive project
includes against runtime/render and runtime/scene. A local C++ resource
fixture exercises explicit clears, inherited textures, sampling overrides,
stream uploads, indices, programs and all three packet variants without
linking the adapter. Both macOS builds, Metal and memory checks with both
lock modes, 74 Python tests, four ASan/UBSan fixtures and the production
dependency check passed.

Derby, Impact, Stunt and the Rocket repeat used a 1,024-entry FIFO.
Completed windows contained 1,843,998 grouped draws, 366,550 singles and
205,987 publications with zero fallbacks. The initial parallel Rocket
run hit [R10](renderer-defects.md#r10--rocket-flare-count) and is excluded
from these totals. Developer RT Derby and Impact both passed, each with
8,472 grouped and 42,360 single fallbacks. No device or performance tests.

## 20.6.2 — FIFO publication of compatibility state

[ObjectGraph](../runtime/render/object_graph.h) schedules uploads,
resolution and draws. Removing its publication callback reduces the
schedule cache from 68 to 34 slots. The graph checks that all uploads
were consumed before it returns.

[The FIFO handler](../runtime/guest/group_execution.h) captures defaults
after the prefix and calls the synchronous scene consumer. On success
it requests ownership of the final resource bindings from the adapter,
then updates the pipeline, material rows, unmapped spans and numeric
query keys once. A trailing restore or state-only group still publishes.
Local draw overrides and singles do not publish. The adapter still owns
the live storage and can build private copies for diagnostics and RT.
Success here means CPU submission, independent of GPU completion.

The CPU fixture covers a refusal, an exception on draw 19, unconsumed
uploads, an exact numeric key with a different decoded value, mapped
and unmapped rows, a state-only group and a single. Failures before
publication leave query state untouched. This does not roll back uploads
or draws that have already run.

Derby, Impact, Rocket and Stunt with a 1,024-entry FIFO plus Stunt with
SSR and pause passed on macOS. Completed windows contained 3,251,393
grouped draws, 430,210 singles, 216,647 publications and zero fallbacks.
Across all 1,434 traced SSR frames, 46,816 groups matched 46,816
publications and all 4,268 uploads were applied. Developer RT Derby and
Impact passed with 16,952 grouped and 84,760 single fallbacks combined.
Both builds, Metal and memory checks with both lock modes, 74 Python
tests, ASan/UBSan group execution and material FIFO fixtures and renderer
dependencies passed. No device or performance tests.

## 20.6.3 — headless scene consumer

[SceneConsumer](../runtime/render/scene_consumer.h) dispatches mesh,
group and single packets for both Metal and the CPU fixture. It checks
mesh attachment sizes and feedback, executes ordered uploads, resolves
groups in segments of at most 16 objects and forwards resolved singles.
Only the schedule cache and scratch capacity survive a call. The backend
decides how to report mesh errors and how to issue each draw.

[The C++ fixture](../tests/headless_scene_check.cpp) runs the same packets
after two different previous passes. It varies the target, viewport,
texture, sampler, projection and prior buffer contents. It compares visible
triangle data, raster pass inputs, draw ranges, material state and copied
stream bytes at draw time. A partial upload after draw 17 changes the
last two grouped draws. Changing the explicit defaults changes the trace.
The fixture also checks cleanup after a failed pose lookup, malformed
singles, missing depth and feedback through a child view. It exercises
packet semantics only. It does not rasterize or compare GPU pixels.

The compiler checks project includes transitively. The shared consumer
can depend on render and scene, and the fixture can also use tests.
Run from the repository root without a game install or GPU.

```sh
python3 -m unittest discover -s tests -p test_renderer_boundary.py
```

The previous live raster lookup and per-draw reference state reconstruction
have been removed from loop audits. MESH PASS, GROUP CHECK and SINGLE CHECK
now measure consumption coverage. Input comparisons run in CPU tests.
Explicit capture and the developer translator still use private snapshots.

The four small-FIFO races and Stunt with pause and SSR passed on macOS.
Completed windows contained 3,271,019 grouped draws, 420,636 singles,
237,404 publications and zero production fallbacks. The SSR trace verified
1,440 frame plans. Developer RT Derby and Impact passed with 16,905
grouped and 84,525 single fallbacks combined. Both builds, both lock modes,
Metal and memory checks, 75 Python tests, four ASan/UBSan fixtures and
renderer dependencies passed. No device or performance tests.

### 20.7 — Coverage and memory audit

Muted macOS arm64, 960×540. The production loop audit writes
`frame-memory.json` when combined with `--audit-graphics player`.
Developer RT includes the whole session and can lack race markers.
Peaks below use only production frames marked as racing. Values in
each column are independent maxima in bytes from the first matrix.

| Race | Active arena | Arena pair | Packet payload | Active, 1,024 slots | Pair, 1,024 slots |
|---|---:|---:|---:|---:|---:|
| Rocket | 961264 | 1700240 | 292140 | 948816 | 1668064 |
| Stunt | 657392 | 1314704 | 421076 | 649712 | 1299344 |
| Derby | 348576 | 696864 | 146828 | 326320 | 631824 |
| Impact | 385952 | 751088 | 145436 | 354624 | 689280 |

The two byte arenas reserved 16 MiB together. The producer samples used
bytes before each rollover and Present. Rocket reached 8,366,652 bytes
in one arena during loading, with one rollover at each FIFO size.
No race frame rolled over. Payload measures published group structures
and occupied vector elements including bones. It excludes spare capacity,
referenced assets and external upload data. Do not add it to arena usage
or interpret either metric as process RSS or Metal allocation size.

On this ABI RasterPass occupies 80 bytes, OrderedRasterPass 88 and shared
MaterialDefaults 6,016. SceneObject occupies 112 bytes and its native
MaterialObject form 104. A resolved scratch object occupies 6,048 bytes
(94.5 KiB for 16). GroupPacket occupies 208 bytes, ObjectMaterial 600
and MaterialSampling 392. These are separate representations. The
pass counter measures consecutive runs of mesh pass references.

Repeat the [muted commands](scene-dependencies.md) with and without
`--small-fifo`. Additional independent checks use these arguments to
`scripts/check_native_races.py` with dummy audio.

* `--case stunt --pause --pass-inventory ssr --capture-layers --audit-loops --audit-graphics player`
  requests dedicated frame storage for synchronous readback. Match
  inspection frame IDs to final PPMs within each run. Compare the
  32 float camera/projection values before comparing across runs.
  Stunt slot 1, frames 1118 and 1109, had a maximum view matrix delta
  of 0.000031. Mean absolute component differences were 1.92e-6 for
  depth, 2.07e-6 for velocity, 0.00434 for HDR and 0.920 levels for
  final RGB. These are near-matched views with animation and overlays.
  Moving captures were inspected visually for Rocket fade, turbine
  flames, damage, water and HUD. They lack deterministic paired replay.
* `--case derby --recovery` hides HotDDS in a private FAC1 copy.
  Derby used 140 compressed BFS reads and no HotDDS. Removing all
  FAC1 data stops the required model constructor at 0058d20a.
  Prepared Derby and reference Impact passed content verification.
  `--case stunt --disable-bc --verify-content` passed with 1,121
  uploads and three models.
* Run `--case derby --transition restart` and `--case derby --transition exit`
  separately. Camera distance changed, pause opened, Retry returned
  to the start prompt and physics resumed after confirmation. Quit
  returned to Single Player with race visibility cleared. The menu
  flag stays set in the frontend. Garage also passed. The separate
  paused Derby count discrepancy is tracked as R11.

Production reported zero group and single input fallbacks in completed
windows of the four races at both FIFO sizes. The small FIFO passed all
four. Default FIFO Rocket first missed the flare threshold. A separate
repeat hit R9. The final isolated run passed with 1,200 requests and
1,200 submissions over 1,200 views. Stunt SSR passed at both sizes with
pause, including identical
projection matrices in the sample above. Developer RT Derby and Impact
passed, each with 8,488 group and 42,440 single fallbacks at default
size and 8,480 and 42,400 at minimum size. See [R8–R11](renderer-defects.md)
for the separate water mask result, intermittent Rocket refusal, flare
coverage and Derby pause exception. No thresholds changed.

Both players built. Production dependency checks, 90 Python tests,
ten ASan/UBSan fixtures and Metal and resource checks with both lock
modes passed. Host tests cover auxiliary overflow, camera discontinuity,
lifetime and activity changes. Split-screen remains excluded by the
single-view capture guard. Device lifecycle and memory are unverified.
The developer RT collector, auxiliary guest readers, further content
conversion, other backends and performance work remain separate.
