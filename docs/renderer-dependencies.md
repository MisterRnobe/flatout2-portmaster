# Native renderer dependency audit

See [stage 19.1](scene-dependencies.md) for the current scene consumers,
remaining guest calls and separate RT measurements.

The player can render a race without entering the indirect D3D9 dispatcher.
The guest still supplies state, material inputs and dynamic resource data.
Removing the dispatcher alone would leave that work in place.

## Reproduce the measurements

Build the macOS production player and run the standard 960×540 scenarios.

```sh
python3 scripts/build_macos.py --production
python3 scripts/check_native_races.py --audit-graphics
python3 scripts/check_native_races.py --audit-graphics player
```

The first audit keeps material verification enabled. The second disables
it and leaves Box4 creation until first use. Both collect
per-frame dispatch counts and direct producer counters. Resolve individual
methods with `python3 scripts/d3d9_inventory.py path/to/session.log`.
See [the rendering guide](scene-preview.md#remaining-guest-d3d9-calls)
for the scope of each counter.

## Baseline after the unlit geometry migration

Dispatches cover every completed race Present. The five producer columns
are per-frame averages over complete 120-frame intervals entirely inside
a race. Mixed loading intervals and partial tails are excluded. Material
packets can group several fields. Locks include updates to existing
resources. These counts overlap and do not measure CPU time.

| Scenario | Race frames | Dispatches | Sample frames | Direct state | Blocks | Material packets | Locks | Targets |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1216 | 0 | 1080 | 1076.3 | 261.0 | 338.3 | 83.2 | 2.0 |
| Derby | 1080 | 0 | 960 | 608.8 | 135.6 | 194.9 | 76.7 | 2.0 |
| Impact | 1053 | 0 | 840 | 581.1 | 124.9 | 184.3 | 73.8 | 2.0 |
| Stunt | 1048 | 1048 | 840 | 685.0 | 190.0 | 881.0 | 56.0 | 2.0 |

Each verification run also recorded one synchronous frontend
`PixelShader.Release`. The Box4 check in the packed effect path creates
and releases a shader. Rocket without material verification recorded
zero dispatches across 585 frontend and 1090 race frames.

A separate instrumented Stunt run without verification recorded 1073
deferred `Device.SetVertexShaderConstantF` calls in 1073 race frames.
The sole observed indirect site was `0x004CDA62` in `recomp_0010.c`.
It passes four float4 registers starting at c80 from guest stack memory.
A direct submission must copy the values before the stack is reused,
preserve ordering with draws and consume the same four stack arguments.

Use the matching generated sources when resolving instrumented logs.
The compiled model and material variants have different line numbers
from the shared lift. `graphics_sites.py` reads them from
`work/graphics-sites/obj` by default. Use `--objects` for another build.
Static hook counts include offline effect compiler units and duplicated
lifted instructions. They cannot establish runtime coverage.

## Stunt after direct vertex submission

Run both checks against the production player.

```sh
python3 scripts/check_native_races.py --audit-graphics player --case stunt
python3 scripts/check_native_races.py --audit-graphics registers --case stunt
```

The player recorded zero dispatches in 1020 race and 372 frontend frames.
The comparison run deliberately executed the original setter in all 1064
race frames. Complete counter intervals covered 950 Stunt uploads with
zero mismatches or rejections. Register counters exclude the unfinished
tail after the last 120-frame report. The comparison checks the source
address, range, bytes, return registers and stack. Both runs reported
zero strict draw drops.

## Native material bindings and shader retirement

After migrating packed material bindings, all four macOS scenarios
recorded zero indirect dispatches in both phases with material verification
enabled. Each run verified the Box4 shader. No general state block
operations appeared in the complete producer intervals.

| Scenario | Race frames | Frontend frames | Sampled race frames | Captures | Restores |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1194 | 601 | 960 | 112302 | 112302 |
| Derby | 1071 | 377 | 960 | 53821 | 53821 |
| Impact | 1083 | 379 | 960 | 55827 | 55827 |
| Stunt | 1076 | 371 | 960 | 90240 | 90240 |

The paired commands still run on the render thread. A capture saves
texture storage and sampler keys 1–12. A restore leaves programs, geometry,
shader constants and unrelated texture slots alone. The counters cover
only whole race intervals. General state blocks remain available to other
guest callers, diagnostic tests and the offline compiler.

## Typed material submission

The prepared program now emits texture, sampler, float4 and program fields
directly. The bridge shares resource validation and duplicate filtering
with guest setters. It resolves handles before queueing and copies literal
rows before returning. The guest proxy no longer needs a scratch row.
The retired D3DX field, pass, scope and binding readers had no remaining
production callers.

The four verified macOS runs recorded zero indirect dispatches and zero
strict drops in 4397 race frames. Only complete race intervals contribute
to the producer measurements below.

| Scenario | Sample frames | Material selections | Direct guest setters per frame | General block operations |
| --- | ---: | ---: | ---: | ---: |
| Rocket | 1200 | 156758 | 288.7 | 0 |
| Derby | 960 | 72119 | 188.8 | 0 |
| Impact | 720 | 49122 | 177.7 | 0 |
| Stunt | 960 | 95040 | 326.0 | 0 |

In Stunt, direct guest setters fell from 682 to 326 per frame. The
prepared material writes moved out of that counter. Both builds emitted
843 packets per frame with 1819 fields. These counts measure routing.
Use a separate run without inventory logging for performance comparisons.

## Native program ownership

Prepared materials now own backend program storage alongside the texture
snapshot. Program bindings borrow its stage pointers in FIFO order.
Neither shader needs a guest object at creation or selection. The Metal
check exercises a material without texture slots, retires it while both
programs are live, queries the vertex program through the old interface
and replaces the pair with a pixel-only material. The old interface is
also still used for shaders created directly by the lifted game.

The four-way audit checks the prepared bytes on creation and forces
Box4 through that check even when its pass is unused. The verified macOS
runs covered 4369 race frames with no indirect dispatches or strict drops.
The original shader tokens are still needed for program identity and
guest queries.

## Native textures, geometry and attachments

Prepared materials resolve texture handles when the game supplies them.
Pass selection borrows native texture pointers. The producer also owns
the current stream and index storage and the color and depth views.
Explicit game queries reuse or recreate compatible interfaces on demand.

The macOS audit covered Stunt, Rocket, Derby and Impact with zero indirect
dispatches and zero strict drops. After narrowing texture retention to
pending or queued work, player runs covered another 1223 Rocket frames
and 1056 Stunt frames. In a steady 120-frame Stunt window, surface
retirements rose from 360 to 600 as color and depth interfaces became
short-lived. Both runs reported 600 surface references, 240 target
requests, zero slow surface calls and 0.0 queue synchronizations per
frame. These counters measure guest activity, not GPU allocations or FPS.
The Metal check verifies native view identity across guest release.

## Native resource comparisons and queries

Texture slots, both shader stages and vertex declarations keep native
storage in the producer cache. A new guest wrapper for the same storage
can satisfy a query without changing the state sent to the renderer.
The guest handle table still uses its retirement counter to validate
lookups. Raster, texture stage, sampler and vertex format comparisons
use typed state updates after the guest call has been decoded.

Verified macOS runs covered 4401 race frames across Stunt, Rocket, Derby
and Impact with zero indirect graphics dispatches and zero strict drops.
The steady Stunt queue sample was unchanged at 1016 commands, 249
filtered repeats and 0.0 synchronizations per frame. The benefit of the
cached queries is covered by the Metal fixture. This race sample had
no synchronous state reads even before the change.

## State compatibility cleanup

The shared compatibility header no longer exports the 16 functions for
binding resources, updating raster and sampler state and writing shader
registers. Five virtual methods for raster state, viewport and color/depth
writes were also removed from the host device interface. The original
game method numbers are unchanged.

The producer and the consumer use the same native binding result. A cache
miss still requires an ordered read. Only the guest thread needs to acquire
an interface for the answer. The Metal checks cover cached and uncached
shader and declaration identity, restored stream offset and stride, invalid
slots, and release after unbinding.

The verified macOS audit covered 4465 race frames (1083 Stunt, 1224
Rocket, 1082 Derby and 1076 Impact) with no indirect graphics dispatches
or strict drops. The diagnostic build also passed the Metal checks with
`FO2_ASYNC_TARGETS=0`.

## Stage 12.31 audit

The race runner sets `SDL_AUDIODRIVER=dummy` in the child process and
checks the driver and callback startup in each log. This preserves the
audio clock. Manual launches and the system audio settings are unchanged.

Run `python3 scripts/check_renderer_dependencies.py` to check the macOS
player without launching it. The graphics audit runs this check first.
The production binary linked 10 libraries, including Metal and MetalFX.
No legacy graphics library, lifted D3DX dispatch table, MojoShader parser
or retired state writer was detected. As negative controls, the check
rejected `fo2-effects` for its D3DX table and `fo2-metal` for its shader
parser. The iOS build audit shares the exclusion checks. Stripped builds
can hide local symbols, so this is not proof of on-device behavior.

The following macOS player runs used lazy shader creation. Counts after
the sample column are averages per frame over complete race windows.

| Scenario | Frontend | Race | Sample | Direct state | Material packets | Locks | Targets |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 599 | 1200 | 1080 | 281.1 | 284.2 | 82.2 | 2 |
| Derby | 377 | 1015 | 720 | 185.6 | 150.8 | 75.3 | 2 |
| Impact | 376 | 1082 | 960 | 175.3 | 138.9 | 69.0 | 2 |
| Stunt | 370 | 956 | 840 | 326.0 | 843.0 | 55.0 | 2 |

There were zero indirect dispatches across 1722 frontend and 4253 race
frames. The 3600 sampled race frames also had zero state blocks, legacy
frame operations, ignored fixed-function setters and synchronous state
reads. The previous four verified logs passed the same counter checks.
The player and verified audits now fail on indirect calls in either phase
or legacy state and frame operations in sampled windows. Synchronous reads
are reported separately because explicit queries can legitimately wait.
Register comparison mode keeps its diagnostic calls visible.

Keep the guest dispatcher for unmeasured paths. The original executable
still supplies direct state writes, register indices and resource handles.
The shared render headers have no DirectX SDK includes. The Metal adapter
still interprets original state keys, vertex formats and shader identities.
The offline effects compiler and diagnostic shader translator can stay
outside the player. Before removing direct writers, move their inputs into
prepared content or native scene submissions and repeat the coverage audit.

## Transition coverage and texture residency (13.1–13.2)

The player audit now checks startup video, car selection and pause/resume
in separate runs. A non-strict rejection reports its reason and suppresses
further native submissions until the render thread processes Present.
The producer may already have queued work. Strict races keep counting each
dropped draw. No rejection was injected in the gameplay runs. Secondary
and multi-view counters stayed at zero, so retain the corresponding paths.

Asynchronous DXT uploads use decoded RGBA directly until a CPU operation
requires writable storage. Complete FTX2 block chains also skip the initial
RGBA allocation. Locks and readbacks materialize all levels. Synchronous
creation, targets, depth buffers and cubes keep their existing storage.
Each FAC1 pack can reuse up to four BFS streams. Replacing an archive
invalidates the cached file by device and inode. Payload digests are still
checked on each load.

Set `FO2_EAGER_TEXTURES=1` to restore eager allocation for comparisons.
With `FO2_TEXTURE_STATS=1`, the mip peak counts raw and RGBA bytes owned by
live textures. It excludes compressed blocks, queued images that outlive
their texture and GPU allocations. The process peak is macOS
`getrusage(RUSAGE_SELF)` at the last 120-frame sample. It includes other
allocations and can vary across runs. See the [race checks](scene-preview.md#native-race-checks-115)
for reproduction commands.

Single macOS production runs at 960×540 with standard reflections.
Both modes used the same archive cache. Disabling BC exercises software
decode on the Mac. Device memory and frame times require separate tests.

| Scene | CPU mip peak, eager → lazy (MiB) | Process peak RSS, eager → lazy (MiB) |
| --- | ---: | ---: |
| Rocket, BC | 233.83 → 195.38 | 1208.38 → 1145.11 |
| Water Derby, BC disabled | 548.73 → 370.71 | 1530.45 → 1397.05 |

## Device capabilities and texture selection (13.3)

Each renderer records device features once when opening its device.
Backends populate `DeviceCapabilities` in `runtime/render/capabilities.h`
without exposing API objects or GPU family identifiers to the loader.
The Metal implementation queries BC support directly and uses Apple GPU
family 2 or later for ASTC LDR per the [Metal feature tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf).
The startup line `[FO2 GPU]` also reports the buffer size limit in bytes,
unified memory and availability of the ray tracing API. The latter does
not change the selected reflection mode.

The texture policy is independent of hardware detection. CPU inspection
requires decoded pixels. Otherwise prefer the original BC chain, then
an available ASTC 4×4 variant, then RGBA. Explicit FTX1 entries still take
precedence. FTX2 references the source BC data. The Metal check exercises
a synthetic ASTC block with known color and alpha.

Run the same level twice to compare the selected policy with queued FTX2
chains and actual Metal uploads. Both runs also verify prepared content.

```sh
python3 scripts/check_native_races.py --case rocket --verify-content --audit-graphics verified
python3 scripts/check_native_races.py --case rocket --verify-content --audit-graphics verified --disable-bc
```

During Rocket reset the window program (group 19) can have an unbound
base map while retaining the reflection cube. Only this window variant
allows an empty slot 0. Metal supplies opaque black so the cube reflection
and highlight remain visible. Missing cubes and unresolved handles still
fail validation. The draw-state test covers these cases and the Metal
check reads back the resulting pixel independently of race timing.

## Cooked ASTC textures (13.4)

Use `--astc` when targeting devices that sample ASTC but lack BC. The first
build uses curl, tar, CMake and Clang to build Arm astcenc 5.3.0 under
`work/astc`. The archive SHA-256 is pinned in `scripts/astc_cook.py`.
The helper uses the guest DXT decoder and the encoder's fastest LDR preset.
The transcode is lossy. Compare alpha edges and normal maps before shipping.

FAC1 type 14 uses the key `(14, DXT mode, width, height, DDS SHA-256)`.
The payload concatenates the ASTC 4×4 blocks of each original mip, largest
first, with 16 bytes per block even for the final 2×2 and 1×1 levels.
The matching FTX2 descriptor supplies the level count and archive location.
The cooker resolves archive overrides before deduplicating by source digest.
Subsequent builds at the same output path reuse matching chains after
checking the directory, expected size and payload hash. Use a fresh output
path to force re-encoding. A zero texture bound omits both FTX2 and ASTC.

The loader checks the original archive data and retains DXT for CPU reads
and partial updates. Metal samples the ASTC variant until CPU access restores
writable pixels from DXT. Missing or corrupt variants use the ordinary DDS
loader when BC is unavailable. The Metal check uses distinct ASTC and DXT
colors to verify the switch.

To exercise the ASTC path on a BC-capable Mac without replacing the default pack,
run the following after building the production player.

```sh
python3 scripts/prepare_content.py gamedata --output work/astc/fo2-content.bin --astc
python3 scripts/check_content.py work/astc/fo2-content.bin
python3 scripts/check_native_races.py --case rocket --verify-content --audit-graphics verified \
  --content-pack work/astc/fo2-content.bin --disable-bc --require-astc
```

In the local game archives, 3,112 FTX2 paths shared 2,497 ASTC chains.
The optional pack grew from 272,312,404 to 2,001,043,616 bytes. The original
BFS files are still required.

Single verified Rocket runs on macOS at 960×540 with standard reflections
gave the following results. Starting positions varied. The CPU mip counter
excludes compressed blocks, including the additional ASTC copy. Process RSS
includes other allocations. These samples do not predict iOS frame times.

| Selected path | CPU mip peak (MiB) | Process peak RSS (MiB) | Chains | Metal compressed mip uploads |
| --- | ---: | ---: | ---: | ---: |
| Original BC | 195.38 | 1139.94 | 187 | 926 |
| ASTC with BC disabled | 195.38 | 1250.25 | 187 | 816 |
| RGBA with BC disabled and no ASTC payload | 421.31 | 1511.67 | 0 | 0 |

## Streamed geometry and GPU completion (13.5)

Dynamic vertex and index storage, inline indices and the text overlay use
shared Metal pages alongside constants. Pages start at 256 KiB and each
slice starts at a 256-byte boundary. The completion handler returns pages
to the pool after GPU execution. The free list retains at most 16 MiB.
If a readback splits a frame with motion draws still pending, their buffers
stay alive through the retained slices and Metal commands and those pages
skip recycling. Static geometry retains its versioned resident buffers.

Single-stream scene draws move the non-indexed start or positive base vertex
into the source offset. Vertex validation supplies the last byte needed.
Negative base vertices retain the original index adjustment. Arbitrary
programs and instanced layouts keep their original addressing. The index
upload covers exactly the requested indices.

`runtime/render/upload_ranges.h` reuses a previously uploaded slice when the
same owner and revision cover the requested byte range at a compatible
alignment. This also covers repeated geometry in shadows and motion.
Unowned sources always copy. Each submission clears the lookup table before
Metal can return the pages.

Use `FO2_BUFFER_BASELINE=1` for the previous geometry path and
`FO2_BUFFER_STATS=1` for 120-frame reports. The runner compares intervals
whose endpoints both fall in a race. Geometry bytes measure CPU copies
into Metal buffers, including resident uploads. Page counts also include
constants. The saved byte counter only counts range cache hits.

```sh
for mode in baseline pooled; do
  python3 scripts/check_native_races.py --audit-graphics player --case derby --case rocket --buffers "$mode"
done
```

Single macOS production runs at 960×540 with standard reflections and a
60 FPS cap. Geometry counts cover complete 120-frame race windows. CPU
time averages the two complete 300-frame render-thread reports after
scenario readiness. The runs vary in visible geometry and race placement.

| Scene and path | Race frames sampled | Geometry MiB/frame | New geometry buffers/frame | New upload pages total | CPU ms/frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Derby baseline | 840 | 57.21 | 76.07 | 0 | 7.52 |
| Derby pooled | 960 | 2.47 | 0.05 | 0 | 1.76 |
| Rocket baseline | 1080 | 62.49 | 82.35 | 0 | 6.45 |
| Rocket pooled | 1080 | 2.37 | 0.27 | 1 | 2.17 |

## CPU geometry copies (13.6)

Scene and sun-shadow capture compare the entire incoming vertex and index
ranges independently against owned snapshots. A match counts against the
capture budget and pins the snapshot. Changed bytes are copied immediately,
including deformation at an unchanged address. Guest pointers stay on the
producer thread. Particle strips allocate scratch space on the first repair
or when diagnostic capture needs a copy.

On discard, clear the previously written span. Storage and registry uploads
can skip the part they immediately overwrite. Guest locks expose zeroed
bytes before writing. Readers holding an old snapshot keep its contents.
The GPU upload pool and completion rules are unchanged.

Run `python3 scripts/check_native_races.py --case rocket --case impact --audit-graphics player --buffers pooled`.
With `FO2_BUFFER_STATS=1`, each 120-frame report separates CPU geometry
traffic from Metal uploads. The table uses complete racing windows on Mac
with the same upload pool before and after the CPU changes. All byte counts
are KiB per frame. Clearing includes the guest mirror, backend storage and
scene registry. Matched bytes still incur comparison reads.

| Run | Frames | Mesh copied | Mesh matched | Cleared |
| --- | ---: | ---: | ---: | ---: |
| Rocket before | 960 | 2021.07 | — | 3458.40 |
| Rocket after | 1080 | 348.28 | 1902.98 | 1785.42 |
| Impact before | 960 | 1909.37 | — | 3456.00 |
| Impact after | 960 | 427.15 | 1712.17 | 663.23 |

Race trajectories and visible geometry vary. These counters measure logical
writes at specific boundaries. They cannot establish a frame-time improvement.
The strip counter measures candidate bytes and repair measures the subset
copied for corrections. Pose output, command arena copies and dynamic
uploads remain separate.

## Metal instancing and binding cache (13.7)

The color pass combines consecutive draws in a single submission with
identical resolved vertex and index buffer addresses, byte offsets, index
count and topology. Vehicle parts and puddles retain individual draws.
Motion history, environment capture and coverage still visit every object.
The two depth-only sun tiles each sort their own visible list by cutout
texture and geometry. Alpha-tested leaves never share a batch with solid
casters. The vertex shader selects a separate transform and layout per
instance. Inline parameters fit 19 scene or 51 shadow instances per call.

Pipeline, depth state, fragment texture and sampler bindings are cached
within the active encoder. Pass changes, blits and atmosphere draws invalidate
the cache. Shadow encoder state is independent.

Use the 13.6 race command with and without `--batch-baseline`. The control
sets `FO2_BATCH_BASELINE=1` to issue one draw per item and disable the
binding cache. Both modes use the same shaders and geometry upload pool.
The following Mac averages use complete 120-frame racing windows with
batching enabled. Each pair compares logical items to encoded draw calls
in the same frames. Binding counts cover only the four cached state types.

| Run | Frames | Scene items → calls | Sun items → calls | Bindings issued | Bindings skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1200 | 576.98 → 507.27 | 434.89 → 427.58 | 308.41 | 1355.68 |
| Impact | 960 | 357.55 → 344.64 | 345.51 → 330.56 | 225.89 | 474.05 |
| Derby | 840 | 513.04 → 504.06 | 480.19 → 476.35 | 245.00 | 605.82 |

Traffic varies with camera position and collisions. Draw counts exclude
post-processing, motion replays and other encoders. Sorting costs CPU time
and its net frame-time effect needs separate measurement on the target device.

## Transformed geometry and shadow visibility (13.8)

Static track surfaces and trees already have camera tests in the producer.
The renderer now tests transformed scene objects before binding geometry.
A visible first vertex keeps the object immediately. Otherwise the test
uses local bounds from the current vertex snapshot, including deformation.
The camera planes include off-axis projection and the native depth sign,
with a guard for jitter. Identity transforms remain available for the
reflection probe. Puddles keep their separate path. Hidden moving objects
still enter motion history. Since 17.14 their empty slots can be skipped
when grouping neighboring visible instances in the same submission.

The sun pass reuses the bounds computed during cascade selection. A caster
outside the camera may still shadow a visible receiver. For each inward
camera plane, project the most favorable box corner and bound the distance
the shadow can travel away from the sun while satisfying that plane. Reject
only when the intervals have no common distance, allowing four far-cascade
texels for filtering. A camera or projection change invalidates reuse of the
filtered shadow map. Missing bounds or unsupported projections retain draws.

Run the 13.6 race command with and without `--cull-baseline`. The control
sets `FO2_CULL_BASELINE=1` and retains existing track and cascade selection.
In `[FO2 CULL]`, objects and casters count candidates before the new tests.
Unused casters count once each. Skipped tile entries and shadow triangles
count each affected cascade separately, before instancing.

| Mac run | Frames | Transformed objects skipped / tested | Scene triangles skipped | Casters skipped / tested | Tile entries skipped | Shadow triangles skipped |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1200 | 1.86 / 279.30 | 871 | 195.98 / 377.77 | 208.21 | 29918 |
| Impact | 960 | 0.66 / 197.74 | 241 | 156.37 / 342.03 | 178.81 | 53798 |
| Stone Skipping (launch screen) | 720 | 0 / 801 | 0 | 14 / 160 | 14 | 389 |

These are per-frame averages within each enabled run. Camera motion and
collisions vary between runs. Capture, validation and shadow gathering on
the producer still occur. Measure CPU and GPU time on the target device
before drawing conclusions about frame rate.

## CPU shadow gathering (13.9)

The producer builds a bounding volume hierarchy when the immutable track
table changes. A node outside both sun cascades skips its descendants.
The remaining surfaces pass the original cascade test in table order,
preserving cutout texture selection and the index budget. A small or
unsupported table falls back to the full scan.

For other casters, check buffer ranges first. Reuse local bounds and index
validation independently when the owner, revision, offsets, counts and
layout match. A guest object address selects a cache slot only. The bounded
cache holds weak references. A transform change always recomputes cascade
membership, and an object outside both cascades skips the index scan.
Unowned CPU geometry still gets fresh bounds. The camera-dependent receiver
test remains in the renderer because a different projection can consume the
same shadow view.

Run `python3 scripts/check_native_races.py --case rocket --case impact --audit-graphics player --buffers pooled`
with and without `--gather-baseline`. The control sets
`FO2_GATHER_BASELINE=1` to scan all track entries and revalidate all meshes.
Both modes retain the renderer visibility tests from 13.8.
`[FO2 GATHER]` reports groups of 120 producer views. Timings cover gathering
on the producer thread, including off-camera selection. They exclude track
setup, Metal encoding and GPU work.

| Mac run | Views (full / optimized) | Full ms/view | Optimized ms/view | Track surfaces skipped / total | Vertex scans reused / total | Index checks avoided / total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1200 / 1080 | 1.011 | 0.641 | 2517 / 2773 | 45882 / 53307 | 85164 / 94598 |
| Impact | 960 / 1080 | 0.863 | 0.605 | 377 / 465 | 28360 / 54961 | 72656 / 101261 |

Counts are averages per optimized view. Avoided index checks include cache
hits and early cascade rejection. These are separate runs with different
starting positions and collisions. The timings are indicative and do not
measure a change in FPS. The CPU tests compare exact surface order and
cascade masks against exhaustive selection for 500 camera and light pairs.

## Material preparation and Metal state lookup (13.10)

The guest producer compares the full material name bytes and the tiled
flag before reusing a surface classification. The bounded cache owns its
names. Textures, shader selection and blend state are still read live.

The Metal renderer keeps 128 recent entries for each of the pipeline,
depth/stencil and sampler tables. A hint selects a candidate. The same
field writer compares every byte on lookup and builds an owning binary
key on a miss. The pipeline key includes the actual vertex program, linear
output mode and stencil attachment. Entries in the owning maps stay alive
until renderer teardown. Rehashing preserves node addresses.

The native scene pass compares lighting and cascade parameters byte for
byte within the current encoder. Changing the fragment buffer in slot zero
invalidates cached lighting. Ending the pass, blitting or drawing atmosphere
invalidates all cached bindings. The Metal check draws two materials with
the same geometry, pipeline and texture, then checks the two lighting results.

Use the 13.9 race command with and without `--material-baseline`. The control
sets `FO2_MATERIAL_BASELINE=1` and keeps the existing compiled Metal states.
`[FO2 MATERIAL CACHE]` reports 120-frame windows. State hits count full key
builds avoided. Constant hits count skipped inline fragment writes.
The two counters cover different operations. All table values after the
frame count are averages per frame for the enabled runs on Mac.

| Run | Frames | Name hits / requests | Pipeline hits / requests | Depth hits | Sampler hits | Constant hits / requests | Inline KiB saved |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1080 | 36.4 / 37.8 | 256.5 / 279.4 | 279.4 | 390.9 | 111.0 / 130.7 | 11.57 |
| Impact | 840 | 32.9 / 32.9 | 101.9 / 116.5 | 116.5 | 99.9 | 84.3 / 103.0 | 8.90 |
| Stone Skipping (launch screen) | 840 | 56 / 58 | 1500 / 1541 | 1541 | 2037 | 110 / 130 | 11.50 |

In one optimized CPU microbenchmark (`tests/state_keys_check.cpp`, clang++
-O2), 100,000 warm pipeline lookups across 16 repeated states took 20.35 ms
with full keys and 3.81 ms using recent entries. This isolates lookup time.
Camera positions and collisions differ between race runs, so these figures
cannot establish an FPS improvement.

## Material commands in the render FIFO (13.11)

The producer still groups up to 16 ordered writes in a logical material
pass. It seals only the populated fields into stable pages owned by each
frame. The render thread applies these fields before the attached draw,
scene submission or state update in the same queue slot. Context and
ray-only mode must match. Recording, synchronization, retirement, uploads,
material binding snapshots and presentation keep standalone boundaries.
The producer never patches an already published command. Constant payloads
remain in the frame arena. Material pages reset after a completed drain or
when the previous Present fence permits frame storage reuse.

Run `python3 scripts/check_native_races.py --case stunt --audit-graphics player --buffers pooled`.
Use `--fifo-baseline` for separate fixed-size passes or `--small-fifo` for
a 1024-entry ring. The producer inventory reports logical passes as
`packets` and actual published entries as `slots`. Each fused pass saves
one slot. Field sizes compare populated StateUpdate bytes to the old
fixed MaterialPass allocation. The figures exclude inline geometry,
constant payloads, page slack and the ring allocation.

| Mac run | Race frames | Logical passes | Fused | Standalone | Published slots | Slots saved | Material KiB/frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stone Skipping control | 960 | 843 | 0 | 843 | 2871 | 0% | 428.09 |
| Stone Skipping | 840 | 843 | 781 | 62 | 2090 | 27.2% | 56.84 |
| Stone Skipping (1024 slots) | 960 | 843 | 781 | 62 | 2090 | 27.2% | 56.84 |
| Rocket | 1200 | 298.0 | 235.4 | 62.6 | 978.6 | 19.4% | 28.50 |
| Impact | 960 | 149.6 | 89.4 | 60.3 | 555.1 | 13.9% | 12.59 |

All counts after the frame column are per-frame averages. Stone Skipping
uses the launch screen. Rocket and Impact savings use fused / (slots + fused)
within each run. These figures measure queue traffic and imply no change
to the number of GPU draws.

## Static scenery draw calls (13.12)

Within one color submission, adjacent immutable surfaces can share a draw
when their vertex buffer, layout and topology match, their world transform
is identity and their indices already address the buffer from vertex zero.
The renderer copies 16-bit indices in submission order into a frame upload.
Strip joins repeat both endpoints and pad odd boundaries to preserve winding.
Runs stop at 262144 indices. Motion-tracked geometry, vehicle parts, layered
bodies and puddles keep the existing paths. Coverage and reflection capture
still visit each item. The shadow pass is unchanged.

Run `python3 scripts/check_native_races.py --case stunt --audit-graphics player --buffers pooled`
with and without `--static-baseline`. Both runs retain instancing and the
binding cache. Mac averages over complete 120-frame racing windows follow.

| Scene | Frames | Items/frame | Joined items | Runs | Scene calls | Joined indices KiB/frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Stone Skipping control | 960 | 1430 | 0 | 0 | 1014 | 0 |
| Stone Skipping | 960 | 1430 | 562 | 90 | 542 | 115.01 |
| Rocket | 1080 | 534.86 | 264.29 | 40.02 | 235.35 | 127.90 |
| Impact | 840 | 370.43 | 138.40 | 26.61 | 242.80 | 51.73 |

Stone Skipping used the launch screen. Total geometry uploads increased
from 585.09 to 640.49 KiB/frame as some individual index uploads disappeared.
Rocket and Impact have no paired control. Joined items minus runs measures
consolidation before accounting for any prior instancing. Draw counts alone
cannot establish a frame time improvement.

## Joined index buffer reuse (13.13)

The scene planner determines run boundaries and sizes before copying any
indices. A first sighting uses the frame arena. A second matching request
creates an immutable Metal buffer, and later hits skip assembly and upload.
The key covers topology and ordered index slices. Each hit verifies source
ownership, revision, offset and count. Vertex and material bindings are
resolved independently. Normal Metal command buffers retain the encoded
resources through completion, so eviction never overwrites in-flight data.

The LRU holds up to 512 runs and charges up to 4 MiB for index payloads
and range records. Driver allocation granularity, container overhead and
resources retained by outstanding GPU work are outside that budget.
Expired sources are pruned every 60 frames. Oversized runs and allocation
failures keep the frame upload path.

Use the 13.12 command with and without `--index-baseline`. Both modes
join the same geometry. The Mac measurements below average complete
120-frame racing windows. Hit rates count runs. Saved bytes measure
joined indices reused directly from the cache.

| Scene | Frames | Runs/frame | Hit rate | Uploaded KiB/frame | Saved KiB/frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stone Skipping control | 960 | 90 | 0% | 115.01 | 0 |
| Stone Skipping | 960 | 90 | 100% | 0 | 115.01 |
| Rocket | 1200 | 39.89 | 96.8% | 4.34 | 129.49 |
| Impact | 960 | 20.60 | 95.8% | 2.16 | 39.11 |

Stone Skipping kept 542 scene calls for 1430 items with either setting.
The first partial window includes warm-up and is excluded. Rocket and
Impact use counters from moving scenes without paired control runs.
These results do not measure frame time.

## Versioned scene stream reuse (13.14)

A Rocket trace showed duplicate copies of matching vertex ranges in the
sun and color passes. The command-local range cache only remembers the most
recent slice for each owner. Other meshes in the same buffer can displace it.

After a range miss, the renderer counts demand for each versioned scene
snapshot. A later frame may upload a complete immutable binding once the
previous requests have cost at least that many bytes. Draws starting two
bytes into a word get a separate binding starting at byte two, keeping the
Metal index offset aligned. A revision or ownership change invalidates the
binding. Already encoded draws retain their buffers. Unowned geometry,
unversioned poses and generic draw streams continue using the frame pool.

The cache accepts sources up to 512 KiB, with up to 256 owners per alignment
and 8 MiB of payload across both tables. Expired owners and entries idle for
120 frames are pruned every 60 frames. Allocation failure, capacity pressure
and first use all retain the normal range upload path.

Run `python3 scripts/check_native_races.py --case stunt --case rocket --case impact --audit-graphics player --buffers pooled`.
Use `--stream-baseline` for the control. The Mac measurements below average
complete 120-frame racing windows in KiB/frame. Scene demand counts requests
after command-local hits. Served includes the request that creates each
binding. Net copies avoided subtract the full uploads from bytes served.

| Scene | Frames | Scene demand | Served | Full uploads | Net copies avoided | Total geometry uploads |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Stone Skipping control | 960 | 210.12 | 0 | 0 | 0 | 533.54 |
| Stone Skipping | 960 | 210.12 | 160.37 | 0 | 160.37 | 371.49 |
| Rocket control | 1080 | 890.74 | 0 | 0 | 0 | 1395.80 |
| Rocket | 1080 | 842.31 | 560.24 | 2.80 | 557.44 | 771.69 |
| Impact | 960 | 243.01 | 99.21 | 0 | 99.21 | 314.58 |

Stone Skipping kept 542 scene calls and 182 shadow instances. Shared
bindings also let the shadow pass group them into 83 calls versus 103.
Moving runs vary in view and visible objects. Use their within-run net
copy counters for comparisons. These runs do not establish an FPS gain.

## Streamed sprite geometry (13.15)

The material adapter labels world sprites separately from screen overlays,
including those that share the same shader. In the Rocket control, sprites
accounted for 399.90 of 423.83 KiB/frame of non-scene stream uploads.
The category includes textured scenery and effects. The overlay category
also includes screen effects and is not an isolated HUD measurement.

Large indexed triangle batches with the 24-byte sprite layout can pack
each four vertices into 68 bytes instead of 96. This retains four float3
positions, one common BGRA value and two opposite float2 UV corners.
Every quad must pass exact color and UV bit checks. Gradients, rotated UV
layouts that fail those checks, strips, overlays, negative base vertices
and ranges under 4096 bytes keep the regular path. The Metal vertex function
reconstructs the original attributes from the rebased vertex ID. It uses
the original index stream and draw order. Trace capture sees the original
layout. Consecutive passes can reuse the same packed slice by source,
revision and exact byte range until command submission.

Use the 13.14 race command with and without `--quad-baseline`. The table
shows Mac averages over complete race windows, in KiB/frame. Saved counts
28 bytes per packed quad on actual uploads. Repeated passes are counted
separately as range reuse. Total covers the four non-scene stream categories.

| Scene | Frames | Sprite vertices | Overlay vertices | Other vertices | Indices | Total | Saved |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Stone Skipping control | 960 | 280.69 | 33.09 | 4.95 | 0.21 | 318.93 | 0 |
| Stone Skipping | 960 | 200.95 | 33.09 | 4.95 | 0.21 | 239.19 | 82.09 |
| Rocket control | 1080 | 399.90 | 7.71 | 12.23 | 3.99 | 423.83 | 0 |
| Rocket | 1080 | 292.40 | 7.89 | 12.36 | 3.92 | 316.58 | 100.36 |
| Impact | 960 | 131.60 | 8.98 | 9.69 | 1.16 | 151.42 | 48.99 |

Visible batches vary across runs. Use the saved column for the effect of
packing within each run. Packing adds a CPU validation pass and changes
GPU vertex reads. These byte counters do not establish a frame time gain.

## Frame timing (13.16)

Use the production Mac build and run each command separately, with the
game window visible. The runner uses SDL dummy audio, a 960×540 window,
standard reflections and the existing scene counters. The profile mode
turns off reference material verification. It saves a profile.json file
beside each session log.

```sh
python3 scripts/check_native_races.py --profile --case stunt --case rocket --case impact
python3 scripts/check_native_races.py --profile --case stunt --profile-cap 240
python3 scripts/check_native_races.py --profile --case stunt --profile-cap 240 --profile-size 1920x1080
```

The game and render threads sample their own CPU clocks once per successful
frame. Wall time spans consecutive game presents including pacing. Pace
measures the elapsed duration of the frame limiter, including wakeup delay.
The render thread also measures drawable acquisition and command slot
waits. GPU time sums Metal command buffer execution durations by frame,
including any earlier submissions for that frame. Completion callbacks may
arrive out of order. Other GPU queues and display latency are outside this
measurement. CPU threads, waits and GPU execution overlap.

The analysis skips 120 frames after scenario readiness, checks render
dimensions and requires samples from both CPU threads and all numbered
submissions. At least 120 complete frames and 99% coverage are required.
FPS is the reciprocal of mean wall time. The 120 and 240 profiling caps
disable display sync on the Mac Metal layer. The standard runner stays
at 60 with normal display sync. High-cap runs measure game throughput,
not physical display refresh.

Mac results use milliseconds (median / p95). CPU columns measure the
individual threads. The 240 column setting is a requested upper bound.

| Race | Size | Cap | Frames | FPS | Wall | Game CPU | Render CPU | GPU |
| --- | --- | ---: | ---: | ---: | --- | --- | --- | --- |
| Stone Skipping | 960×540 | 60 | 931 | 60.0 | 16.64 / 19.80 | 2.32 / 4.43 | 3.50 / 7.44 | 4.37 / 5.89 |
| Rocket | 960×540 | 60 | 933 | 60.0 | 16.61 / 19.62 | 2.20 / 3.29 | 1.57 / 2.20 | 4.16 / 6.77 |
| Impact | 960×540 | 60 | 908 | 59.1 | 16.59 / 19.54 | 2.06 / 2.97 | 1.59 / 2.29 | 2.97 / 5.81 |
| Impact repeat | 960×540 | 60 | 1168 | 60.0 | 16.63 / 19.27 | 2.65 / 3.76 | 1.79 / 2.44 | 3.35 / 5.44 |
| Stone Skipping | 960×540 | 240 | 1616 | 100.0 | 9.95 / 11.40 | 3.11 / 4.60 | 4.89 / 6.68 | 4.34 / 6.50 |
| Stone Skipping | 1920×1080 | 240 | 1631 | 100.0 | 10.02 / 10.88 | 3.66 / 4.34 | 4.38 / 5.28 | 6.51 / 9.30 |
| Stone Skipping repeat | 960×540 | 240 | 1627 | 100.0 | 9.77 / 11.01 | 2.33 / 2.66 | 3.53 / 3.92 | 4.32 / 5.98 |
| Rocket | 960×540 | 240 | 1604 | 100.0 | 9.99 / 11.34 | 2.60 / 4.34 | 1.56 / 3.19 | 3.76 / 6.56 |

Median frame pacing was 12.77–14.28 ms at 60 and below one microsecond
at 240. The last two runs also enabled the existing physics log. Repeat with
`python3 scripts/check_native_races.py --profile --case stunt --case rocket --profile-cap 240`.
Rocket had one counted physics step in all 1605 measured intervals. The
stunt launch screen counted zero steps in 1627 intervals and still ran
at 100 FPS. This suggests checking the game loop timer before changing
physics or spending more time reducing GPU work at this resolution.

The first Impact run included one 225.87 ms frame (621). Game CPU was
2.77 ms, render CPU 3.47 ms and GPU 4.08 ms with no frame limiter wait.
The stall remains unexplained. The repeat peaked at 20.38 ms. The two
high-cap runs with physics logging also had isolated slow frames of
53.34 and 26.41 ms. The report retains the slowest matched frame and
counts intervals over 25 ms to expose spikes outside p95.

## Content preparation (14.1)

See the [content audit](content-audit.md) for FAC1 coverage, archive timings and remaining runtime conversions.

See the [stage 15.1 scene loop audit](scene-loop-audit.md) for original CPU loops, range attribution and the four-race baseline.

## Remaining dependencies

This inventory predates stage 16. For current scene selection and queue
ownership see the [stage 18.1 producer audit](scene-producer-audit.md).

- Scene capture accepts selected geometry in `runtime/guest/scene_capture.inc`.
  Unhandled cases can still execute the original loop. Compare capture
  attempts, queued draws and strict drops before retiring each loop.
- The material producer still submits individual fields. Move each input
  into the scene submission that consumes it. Verify draw
  ordering, shader selection and visible results before removing its writer.
- Dynamic buffer lock mirrors, texture uploads, surface copies and explicit
  resource queries still use guest handles. Preserve data through GPU
  completion and check offscreen passes and readbacks independently.
- Menu rendering, loading, diagnostics and the offline effect compiler
  exercise different interfaces. Keep their coverage separate from strict
  race checks when removing method tokens or guest object layouts.

## Stage 16.2 — common render state and program selection

- `runtime/render/render_state.h` owns the live and recording copies,
  register ranges, transform multiplication and compiled snapshot edits.
  StateRecorder takes a concrete state so resource rebinding keeps its
  original ownership and view refresh rules.
- `runtime/guest/graphics_state.h` translates the lifted game's numeric
  raster and sampler keys and maps shader constants to material properties.
  The original values remain available for queries.
- `runtime/render/material_selector.h` validates the nominated program
  against current bindings. Its independent bytecode classifier is still
  available for comparison. Race and frontend selections use the same
  texture input contract and Metal program binder.
- The Metal adapter still owns concrete storage references, device lifetime,
  binding of native resources, shader construction, diagnostic hooks and
  draw submission. The guest still produces individual state changes.
  The next packet work can reuse the selector without calling Metal.

The standalone `tests/render_common_check.cpp` fixture builds with C++17
without the guest or Metal headers. `tests/guest_graphics_state_check.cpp`
covers the ABI translation separately. Both run in test_render_capabilities.
The four race checks after the selector extraction covered 4,320 primary
camera frames with zero program mismatches or declined ranges. After moving
the numeric key decoder, CPU and Metal checks and the garage scenario passed.
Rocket passed another 1,200 camera frames including pause and resume.
The garage exercised car selection but recorded no glass draws.

See [open renderer review items](renderer-defects.md) for reproduction
criteria independent of this extraction.

## Stage 16.5 — independent object resolution

The render thread resolves a grouped object after its preceding uploads.
`runtime/render/resolved_object.h` combines the pass's DrawState and
MaterialState with the cumulative description from GroupBuilder. Missing
fields come from this fixed input. An explicit empty binding clears a slot.
The resource adapter supplies native images, streams, indices, layouts and
program identities. The result owns its values and retains resource storage
through shared references. It has no guest handles or pointers into the
packet arena.

The material selector, geometry validation, particle repair and submission
consume those inputs. Only optional HUD and particle dumps need the original
registers or storage metadata. The compatibility adapter publishes the final
cumulative description on reaching a capture/restore boundary or packet end.
A packet split therefore also carries forward the preceding pass values.

This contract separates resolution order from draw order. A newer upload can
overwrite the same buffer, and transparent draws and target dependencies
still require ordering. Single bound batches take a snapshot at consumption
and still depend on preceding FIFO bindings. They lack the producer-side
description available for grouped objects.

The material FIFO fixture resolves two objects in reverse order, reuses the
packet arena and modifies the original constants. It checks explicit unbind,
inherited targets, partial matrix writes, raster state and geometry.

## Stage 16.6 — single material draws

The FIFO now has two scene payloads, mesh submissions and object packets.
The producer no longer submits a bare MaterialBatch for later interpretation
by drawBound. SingleObjects in runtime/guest/object_snapshot.h takes the
known stream, index binding, textures, programs, declaration, object pipeline
fields and valid constant rows at the draw site. An unknown binding inherits
the pass and a known null binding clears the slot. Sparse row copies preserve
holes. Frame storage pins the referenced resources and owns the copies until
the corresponding Present fence or a complete drain.

Single draws use the same GroupBuilder, resolver and material draw function
as sorted objects. They only read the pass. Their captured fields must not
be published back as setters. Ordered prefixes still update the pass for
subsequent commands. Targets, viewport, raster fields outside ObjectPipeline
and values invalidated by synchronous calls still come from that pass.
Mutable vertex/index contents still obey upload order. OpDraw remains
available for ordinary geometry outside the material submission API.

The FIFO fixture covers a producer cache reset, explicit texture unbinding,
sparse vertex and pixel constants, arena growth and resource release on
reset. The player audit counts singles separately from sorted objects.
inheritedGeometry counts single draws lacking an explicit stream or a
required index binding. This counter measures binding presence, independently
of geometry range and program validation on the consumer.

## Stage 16.7 — material-local textures and samplers

A queued material selection now opens a producer-side MaterialScope.
Writes to its declared texture slots and sampler keys stay local. The
producer can answer binding queries from these values, including explicit
nulls. It leaves the pass cache intact. Publication retains texture owners
and shares the same immutable MaterialSampling across draws until another
write. A full drain or Present fence retires the corresponding arena.

The grouped and single resolvers apply local inputs after the ordinary
material fields. Closing the selection discards its overrides without
touching device state. Group packets contain no binding boundaries and the
FIFO no longer has OpMaterialBindings. Metal publishes the final persistent
group properties once. This also removes the scratch copy of the complete
device state for regular sorted groups.

The original wrapper entry points still delimit selections. A synchronous
compatibility device without scene packets retains its capture/restore
implementation. An ordinary OpDraw inside a selection can use a temporary
view of the device. Player race checks require zero uses of both paths.
Unrelated state blocks and render target lifetime are unchanged.

## Stage 16.8 — float constants and numeric caches

MaterialState is now the source for float queries. The guest adapter builds
the inverse row mapping at compile time from the same materialSlices
function that writes native fields. When one row feeds several properties,
all receive identical bytes. A compact index covers unmapped rows. Vertex
and pixel storage for those rows grows independently on demand, with zero
for unwritten entries. Full 256-row banks are reconstructed only on request,
including the optional bytecode translator. State blocks retain their
selected ranges for capture and replay.

ObjectMaterial now carries typed pipeline values only for raster and sampler
settings. The final numeric query keys live once on the persistent group.
Single draws omit those keys. Material slices go straight to native fields
and only unmapped rows carry additional compatibility spans. The producer
no longer mirrors fixed-function texture stages. Such a query may now
require a synchronous read. Producer float rows still support redundant
write filtering, capture and original guest queries.

The table compares C++17 sizeof results in bytes on arm64 macOS against 53fdbae.

| Type | Before | After |
| --- | ---: | ---: |
| GraphicsState | 18,128 | 9,984 |
| Shadow | 9,776 | 8,456 |
| ObjectMaterial | 656 | 608 |
| GroupPacket | 128 | 176 |

The two numeric key vectors moved from each material to the group header.
These sizes exclude vector allocations, shared resources and the static
inverse lookup tables. They do not measure total application memory.

## Stage 16.9 — isolate the game graphics ABI

The game still reads numeric state and records state blocks. The entry points
in `runtime/guest` preserve those values. Both direct updates and group
construction decode addressing, culling and comparisons through GraphicsState.
PipelineState stores named alpha and fog fields. Binding a draw packs these
fields into the uniform slots expected by existing material shaders.

The compatibility queue, backend handles, state recorder, register storage,
material pass and group resolver now live under `runtime/compat`. Its
`metal_adapter.cpp` owns the connection to Metal and the optional diagnostic
callbacks that inspect original shader rows and buffer locks. The adapter
still handles resource lifetimes, ordered uploads and legacy state queries.

`runtime/render/resolved_object.h` describes the inputs to a native material
draw. The resolver stays on the producer side. Metal material and frontend
drawing compile separately in `runtime/d3d9_metal/material_draw.cpp`.
`tests/test_renderer_boundary.py` checks compiler dependencies for that unit
and, with the Apple SDK and SDL2, for `renderer.mm`. It excludes the game,
compatibility, SDK shim and MojoShader headers from both paths. This check
covers included headers. It does not prove that the entire game can link
without the adapter.

## Stage 16.10 — preserve attachments across temporary passes

The lifted functions at `005AAD40` and `005AADB0` share two private scratch
slots at `008DA7CC` and `008DA7D0`. The first function queries the current
color and depth surfaces. The second binds them again and drops both handles.
No other direct access to either slot appeared in the generated game units.

When the producer knows both bindings, it saves the two storage references
in one slot and restores them through ordered ColorTarget and DepthTarget
updates. A known null depth binding explicitly disables depth. The lifted
code still sets Z-enable and restores the viewport. The frame arena keeps
the views alive through consumption, even if the next pass rebinds them.
Device reset clears the saved slot. Unknown bindings, synchronous rendering
and disabled async target queries retain the original pair of calls.

The SURFACES counters distinguish explicit target queries (`targets`),
native restores (`targetPairs`) and texture subresource queries (`levels`).
They describe CPU operations. A surface handle does not imply a new GPU
texture allocation.

## Stage 16.11 — transient texture targets

The setter at `005AAE60` selects level zero of a 2D texture or the face
specified by the third argument for a cube. Its local surface serves only
as the source of a color-slot-zero update. The producer now looks up the
texture, validates its kind and subresource, and retains the native view
in the current frame arena. The same color binding helper updates the
viewport for this path and for target restoration.

A successful bind leaves the local surface null, so the lifted epilogue
skips Release. The original depth selection still runs. If the device or
texture is unavailable, the type or face is invalid, or async targets are
disabled, the original code runs with its stack unchanged. Surface queries
for transfers, locks and queries that escape the setter still publish handles.

In the SURFACES report, `mipTargets` counts direct bindings, including
`cubeTargets`. The latter counts face selections. The player loop audit
requires activity and zero explicit level queries in complete race windows.

## Stage 16.12 — upload directly into texture levels

Four lifted call sequences temporarily acquire a surface, call the memory
converter and release the result. The acquisition sites at 005A9BB0,
005ADDF0/005ADE0C, 005AE2BA/005AE2D6 and 005AE863/005AE87F now keep the
texture handle, face and level local to the lifted function. The converter
receives the original ten arguments and the selected subresource. A direct
upload leaves the private output slot empty and skips the paired release.
The hook applies to each overlapping entry in the generated units.

The existing surface path handles shared child views, unavailable textures,
the reference comparison and unrecognized call sites. The renderer still
orders writes after earlier commands. The startup block converter writes
decoded pixels to native storage and updates the compressed shadow after
the upload succeeds. No temporary guest lock buffer is needed for this
operation. Whole-texture copies continue to use ordered texture copy
commands.

At the first temporary pass after startup or reset, the producer can lack
the current attachments. It reads both views in one ordered operation and
then uses the ordinary saved-target pair. The race audit accepts zero
published surfaces with evidence of attachment restores and texture binds.
The player additionally requires direct uploads and zero surface handles
throughout the reported storage inventory.

## Stage 16.13 — texture metadata and copies

The lifted loaders read mip counts at 005AD9AE and 005ADB21 from the
native image. At 005AE157/005AE173 and 005AE6E8/005AE705 the only consumers
of the level descriptor compare width and height. Both 2D and cube paths
use a local pair of dimensions and skip writing the guest descriptor.
The producer validates the object kind, descriptor and mip range.
An unavailable producer, a declined lookup or a graphics-site trace
preserves the original call and guest stack layout.

At 005AEAB4 the game supplies a destination in ECX and a source object on
the stack. After device validation the producer queues the same texture
copy as the compatibility handler. Both paths invalidate destination
shadows and enqueue the transfer before subsequent releases in the FIFO.
The transfer still consumes bandwidth. The hook matches specific call
sites and argument layouts because slot 13 can also mean a surface lock.

## Stage 16.14 — 2D texture writes

The two full-level loaders use typed begin/end calls at 005AE1DA/005AE248
and 005AE76E/005AE80B. The rectangle helper at 005AEA1F and its tail return
at 005AEA8D use the same path. A nonzero upper word means the call ran,
including when the lower word contains an error. A decline leaves the
original stack sequence intact. Cube locks take an additional face index
and retain their separate calling convention.

A fresh or discarded level uses zeroed guest staging. Repeated plain
writes read the current pixels in FIFO order. PixelStorage can read and commit
rectangles with a row stride larger than the payload. This covers both
1024×576 and 320×240 video frames in larger textures. The Metal adapter
changes only the selected raw bytes and still converts the level for sampling.
Discarded rectangles, read-only locks, repeated compressed edits and storage
without row access retain ordered mapping. NFSU2_ASYNC_TEX=0 forces it.

The producer hands the filled span to the upload command. It frees that
guest allocation only after the consumer publishes completion through the
FIFO tail, including completion of any DXT decode. A drain reclaims the
remaining spans. If another span would exceed 8 MiB of outstanding pinned
payloads, the producer copies it to the command arena. This limit excludes
open writes and backend storage. The GPU does not dereference guest memory.
