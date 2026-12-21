# Stage 17.1 — frame passes and texture dependencies

At stage 17.1 the macOS player scheduled two small segments in
the former `frame_graph.h`. Resolve ordered exposure,
bloom and the selected AA path. Presentation ordered debug or reflections,
overlay, optional capture and present. The renderer still chooses the
boundaries between these segments while consuming ordered commands.
This audit observes that order. It does not change submission or scheduling.

## Reproduce

After a production build, run the four correctness checks together.
The harness mutes audio and prints a directory containing each mode and
case with its own session.log and passes.json. The harness prepares the shared seed
before starting workers. Each process receives a private copy of the
profile, game directory, screenshots and status files. Profiling always
requires one worker.

```sh
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory matrix --jobs 4
```

For individual runs, select a single mode and its cases.

```sh
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory standard --case rocket --case stunt
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory ssr --case stunt
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory taa --case derby
python3 scripts/pass_inventory.py PATH/TO/session.log --frame 700
```

FO2_PASS_INVENTORY=1 enables the same trace outside the harness. It is off
by default. The analyzer groups frontend and race frames separately. A frame
ends at Renderer::present. The most frequent sequences include copies,
readbacks, waits, presentation and command submission. Several roles can
share one render encoder. A role count measures events carrying the tag.

## Observed macOS player runs at 960×540

| Scene | Race frames | Most common event count | Frames with that order | HDR encoders per frame |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 944 | 38 | 937 | 1 |
| Stunt standard | 1,056 | 24 | 1,055 | 1 |
| Stunt SSR | 1,060 | 65 | 1,059 | 38 |
| Derby TAA | 1,078 | 36 | 1,075 | 2 |

These totals cover 4,138 frames marked as racing. Capture requests insert
extra events. The trace is diagnostic and unsuitable for timing comparisons.
The original Stunt SSR run stopped when poolFS could not produce the
second color attachment for material parameters. The pool shader now uses
the shared structured output contract. Both variants compile in the Metal
check and both Stunt runs above completed after the fix.

### Pass inventory in execution order

| Producer or boundary | Inputs | Outputs and constraints |
| --- | --- | --- |
| Clears and offscreen material draws | Imported images, per-draw geometry and constants | Distinct temporary attachments. Preserve clear/load and subsequent sampling order. Rocket frame 823 starts with ten offscreen clear/draw pairs. |
| Background and sun | Initial color, sprites, camera, caster geometry and foliage alpha | Background decodes into linear HDR. The sun pass writes the cascade atlas sampled by the scene. Their relative order alone does not establish a dependency. |
| HDR scene | Background, depth, sun, material images, optional prior cube | Meshes, body, material draws, sprites and blending can share an encoder. Optional receiver and vehicle masks change the attachment set. Preserve transparent order. |
| Shallow water | Current HDR and sampled road depth | Writes HDR with depth detached. Subsequent geometry resumes depth attachment access. |
| Motion | Depth, camera history and retained geometry | Camera pass writes velocity. Object motion loads it and tests depth when history exists. Derby recorded 1,078 camera and 1,077 object motion passes. |
| Exposure and bloom | HDR, prior exposure | Meter writes next exposure. Highlights → horizontal blur → vertical blur reuses the highlights texture. Resolve reads both results. |
| Resolve and AA | HDR, depth, exposure, bloom | Resolve feeds SMAA edges → weights → blend or TAA. TAA also reads velocity and prior history, writes display plus next history. History swaps before the next frame. |
| Snapshots and HUD | Scene color, depth and masks | SSR saves selected attachments and captures late color before HUD. HUD modifies the display image. |
| SSR and composite | Saved scene, depth, masks, display, optional water layers | Reflection trace writes a reduced image. Composite consumes it and can share its encoder with the overlay. |
| Capture and display | Final image or curtain | CPU capture requires an ordered wait. Drawable blit precedes present and submit. Preserve all externally visible side effects. |

### Constraints for stage 17.2

* In every Stunt SSR frame, 38 HDR encoders shared two textures. The
  attachment set changed at all 37 transitions. Eighteen encoders bound
  two textures, seventeen bound three and three bound four. There was one
  HDR resolve. Model a logical scene independently from encoder splits.
  Removing a split will require proving that disabled mask writes preserve
  contents, blending and depth/stencil behavior.
* In Derby, the depth read by water must complete before the next HDR
  encoder can write depth. The sampled depth also depends on the earlier
  scene. Bloom needs both the old and new versions of highlights. Model
  reads after writes, writes after reads and writes after writes.
* Cross-frame imports include exposure, motion and TAA histories and
  rotating cube faces. The cube update can run at presentation and feed a
  later frame. Treat history updates, waits, readbacks and presentation as
  explicit roots even when no later pass in the same frame samples them.
* Keep the current FIFO order as the reference. Before reordering, model
  buffer uploads, mutable geometry, draw ordering, CPU visibility,
  subresources, discarded stores and external synchronization explicitly.

## Trace limits

[PassInventory](../runtime/d3d9_metal/pass_inventory.inc) records bound
fragment textures, attachment loads and conservative writes, plus explicit
texture transfers. IDs are local to a frame. Views share their parent ID,
so mips, cube faces and depth/stencil aspects can introduce extra edges.
A binding does not prove a shader sampled it. A write marks exclusive
access even for a discarded store. A first read is an import. The analyzer
does not infer cross-frame edges or producer versions for imported assets.
Aggregated names can repeat and produce apparent self-edges. Use frame
indices to distinguish individual passes.

The code also instruments atmosphere scratch copies, cube face renders,
water snapshots and MetalFX transfers. The four runs did not exercise
those paths. MetalFX internals, optional RT/compute and iOS probe work,
standalone previews, buffer accesses and CPU uploads are outside the
measured graph. These observations cannot by themselves authorize pass
removal, transient aliasing or parallel execution.

## Stage 17.2 — versioned frame description

[FramePlan](../runtime/render/frame_plan.h) is a C++17 description of one
frame. It has no graphics API or guest dependencies. At this stage the original
FrameGraph still executed the postprocessing and presentation segments. With the inventory switch enabled, Metal builds a plan from
the already recorded events at presentation. The plan owns its data and
does not retain the underlying textures or run any commands.

* Resource IDs begin at one. Pass indices begin at zero. Labels can
  repeat. Image and buffer IDs refer to whole logical storage. The
  caller resolves aliases before appending passes.
* Version zero represents imported or historical data. Reading a
  transient before its first write is invalid, even for an attachment
  load in a pass that also writes it. Every distinct output advances
  once. A sample and a load in the same pass share their input version.
* RAW links a read to the last writer or the external source. WAW links
  the last writer to the overwrite. WAR links all intervening readers
  to that overwrite. Each edge records the version before the destination
  pass. An in-place operation has no edge to itself.
* Explicit order edges can reference earlier passes without a resource.
  A readback, wait, submission, presentation or write to history marks a
  side effect. A producer can also mark an effect explicitly. These flags
  describe work to preserve when scheduling is introduced.
* Metal marks exposure, temporal history and the updated cube as history.
  All other observed images are conservatively imported. Actual buffer
  access, transient declarations and ordering constraints beyond texture
  hazards still need producer input. Cross-frame ownership and validity
  of history remain with the renderer.

The race harness now checks each frame against the original Python
inventory analyzer. The analyzer counts earlier writes independently
to verify versions. The extra log record encodes hazard, source, destination,
resource and version in order. R means RAW, W means WAW, A means WAR,
and a dash as source denotes an import. A deliberate scenario stop can
interrupt the last log write. The harness reports this and excludes that
unfinished pair only. The standalone command requires complete pairs.

```sh
python3 scripts/pass_inventory.py PATH/TO/session.log --verify-plans
```

A separate CPU replay of the four stage 17.1 traces matched 920,679 edges
across 5,838 frames including frontend. The C++ fixture also checks 38
passes with the same label, partial updates, multiple readers, invalid
inputs, history, ordered effects and buffer reuse.

Fresh muted macOS captures passed the independent version check.

| Case | All frames | Race frames | Edges including imports |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,824 | 1,226 | 204,652 |
| Stunt standard repeat | 1,438 | 1,068 | 168,300 |
| Stunt SSR | 1,446 | 1,075 | 423,134 |
| Derby TAA | 1,447 | 1,069 | 175,230 |
| Total | 6,155 | 4,438 | 971,316 |

The first standard Stunt run ended during the last plan record at frame
1,450. The repeat and the other three logs passed strict verification
without dropping any tail. CPU memory and GPU checks passed. Of 151 tests,
150 passed and one lacked a real capture pair.

## Stage 17.3 — declare texture access before encoding

With FO2_PASS_INVENTORY=1, [PassDeclarations](../runtime/render/pass_declarations.h)
builds the frame plan directly from the producers. Fixed passes declare
their complete inputs and outputs before opening the encoder. Draw, HDR,
water-depth, sun and cube-face passes declare attachments up front and
add inputs before each texture binding. Snapshot declares its main copy
up front and adds optional pairs before their copy commands. The next
declaration or frame end seals a streamed pass. This still requires the
existing draw order.

The Metal adapter registers history for exposure, temporal AA and cube
reflections. Motion vectors, intermediate resolve targets and atmosphere
scratch use transient storage when first declared by their producers.
Other images default to imported. Each frame has a fresh resource table.

A second record observes Metal attachment descriptors, binding calls and
transfers. The renderer compares pass count, label, operation and the
exact sets of sampled, loaded and written textures before publishing a
trace. The Python check independently reconstructs versioned dependencies
from that record. Both records share texture identity and alias resolution.
This checks the instrumented calls only. GPU shader execution and accesses
outside those hooks remain outside the audit. Scheduling is unchanged.

Fresh muted macOS captures verified all four logs with no partial tails.
Counts include frontend, transfers and command boundaries.

| Case | Frames | Fixed passes | Streamed passes | Edges including imports |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,824 | 28,424 | 21,144 | 203,312 |
| Stunt standard | 1,447 | 16,949 | 10,790 | 169,399 |
| Stunt SSR | 1,434 | 18,717 | 51,556 | 414,537 |
| Derby TAA | 1,476 | 22,552 | 18,240 | 155,540 |
| Total | 6,181 | 86,642 | 101,730 | 942,788 |

The runs included 4,430 race frames and 934 water-depth passes. Cube-face,
atmosphere-copy, water-z, water-color and MetalFX were absent. CPU memory
and Metal checks passed. The standalone graph fixture passed ASan and
UBSan. The suite passed 150 tests and skipped one missing capture pair.

## Stage 17.4 — independent frame scheduling

[FrameSchedule](../runtime/render/frame_schedule.h) computes a candidate
schedule after declarations close, only when FO2_PASS_INVENTORY=1.
The renderer continues to encode the original order. Each pass appears
exactly once. Imported versions are available at frame start. Each
read-after-write, write-after-read, write-after-write and explicit order
edge must cross a wave boundary. The scheduler removes all ready passes
together, using recording order to break ties within each wave.

History writes, present, wait, submit, readback and explicit side effects
are conservative barriers. Each occupies a wave of its own. All earlier
passes must finish before the barrier and all later passes must follow it.
C++ replays resource versions and checks barriers and dependencies.
The trace stores pass indices separated by commas within a wave and
slashes between waves. Python reconstructs the earliest wave of each
pass from the observed accesses and known effect names using longest
predecessor paths. Add new effect names to that oracle when introducing
new Metal history producers or external effects.

```sh
python3 scripts/pass_inventory.py PATH/TO/session.log --verify-schedules
python3 scripts/pass_inventory.py PATH/TO/session.log --frame 1337
```

The race harness requires a schedule for each complete frame. The older
--verify-plans option accepts pre-17.4 logs too. In Rocket frame 1337,
38 passes formed 17 waves. The first held eleven clears and the sun
shadow pass. The second held ten draws. The long chain from HDR through
presentation stayed sequential. Width measures independence under the
declared resources. Actual reordering still needs buffer lifetimes,
CPU updates and other constraints listed above. These counts give no
estimate of GPU concurrency or FPS.

Fresh muted macOS captures passed strict schedule and edge verification.
Totals include the frontend. The last column describes the most frequent
race frame as pass count, wave count and maximum wave width.

| Case | Frames | Passes | Waves | Typical race frame |
| --- | ---: | ---: | ---: | --- |
| Rocket standard | 1,830 | 50,270 | 24,440 | 38 / 17 / 12 |
| Stunt standard | 1,423 | 27,201 | 19,830 | 24 / 17 / 5 |
| Stunt SSR repeat | 1,427 | 70,718 | 60,137 | 65 / 55 / 6 |
| Derby TAA | 1,430 | 44,154 | 21,593 | 40 / 19 / 12 |
| Total | 6,110 | 192,343 | 126,000 | |

The candidate order differed in 4,771 frames including all 4,396 race
frames. All 965,865 edges including imports matched. The first SSR run
stopped mid-record after 1,437 complete frames. The table uses the full
repeat. In the first run at frame 879, all 38 HDR encoders occupied
separate waves. Scheduling alone leaves their attachment dependencies
intact. CPU memory and GPU checks passed, as did ASan and UBSan on the
graph fixture. Of 152 tests, 151 passed and one lacked a real capture pair.


## Stage 17.5 — buffer producers and consumers

Buffer and image IDs share the frame-local namespace. A sixth optional
field in a trace event lists buffer reads. The Metal hooks cover streamed
and resident geometry, packed sprites, merged indices, shadow and scene
batches, replay of previous geometry, uniform pages and inline constants.
The buffer roles appear as tags on the consumer. Repeated bindings of the
same storage in a pass count as a single read. Imported buffers begin at
version zero.

A cpu-upload node publishes dirty storage immediately before the first
pass using it. This logical dependency groups CPU copies and creates no
Metal encoder. The actual copies can happen earlier or during recording.
The fixed texture sets are still declared before opening each encoder.
The graph now waits for the pass's buffer inputs before appending the
render node. Inline setBytes snapshots form one private constant block per
consumer. Copies that are never consumed in the frame are omitted.

The unit of tracking is an entire MTLBuffer. Writing disjoint ranges of
one shared page can therefore cause extra dependencies. The trace cannot
detect an invalid overlapping write inside a pass, validate actual shader
fetches, or prove that a page is safe to reuse across frames. Bindings
and their buffer declarations share instrumentation. The Python check
validates resource kinds, upload consumption, versioned edges and scheduling
against that trace. The renderer still executes the original order.

Four concurrent muted macOS runs produced complete logs with no dropped
tail. Counts include frontend frames and logical CPU upload groups.

| Case | Frames | Race frames | Upload groups | All edges |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,812 | 1,211 | 30,598 | 656,313 |
| Stunt standard | 1,431 | 1,062 | 19,160 | 415,412 |
| Stunt SSR | 1,451 | 1,082 | 60,622 | 872,246 |
| Derby TAA | 1,443 | 1,067 | 26,406 | 488,528 |
| Total | 6,137 | 4,422 | 136,786 | 2,432,499 |

Buffer dependencies comprised 162,506 reads after writes, 89,697 writes
after reads and 88,703 writes after writes, plus 1,146,191 imported reads.
Derby recorded 1,066 passes binding previous geometry. These counters
measure logical accesses, independent of byte size and GPU time.

The memory and Metal checks passed. The C++ graph fixture passed ASan
and UBSan. Of 155 tests, 154 passed and one lacked a real capture pair.

## Stage 17.6 — upload page ranges

[UploadPageRanges](../runtime/render/upload_page_ranges.h) indexes the
actual copied bytes of each append-only allocation. Bindings inside a
cached copy resolve to the original allocation. Alignment gaps, zero
lengths, overlapping uploads and out-of-bounds intervals are rejected.
For index buffers the check covers the requested index span. Vertex and
constant bindings identify their containing allocation by offset. This
does not validate the full byte span fetched by the shader.

Immutable allocations on one page first consumed in the same pass share
one producer and one graph resource. Other allocations can be read later
without depending on unrelated writes into the same page. Pool checkout
resets that page's allocation table. Existing command submission barriers
and completion handlers still govern storage reuse. Standalone buffers
retain whole-buffer tracking. Inline constants retain pass-local IDs.

The optional seventh trace field lists physical pages and their logical
resources. For example, W1:3:4 records a bind of page 1 with a pending
copy and reads of resources 3 and 4. R1:3 denotes reuse with no pending
copy. The analyzer replays the prior whole-page dirty bit on the same
bindings. Each range must have one physical owner and be published once
at first consumption. The race harness requires a real upload dependency
and rejects uninitialized reads or overwrites of these immutable ranges.

Four parallel, muted macOS captures passed strict verification without
partial tails. Both columns of page dependencies include the frontend.
The comparison covers upload pages only.

| Case | Frames | Whole-page edges | Range edges |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,824 | 61,819 | 24,220 |
| Stunt standard | 1,452 | 30,849 | 14,141 |
| Stunt SSR | 1,447 | 146,912 | 53,886 |
| Derby TAA | 1,449 | 53,839 | 24,520 |
| Total | 6,172 | 293,419 | 116,767 |

The old model produced 90,497 WAR and 89,447 WAW edges. These disappear
for immutable ranges. RAW edges increased from 113,475 to 116,767 because
one pass may read several independently published groups on a page. The
full graph matched 2,302,918 edges across 6,172 frames including 4,455
race frames. Live execution order is unchanged.

Memory and Metal checks passed. The standalone graph fixture passed ASan
and UBSan. Of 156 tests, 155 passed and one lacked a real capture pair.


## Stage 17.7 — live HDR postprocessing

[PostGraph](../runtime/render/post_graph.h) executes the postprocessing
segment in normal builds. It replaces the resolve part of the small
presentation graph. Once motion completes, the renderer prepares optional
resources and selects a cached plan by metering, bloom, output route and
mask availability. The cache holds logical slots and a verified schedule.
Metal textures, sizes, exposure timing and history bindings stay local to
the renderer. A failed optional setup excludes the affected passes before
the schedule is selected.

FramePlan versions both uses of the highlights target around the horizontal
blur. FrameSchedule orders the individual exposure, extraction, blur,
resolve, SMAA, TAA and MetalFX commands. The direct route loads the
existing output. Other routes write an intermediate image. MetalFX can
restore color and depth directly when motion vectors are unavailable.
The motion preview bypass and the presentation segment remain separate.
The whole-frame schedule is still diagnostic.

The inventory freezes the slot bindings before exposure and temporal
history rotate. After each scheduled operation it compares the operation,
label, sampled textures, attachment loads and writes with the Metal record.
The race harness checks post-graph tags and retains the whole-frame checks
from earlier stages. Two additional modes exercise direct resolve with
metering, bloom and AA disabled, and temporal scaling on supported Macs.

```sh
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory direct --case stunt
python3 scripts/check_native_races.py --audit-graphics player --audit-loops --pass-inventory fx --case rocket
```

The seven completed macOS runs below had no partial trace tails. Each
scheduled operation matched its Metal record. Totals include frontend
frames and any additional HDR resolves within a frame.

| Case | Frames | Race frames | Scheduled post passes |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,619 | 1,017 | 8,145 |
| Stunt standard | 1,422 | 1,034 | 8,272 |
| Stunt SSR repeat | 1,415 | 1,030 | 8,240 |
| Derby TAA | 1,471 | 1,068 | 6,408 |
| Stunt direct | 1,148 | 751 | 751 |
| Rocket MetalFX | 1,678 | 1,083 | 7,581 |
| Stunt MetalFX repeat | 1,425 | 1,044 | 7,308 |
| Total | 10,178 | 7,027 | 46,705 |

The full-frame check verified 3,702,788 edges. The standalone graph fixture
tested 40 flag combinations with ASan and UBSan, including the MetalFX
restore-only route and optional masks. The GPU checks covered SMAA, motion,
TAA and MetalFX. Binding checks do not establish pixel equivalence or
provide a performance measurement.

The initial Stunt SSR and MetalFX attempts timed out waiting for active
play. Both passed schedule verification. The first MetalFX attempt also
missed the stationary camera program counts. Repeats passed the original
checks without changing the readiness or program thresholds. Only those
repeats are included above. The timeout cause remains unresolved.
Of 158 tests, 157 passed and one lacked a real capture pair.


## Stage 17.8 — live presentation

[PresentationGraph](../runtime/render/presentation_graph.h) replaces the
remaining bit-mask graph. Six immutable plans cover the original image,
depth or normals visualization, and reflections, each with optional
screenshot capture. The Metal renderer resolves snapshot availability
before choosing a route. Missing inputs preserve the backbuffer. Disabling
reflections preserves the snapshot readiness signal. The adapter supplies
overlay content and screenshot file handling.

The reflection trace and composite are separate scheduled steps. The
composite consumes the reduced reflection image, original color, saved
scene and depth. Optional mask, water, probe and RT details stay inside
the backend. The overlay step loads and updates the selected image or
forwards it unchanged when hidden. The capture step reads the same version
before display. Drawable acquisition, the optional loading curtain, blit,
presentation and command submission remain together inside display.
The game HUD can already be present in the input color. The overlay here
covers host notices, statistics and the virtual keyboard.

With FO2_PASS_INVENTORY=1, Metal checks required accesses even when
several steps share an encoder. The Python audit follows the trace output
through composition and checks the overlay, screenshot and drawable
relationships. A curtain may replace the display source after capture.

Four concurrent muted macOS runs produced complete trace pairs.

| Case | Frames | Race frames | Screenshots | Curtain frames |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,832 | 1,232 | 11 | 0 |
| Stunt standard | 1,434 | 1,063 | 1 | 0 |
| Stunt SSR | 1,444 | 1,072 | 1 | 0 |
| Derby TAA | 1,451 | 1,073 | 2 | 411 |
| Total | 6,161 | 4,440 | 15 | 411 |

The full-frame audit verified 2,796,021 edges. All 1,072 SSR race frames
had paired trace and composite operations. All 15 PPM files contained
complete 960×540 RGB payloads. The developer Metal checks exercised
depth, normals, capture after overlay, SSR HUD preservation and missing
snapshot fallback. Production memory and GPU checks passed. The portable
graph fixture passed ASan and UBSan. No iOS or performance measurements
were made.

Of 159 tests, 158 passed and one lacked a real capture pair.

## Stage 17.9 — sun atlas, velocity and cube history

[ShadowGraph](../runtime/render/shadow_graph.h) schedules caster preparation
and atlas rendering at the first shadow receiver. The caster list is one
logical buffer. Both cascades share the uploaded slices and one encoder.
The renderer publishes the view only after successful encoding. The
existing direct lighting fallback handles failures.

PostGraph produces velocity from depth and optionally loads that texture
and depth for object corrections. TAA, MetalFX and the motion preview
consume the latest version. The motion-only route serves the GPU fixture.
PresentationGraph schedules one face of the optional reflection probe
after capture and before display. The history write fences the update.
The default settings are unchanged.

These schedules run at existing scene boundaries. The full-frame audit
tracks concrete mesh slices, material textures, shadow receivers and cube
readers across segments. Main geometry and transfers still follow the
producer. There is no global reordering of the scene yet.

Six muted macOS runs used the parallel matrix plus two concurrent Rocket
runs with `--pass-inventory cube` and `--pass-inventory fx`. The cube
test enables standalone motion alongside SMAA.

| Case | Total frames | Race frames / sun passes | Camera motion | Object motion |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,824 | 1,224 | 0 | 0 |
| Stunt standard | 1,444 | 1,074 | 0 | 0 |
| Stunt SSR | 1,435 | 1,066 | 0 | 0 |
| Derby TAA | 1,450 | 1,073 | 1,073 | 1,072 |
| Rocket cube | 1,721 | 1,123 | 1,123 | 1,121 |
| Rocket MetalFX | 1,796 | 1,198 | 1,198 | 1,196 |
| Total | 9,670 | 6,758 | 3,394 | 3,389 |

The audit verified 4,475,951 edges with no partial traces. The cube
sequence matched frame index modulo six for all 1,123 updates. The
1,117 frames after warmup had HDR reads before cube writes. Production
memory and Metal checks passed, including SSR. The graph fixture passed
ASan and UBSan. No device or performance measurements were made.

Of 160 tests, 159 passed and one lacked a real capture pair.

## Stage 17.10 — native scene geometry

[GeometryGraph](../runtime/render/geometry_graph.h) caches up to 24 schedules
by shadow source (off, reused, refreshed), depth mode, metadata masks and
reflection probe. A refresh executes the shadow graph before preparing
vertex and index slices. A failed refresh aborts that schedule and retries
with direct lighting. A failed geometry upload prevents rasterization.
The raster node consumes the prepared buffer and any atlas and probe.
Road depth is sampled by puddles and attached by regular geometry.

The graph describes logical contents at submission boundaries. Physical
clears, load actions, texture aliases and concrete mesh ranges are tracked
in the Metal pass inventory. The portable target comparison continues an
encoder, resumes a unified layer with different attachments, or starts
a new layer. Compatible submissions share an encoder, so the geometry
tag counts physical passes containing native draws. Submissions still
arrive in producer order, preserving transparent draws. Separate material
draws share the transition logic and retain their existing draw path.

Seven muted macOS cases produced complete traces. The first SSR run
passed with an incomplete last record at scenario shutdown. The table
uses its complete rerun.

| Case | Total frames | Race frames | Geometry passes |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,810 | 1,209 | 1,209 |
| Stunt standard | 1,435 | 1,064 | 1,064 |
| Stunt SSR | 1,440 | 1,068 | 3,204 |
| Derby TAA | 1,454 | 1,076 | 2,152 |
| Rocket cube | 1,813 | 1,212 | 1,212 |
| Rocket MetalFX | 1,787 | 1,186 | 1,186 |
| Rocket direct | 1,805 | 1,209 | 1,209 |
| Total | 11,544 | 8,024 | 11,236 |

The audit verified 4,846,484 edges. All race frames contained body draws.
Derby recorded 1,076 sampled-depth passes. All 3,204 SSR geometry passes
wrote both masks. The cube test recorded 1,206 probe readers after warmup.
The common Derby sequence from sun to submission matched 17.9. The
number of clear/upload/draw groups before the sun pass varied between
runs. These checks cover resource flow and ordering, without asserting
pixel equivalence. Production memory and Metal checks passed, including
SSR. The portable fixture passed ASan and UBSan.

Of 161 tests, 160 passed and one lacked a real capture pair.

## Stage 17.11 — incremental frame execution

[LiveFrameGraph](../runtime/render/live_frame_graph.h) joins the segments
using one frame-local resource and pass namespace. It runs in production
with tracing disabled. Metal uses parent textures for identity and retains
the participating attachments until presentation. Reusing an address
after a resize or a history swap cannot accidentally join two resources.

* Clears, shadow refreshes, shared geometry encoders and debug snapshots
  publish their attachment versions. Water reads depth without writing
  it. Probe readers precede the next face update.
* HDR resolve binds the actual layer, depth and history slots before
  rotation. Presentation binds the current color and any selected
  snapshots. Intermediates private to presentation use local storage.
* Each new segment rebuilds dependencies after binding. The scheduler
  uses the completed prefix as input and only issues the new interval.
  Earlier waves stay fixed. No callback captures survive execution.
* The geometry producer still determines packet order. A shared encoder
  contributes a single completed node. Individual material texture reads,
  upload pages, auxiliary transfers and command submissions remain in
  the detailed inventory. The incremental plan cannot move those commands
  or sort transparent draws.

With `FO2_PASS_INVENTORY=1`, the runtime replays the issued waves against
the full version history at display. The harness pairs `[FO2 LIVE GRAPH]`
with the encoder inventory and checks scene, shadow and overlay inputs.
The existing `[FO2 FRAME PLAN]` audit separately covers physical accesses
and candidate waves. Its edge totals include buffer traffic.

Eight muted macOS cases produced complete final traces. The first Derby
run stopped after the last encoder inventory and plan, before their live
summary. The harness now validates the final pair before omitting it on
an intentional stop in a three-record trace. The totals use a full rerun.

| Case | Frames | Race frames | Live nodes | Live edges |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,811 | 1,210 | 44,672 | 68,668 |
| Stunt standard | 1,433 | 1,063 | 23,511 | 43,537 |
| Stunt SSR | 1,431 | 1,061 | 66,969 | 260,961 |
| Derby TAA | 1,453 | 1,078 | 36,776 | 72,169 |
| Rocket cube | 1,784 | 1,177 | 46,880 | 76,153 |
| Rocket MetalFX | 1,762 | 1,154 | 43,433 | 72,189 |
| Rocket direct | 1,804 | 1,208 | 36,121 | 54,011 |
| Garage | 1,680 | 0 | 8,322 | 19,063 |
| Total | 13,158 | 7,951 | 306,684 | 666,751 |

Every race frame had both a shadow reader and a scene input to resolve.
All frames had a producer for the overlay input, including a frontend
frame with only a clear before the overlay. The independent physical audit
verified 5,265,224 edges. Production memory, normal and SSR Metal checks,
developer GPU checks and the ASan/UBSan fixture passed. Of 162 tests,
161 passed and one lacked a real capture pair. The 15 inventory tests
also passed after the shutdown handling change. No iOS or FPS measurements
were made.

## Stage 17.12 — deferred geometry preparation

[GeometryWindow](../runtime/render/geometry_window.h) scans a single
acquire snapshot of the published FIFO. It stops at 32 entries, a
different command context, a ray-mode change or any command other than
a mesh submission. In particular, object groups can contain uploads and
must execute at their original position. The consumer never waits for a
larger group. Frame arenas own the resolved submissions. Ring slots stay
reserved until the group completes, including across ring wrap.

[GeometrySchedule](../runtime/render/geometry_schedule.h) caches steps by
packet count. Each preparation writes an independent visibility list.
Raster steps consume that list and successive versions of the target.
This puts all CPU preparation in the first wave and preserves the order
of material prefixes, transparent draws, history updates and post gates.
Visibility uses the packet camera and immutable mesh revisions. Identity
meshes remain available for the reflection probe and puddles retain
sampled depth. The renderer still binds textures, uploads geometry and
encodes each draw at issue time. There is no material sorting or parallel
encoding in this step.

With FO2_PASS_INVENTORY=1 the consumer logs one geometry window summary
before each Present. The harness pairs the counters with completed frames
and rejects inconsistent window lengths and missing or extra dispatches.
Grouped packets belong to windows containing at least two packets. This
metric measures preparation coverage. Draw calls can remain unchanged.
FO2_RT_PROF counts individual commands and times each geometry window as
one operation for slow-dispatch reporting.

Eight muted macOS cases produced complete final traces. The cube and
MetalFX runs used a 1,024-entry FIFO. The direct run disabled culling
and reported zero hidden objects and zero skipped shadow casters.

| Case | Frames | Windows | Packets | Grouped |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,785 | 15,861 | 85,997 | 79,983 |
| Stunt standard | 1,441 | 4,540 | 70,356 | 69,246 |
| Stunt SSR | 1,430 | 4,424 | 69,630 | 68,548 |
| Derby TAA | 1,459 | 3,799 | 54,806 | 53,697 |
| Rocket cube | 1,811 | 12,644 | 65,834 | 60,106 |
| Rocket MetalFX | 1,803 | 12,297 | 65,855 | 60,676 |
| Rocket direct | 1,697 | 15,560 | 82,417 | 76,162 |
| Garage | 1,669 | 0 | 0 | 0 |
| Total | 13,095 | 69,125 | 494,895 | 468,418 |

All 494,895 packets were dispatched in these runs. Group coverage was
94.65%. The physical audit verified 4,341,339 edges. Production memory
and Metal checks passed with standard and SSR rendering. The portable
queue fixture passed ASan and UBSan, including all 32 schedule lengths,
publication bounds, ring wrap, barriers and ordered dispatch. Of 163
tests, 162 passed and one lacked a real capture pair. No iOS builds
or performance measurements were made.

## Stage 17.13 — opaque material ordering experiment

[OpaqueOrder](../runtime/scene/opaque_order.h) operates inside the bounded
geometry window before visibility preparation. Eligible packets must use
the same view, lighting and shadow atlas. Material prefixes, unbounded
geometry, moving objects, foliage, cutouts, unlit draws, water and vehicle
surfaces break a run. A following body can serve as a fixed endpoint.
Ray-only windows and cube capture retain the original order.

The planner compares adjacent blocks by pipeline family, base texture and
surface constants. Every proposed exchange must reduce at least one of
these transition counts and increase none. The relative order of distinct
detail maps stays fixed. Mesh bounds are projected with the native camera
convention. Crossing the eye plane, invalid bounds or possible overlap
in all three projected axes prevents an exchange. This preserves drawing
order at equal depth. The sort never crosses a FIFO barrier.

The default leaves sorting disabled. Set `FO2_SORT_OPAQUE=1` to activate
it. With pass inventory enabled, the planner also evaluates the original
order as a control. The `order` report includes whether the permutation
was applied. The before and after counts describe adjacent material keys
within the same frame. They are estimates of binding changes, independent
of the Metal binding cache.

| Sorted case | Race frames | Eligible packets | Before | After |
| --- | ---: | ---: | ---: | ---: |
| Rocket standard | 1,160 | 6,806 | 8,990 | 8,990 |
| Stunt standard | 1,013 | 17,221 | 22,142 | 22,142 |
| Stunt SSR | 1,014 | 17,238 | 22,170 | 22,170 |
| Derby TAA | 1,029 | 9,261 | 12,341 | 12,341 |
| Impact TAA | 1,070 | 10,426 | 14,022 | 14,022 |
| Total | 5,286 | 60,952 | 79,665 | 79,665 |

None of these windows offered an exchange under the tested rules.
Many packets already grouped all geometry for one texture. The additional
Rocket cube test confirmed the disabled path. Impact and cube ran with
1,024 FIFO entries. The standalone Metal fixture drew four triangles,
changed ABAB to AABB and verified identical readbacks with two fewer
texture transitions. Normal and SSR GPU checks, memory checks and the
ASan/UBSan queue test passed. The portable test covers 500 randomized
orders and checks every inverted pair. Of 164 tests, 163 passed and one
lacked a real capture pair. No iOS builds or FPS measurements were made.

An exploratory Rocket run with buffer instrumentation recorded ten
guest fallbacks without an opaque permutation. This did not recur in
the final sorted or control run. The original-order controls passed
on the same binary after a separate SSR Stunt retry. The first SSR
control timed out and failed the scenario and race rendering checks.
Race captures used different frames. Exact readback equality was
checked only in the Metal fixture.

## 17.14 Adjacent visible instances and motion vectors

Within a submission the scene pass looks past culled slots while preserving
motion history and the order of every visible draw. A merged static run
stops the lookahead. Object motion uses up to 15 poses per inline argument
(272 bytes each). Consecutive instances must share current vertex and index
slices, topology, count and the previous vertex slice. Each instance retains
its own transform, previous transform and history validity.

With `--buffers pooled`, `[FO2 BATCH]` reports actual sceneCalls and
motionCalls. contiguousCalls simulates the previous scene grouping on the
same visible inputs, including the 19-instance limit. Previously each
motion replay issued one draw. The comparison uses complete 120-frame
race windows. It excludes shadows and fullscreen passes.

| Case | Frames | Scene calls saved | Motion calls saved |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,080 | 511 | 0 |
| Stunt standard | 960 | 0 | 0 |
| Stunt SSR | 960 | 0 | 0 |
| Derby TAA | 960 | 221 | 0 |
| Impact TAA, small FIFO | 960 | 528 | 4 |
| Rocket TAA, small FIFO | 960 | 317 | 109 |

Scene calls fell from a modeled 2,077,212 to 2,075,635 and motion calls
from 421,354 to 421,241. The combined saving was 0.068%. No timing
or device measurements were taken. Metal checks passed with batching on,
off and with SSR. The culled-slot fixture compares complete color readbacks.
The velocity fixture checks selected samples and the actual draw count
with shared geometry and a separate previous vertex slice.

## 17.15 Transient post-processing storage

`TransientImages` derives inclusive first and last waves from the verified
schedule. All reads, attachment loads and writes of a logical image extend
one interval across versions. Images used in the same wave cannot overlap.
The backend submits a compatible subset with device-specific size and
alignment requirements. Imported images, history, unused slots and buffers
are rejected. Placement uses a largest-first search for free byte ranges.

Metal opts in only the two quarter-resolution RGBA16Float bloom images and
the full-resolution RG8Unorm SMAA edge map. The two bloom images coexist
through the blur passes. Resolve consumes the final highlights before edge
detection can overwrite their storage. Resolved color and weights remain
available to the inspector. Motion vectors can outlive a resolve, and
temporal histories persist across frames.

The renderer caches a tracked private placement heap on Apple6 or Mac2
and newer supported families. Heap-wide tracking orders accesses across
encoders and command buffers. A resize or graph change rechecks the layout.
Unsupported devices, unprofitable layouts, allocation failures and routes
without the full set use independent textures. If independent allocation
fails, the graph is selected again without the affected effect.
Use `FO2_POST_HEAP_BASELINE=1` or `--post-heap-baseline` for a control.
Pass inventory records heap allocations in `post_heaps` in passes.json.

On M3 Pro at 960×540, standard Rocket, standard Stunt and SSR Stunt each
created one 1,212,416-byte heap. The sum of Metal's separate requirements
was 1,871,872 bytes. The difference is 644 KiB (35.2%) for these three
images. Process memory and FPS were not measured.
Derby TAA used no shared heap. All four passed over 4,380 traced race
frames. The Metal fixture compared every bloom texel and final SMAA pixel
against separate storage at 960×540, in both normal and SSR checks.
The small fixtures also exercised the independent allocation path.

The separate-storage Stunt control passed. Direct Rocket with a 1,024-entry
FIFO passed on retry. Its first run registered reset input but no faded
paint or driver. Neither direct run allocated a shared post heap.

## 17.16 Shared frame storage across encoder scopes

The graph receives the scene, resolve, late lighting and presentation
segments incrementally. A shared image starts without contents. Its first
write takes ownership of a tracked Metal heap. Reads and attachment loads
require the same owner. Another image may take the block only with a full
overwrite in a later wave. LiveFrameGraph checks scheduled waves before
encoding and checks already recorded geometry scopes as they seal. Each
display starts a new ownership record. Metal orders GPU accesses to the
tracked heap across command buffers on the renderer queue.

The full-size RGBA16Float HDR layer sizes the block. The background seed
or attachment clear initializes it. After resolve the block can hold
SMAA weights, the separate atmosphere copy, or the reflection trace up
to composite. Inspection regenerates SMAA weights from retained color in
independent textures. The display output, persistent sun atlas, temporal
history, MetalFX-specific images and standalone reflection diagnostics
remain separate. The bloom and edge heap from 17.15 remains independent.
Unsupported devices and allocation failures use independent textures.
Use `FO2_FRAME_HEAP_BASELINE=1` or `--frame-heap-baseline` for comparison.

At 960×540 on M3 Pro the HDR heap required 4,210,688 bytes. Weights and
the separate atmosphere copy each required 2,244,608 bytes. The 480×270
reflection trace required 663,552 bytes. Sharing avoids 2.14 MiB of
separate placement requirements in standard SMAA and 2.77 MiB in SSR.
The differences describe texture storage only. Process memory, FPS and
iOS were not measured.

| Case | Race frames | Ownership changes |
| --- | ---: | ---: |
| Rocket standard | 1,217 | 1,217 |
| Stunt standard | 1,084 | 1,084 |
| Stunt SSR | 1,063 | 2,126 |
| Derby TAA | 1,065 | 0 |
| Stunt SSR with independent storage | 1,076 | 0 |

All five passed. The normal and SSR Metal fixtures compared bloom and
SMAA readbacks across HDR, weights and a subsequent lighting copy.
The race captures came from different frames. The portable tests exercise
stale reads, attachment loads, same-wave conflicts and reacquisition.

Two additional direct Stunt runs forced `FO2_SCENE_UNIFIED=0` to exercise
the separate atmosphere path. The graph recorded 1,079 transfers in
1,079 race frames and zero in 1,082 control frames. Both failed only the
strict draw check with the same eight original post signatures and 13
drops per steady-state frame. No check was relaxed. This forced route
does not reproduce the intermittent handoff itself (renderer defect R6).

## 17.17 Material objects and group execution

[ObjectGraph](../runtime/render/object_graph.h) executes captured individual
materials and object groups at their FIFO positions. The adapter supplies
callbacks for geometry uploads, material resolution, drawing and final
state publication. Each cached schedule contains indices only. Its key
is the drawable count and whether a segment starts with uploads or ends
with publication. The same schedule runs with tracing disabled.

Objects in one segment inherit the same pass and geometry revision.
The scheduler resolves up to 16 independent inputs before the first draw.
Draws consume successive versions of a logical target to preserve depth
and blend order. Resolved inputs are released before the next upload.
A trailing state-only snapshot can carry uploads. A publishing group
commits its final state once, after all draws. A captured single leaves
the pass unchanged. An exception stops the remaining steps.

Standalone compatibility writes and FIFO prefixes still establish the
input state before execution. The graph stays local to the packet.
LiveFrameGraph continues to track physical encoder boundaries. Material
classification, individual GPU draws and diagnostic fallback remain in
the adapter and renderer. The batched count measures objects prepared
together and does not imply a reduction in Metal draw calls.

With `FO2_PASS_INVENTORY=1` the consumer emits one `[FO2 OBJECT GRAPH]`
report per Present. The harness pairs reports with completed live graphs
and verifies input, preparation, issue, upload and publication counts.
The portable test exercises two geometry revisions, a trailing pair of
uploads, a group spanning multiple segments, a captured single, cache
reuse and an upload failure. It passed ASan and UBSan.

| macOS case | Complete frames including menus | Object draws issued | Group uploads |
| --- | ---: | ---: | ---: |
| Rocket standard | 1,810 | 359,053 | 38,745 |
| Stunt standard | 1,447 | 1,655,840 | 4,306 |
| Stunt SSR | 1,440 | 1,645,029 | 4,278 |
| Derby TAA | 1,462 | 116,648 | 34,688 |
| Impact TAA, 1,024 FIFO entries | 1,455 | 119,074 | 34,496 |
| Garage | 1,689 | 71,178 | 0 |
| Total | 9,303 | 3,966,822 | 116,513 |

All cases passed with zero strict rejection reports. The graph handled
512,892 singles and 187,110 publishing groups. Preparation and issue
counts matched for every completed frame. Normal and SSR Metal checks
and CPU memory checks passed. Of 165 tests, 164 passed and one lacked
a real capture pair. No iOS builds or FPS measurements were made.

## 17.18 Transparent materials, sprite streams and water

The object graph preserves blend order. Within a non-screen material draw,
EffectGraph schedules sprite stream repair when needed, geometry binding,
program selection and rasterization. Its nine cached layouts cover three
material families and disabled, read-only or writable depth. Sprite streams
include foliage. The additive tag identifies a blend mode, so it cannot
identify a specific particle emitter by itself.

WaterCaptureGraph seeds a private depth attachment, accumulates surface
normals and snapshots scene color after each surface. Subsequent surfaces
reuse the layer. The native pool shader now emits view-space wave normals
for SSR. Presentation consumes normals and depth for tracing and also
reads the snapshot for composition. Enabling this capture can end the HDR
encoder early. Puddles continue to sample depth through the geometry graph.

The macOS matrix covered 4,437 race frames. Rocket recorded additive
sprites and transparency on 1,220 frames. Stunt recorded the pool on
1,073 standard and 1,074 SSR frames. Each SSR frame recorded a surface,
two copies, a trace and a composite. Derby TAA recorded puddle depth on
1,070 frames. The inventory audit checked 6,170 frames including frontend
frames across the four runs.

The Stunt starting view had 19 half-resolution water pixels with nonzero
SSR confidence. No water pixel changed by at least three levels in the
inspected image. This verifies resource flow. A close view of the pool
is still needed to evaluate reflection quality.

Two additional SSR runs with 1,024 FIFO entries covered 1,185 Rocket and
1,076 Stunt race frames with zero rejection reports. Normal and SSR Metal
checks and CPU memory checks passed. Of 166 tests, 165 passed and one
lacked a real capture pair.

## 17.19 HUD, screen effects and frontend draws

EffectGraph now schedules screen materials and frontend draws in addition
to the three scene effect families. Frontend geometry validation selects
the program for the menu, movie or garage draw. The program depends on
that selection. All five families track their sampled textures on the
shared Metal encoder. The presentation overlay remains a separate pass.

HudBoundaryGraph runs before a qualifying HUD draw. If the unified HDR
resolve has already applied atmosphere, it consumes the pending depth
and the graph omits the separate atmosphere passes. Otherwise the graph
copies scene color and resolves atmosphere from that copy and depth.
When scene capture is enabled, depth selection precedes the snapshot.
Only a matching full-viewport target can publish a pre-HUD image.
The live frame graph records the copy, the HUD load and the presentation
reads of the saved image. HUD recognition still uses the existing
orthographic material and texture checks.

The inventory audit checks copy targets, atmosphere inputs, HUD loads and
the pre-HUD texture sampled by reflection tracing and composition. CPU
tests cover all four atmosphere and capture combinations and all fifteen
material family and depth combinations.

Final macOS runs recorded HUD draws on all 4,412 race frames across
Rocket, Stunt, Stunt SSR and Derby TAA. All 1,061 Stunt SSR frames
recorded the pre-HUD copy. The garage run recorded frontend draws on
1,687 of 1,688 frames. No strict rejections were reported. Unified HDR
handled atmosphere in these runs. The separate path has CPU graph and
synthetic inventory coverage. Metal, SSR, memory and sanitized frame
graph checks passed. Of 167 tests, 166 passed and one lacked a real
capture pair.

## 17.20 Uploads, surface copies and readback

FrameUploads tracks immutable buffers and page allocations in the live
graph. Each checkout starts a new page lifetime. Slices first consumed
together on a page share an upload node. A later bind inside an existing
slice uses its original producer. Resident buffers from previous frames
are imported. Geometry and sun encoders publish these dependencies before
sealing. Motion and cube replay add their prepared inputs before scheduling
the relevant graph segment. Cube dependencies conservatively include
prepared candidates that may be culled during encoding.

Texture uploads publish a single image version after all supplied mips
and faces are copied. Views share their parent identity. A surface copy
samples the source and loads the destination because the shader may
update only a rectangle. Mid-frame submissions, waits and CPU readbacks
are ordering boundaries. Presentation retains its existing capture and
display steps. Inline shader constants and private ray tracing workspaces
remain local to their encoders. CPU writes still execute immediately.
The graph records their availability for subsequent reads.

The macOS matrix, garage, Rocket cube and Impact TAA recorded 11,075
frames including loading and menus. The last two used 1,024 FIFO entries.
All seven runs passed without strict rejection reports. The audit counted
173,362 buffer upload dependencies, including 23,587 replay dependencies,
and 2,418 texture upload dependencies. These counts measure graph edges,
not bytes or unique transfers. The traces contained no standalone surface
copies or CPU readbacks outside presentation. A separate GPU fixture
copied a 1x1 source rectangle into a 2x2 region of a 4x4 target, checked
every channel, and verified upload, copy, wait and readback dependencies
in standard and SSR modes. The sanitized frame graph and memory checks
passed. Of 168 tests, 167 passed and one lacked a real capture pair.

## 17.21 Whole-frame scheduling

[FrameTimeline](../runtime/render/frame_timeline.h) assigns the earliest
legal wave when each pass enters the live plan. All edges refer to older
passes, so later declarations cannot change that wave. A fence drains
all preceding waves and sets the lower bound for subsequent work. The
timeline spans uploads, shadows, geometry, post-processing, HUD and
presentation. When a heap changes owner across segments, the new writer
waits for all recorded accesses to the previous owner. Within a segment
the placement must already provide non-overlapping lifetimes.

The scheduler projects this order onto the work still available to issue.
For example, camera motion can start later than bloom extraction when
the depth chain is longer than the color chain. Already encoded Metal
passes keep their physical order. Borrowed callbacks run before their
scope returns. Immutable BC and ASTC uploads retain the texture and mip
chain and can cross unrelated encoder boundaries. Consumers, overwrites,
submissions and waits drain pending uploads. Mutable RGBA data and buffer
copies still use their original immediate writes.

With inventory enabled the runtime independently traverses the completed
DAG, compares every wave with the online result and checks the actual
issue order against all versions and fences. The live summary distinguishes
logical waves from issued groups. A wider wave indicates independent
work under the declared dependencies. It does not measure GPU concurrency
or frame time.

Seven muted macOS runs covered 11,129 frames including 6,737 race frames.
The two algorithms agreed on 413,508 nodes and 4,367,745 edges. The
global plan used 176,469 waves across these frames. The backend issued
413,017 groups, including work already encoded as each scope closed.
625 compressed texture uploads ran from owned jobs. The Rocket cube and
Impact TAA runs used 1,024 FIFO entries. The first parallel SSR Stunt
run timed out on the tutorial screen and is excluded. Its standalone
repeat passed on 1,070 race frames. Standard and SSR Metal checks, CPU
memory checks and the sanitized frame graph test passed. Of 169 tests,
168 passed and one lacked a real capture pair.

## 17.22 Frame dispatch and encoder ownership

The live graph owns dispatch for the main frame. The former public
`seal` path and the scheduler that ignored a prefix of the plan have
been removed. The independent verification traversal always sees the
complete plan. Each live node belongs to one of four categories.

| Counter | What completes the node |
|---|---|
| `direct` | A scheduled callback for a single pass or publication of CPU buffer writes |
| `streams` | Closing a graph-owned render encoder after all bindings are known |
| `segments` | Post-processing or presentation callbacks on the frame timeline |
| `deferred` | An owned immutable texture upload |

A render stream fixes its attachments before Metal opens the encoder.
A failed open publishes no versions. Material and geometry reads arrive
during drawing. The graph checks the final inputs and runs required
uploads before closing the encoder. Only uploads to fresh independent
storage may enter the graph while a stream is open. Submissions,
readbacks, another render stream and nested graph dispatch are rejected.
The presentation scope follows the scheduled segment ending in Present
and clears automatically on exit. Resource binding can itself publish
uploads, so segment indices are assigned after binding.

Depth, color, vehicle and material snapshots now declare all participating
textures before opening a single blit encoder. Water, atmosphere and
pre-HUD copies use the same path. The audit compares the number of
streamed passes against the Metal inventory, checks snapshot coverage
and requires the four counters to sum to the number of live nodes.

The graph controls pass boundaries. Draws inside a shared encoder still
follow their original blending order. CPU buffer writes are published
when their bindings are known. Work internal to a presentation callback,
diagnostic captures and private ray tracing operations is not split into
independently schedulable commands.

Seven muted macOS runs covered 11,013 frames including 6,623 race frames.
All 399,947 nodes were accounted for across 123,436 streamed passes,
194,065 single passes, 81,822 segment steps and 624 deferred texture
uploads. The audit verified 3,737,750 dependencies. Rocket cube and
Impact TAA used the minimum 1,024-entry FIFO. There were no strict
rejections. Standard and SSR Metal checks, memory checks and the frame
graph test with ASan and UBSan passed. Of 170 tests, 169 passed and
one lacked a real capture pair. No iOS builds or FPS measurements were
made.
