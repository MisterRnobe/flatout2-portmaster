# Native scene rendering

## Build profiles

The macOS release (`python3 scripts/build_macos.py --production`) and
all iOS builds define
`FO2_NATIVE_ONLY`. They always select native scene rendering and strict
race submission. HDR defaults on. No MojoShader objects, bytecode translator
or generated fixed-function shader path are linked. The original executable
still creates guest objects, reads shader bytecode through `GetFunction`,
updates constants and requests device state. Shader identities select
native materials. Unrecognized draws are skipped and logged.

The macOS developer build (`python3 scripts/build_macos.py`) keeps the
translator for comparisons, shader-corpus tests and experimental RT.
Set `FO2_NATIVE_SCENE=1 FO2_SCENE_HDR=1 FO2_NATIVE_STRICT=1` to exercise
native routing in standard or SSR races. Use `--metal-check-memory` and
`--metal-check` on either binary. The developer build additionally checks
translated shaders and fixed-function rendering.

The following switches describe developer experiments. `FO2_SCENE_UNLIT=1`
selects the texture-only path. `FO2_SCENE_NORMALS=1` selects a geometry
diagnostic that bypasses the material filter. The hooks target the prepared EXE.

At 0x557060 the producer validates a complete sorted group. The hook emulates
ret 4 after a successful OpScene enqueue or when all validated static
bounds in the group lie outside the camera frustum.
The caller still owns queue cleanup. Unsupported geometry, split views,
disabled render threading and the off-camera RT population use the original
pass loop. An incompatible render target or pipeline error discovered on
the consumer disables future submissions. Already skipped guest passes
cannot be replayed and may be missing in that frame.

The queue pins revisioned CPU snapshots through the existing Present fence.
Metal retains static buffers and uses completion-fenced upload pages for
changing data. Identical streamed bytes qualify for reuse after two frames.
The render thread receives positions, index ranges, camera, projection and
world transforms without reading guest memory. The producer resolves the
first texture wrapper of opaque families 0–2 and passes its existing texture
through the same FIFO as uploads and releases. No texture pixels are copied
by the scene packet. Recognized XYZ layouts use float2 UV0 with repeat and
linear mip filtering. Missing handles, unsupported layouts and blended materials
stay on the original path. Layered paint uses the separate vehicle path below. A texture found incompatible
only on the render thread falls back to normal shading.

## Static track and foliage

The view's environment links to a track owner at +0x1804. Its surface
array contains both world-space and local-space meshes. The producer
indexes resident static world geometry using the static object records
and known trunk/branch materials. Cached bounds refer to pinned buffer
snapshots. Replacing a tracked buffer invalidates the index. The camera
pass tests the game's candidate boxes against all six clip planes. The
shadow pass independently selects from the index, including off-camera
surfaces. It does not depend on these meshes having appeared in a previous
frame. Unrecognized or dynamic meshes are excluded from this index.

Hooks at 0x555A60 and 0x555B60 replace complete eligible trunk and branch
queues (10–12) and consume the guest queue only after successful publication.
The native branch pass uses one 0.5 cutoff on texture alpha times vertex
alpha for both color and depth. The original two-pass blended fringe is
approximated. Far billboards, the alternate instanced path and generic
transparent materials remain on the guest renderer. Set `FO2_SCENE_TREES=0`
to keep the original tree passes. `FO2_SCENE_SHADOWS=foliage` displays the
visibility mask with only branch casters enabled.

For an isolated macOS test use `FO2_TEST_SCENARIO=auto-race`,
`FO2_TEST_LEVEL=timberlands`, `FO2_REFLECTION_MODE=standard` and
`FO2_NATIVE_SCENE=1` with the session directory and gamedata below.
Omit `FO2_TEST_SCENE`. Set `FO2_SCENE_DRIVE=1` for the motion test.
`FO2_SCENE_STATS=1` logs the source surface count, indexed subset,
static and leaf caster counts and per-queue tree draws.

## Layered terrain

The native path also handles opaque family 3 with a 40-byte XYZ, normal,
UV0, UV1 layout or a 28-byte XYZ, UV0, UV1 layout without specular. Like the game’s pro_lightmapped_spec shader, it multiplies
a baked color map on UV0 by a repeating surface texture on UV1. The two
alpha channels mask the sun highlight. Since the diffuse map already
contains lighting, the shader estimates the direct fraction from the sun
and ambient gains and attenuates only that fraction in shadow. This is
approximate. The surface receives shadows but does not cast them.
Set `FO2_SCENE_TERRAIN=0` to leave these groups on the original material path.
The terrain draw and triangle counts in `FO2_SCENE_STATS=1` are a subset
of the native totals. Glossy terrain writes a mask from both texture alpha channels.

## Experimental lighting

The active view points to an environment record via view + 0x1a4
(environment + 0x30). The producer reads SunPosition, SunColor, AmbientColor
and both intensities once per view. Invalid values select unlit shading.
The packet stores a world-space direction toward the sun separately from
material properties. The shadow pass attenuates only direct illumination.

## Cascaded sun shadows

The lit native path uses two nested, camera-centered orthographic regions in
light space. They span 32 m and 128 m across with a common 256 m depth
range. Each uses a 1024 x 1024 tile of one Depth32Float atlas (8 MiB).
Projection centers snap independently to the texel grid. A 3 x 3 comparison
filter stays within its tile. The outer 18% of the inner half-width blends
into the second cascade. The far edge fades into full visibility.

* `FO2_SCENE_SHADOWS=0` skips shadow preparation and rendering.
* `FO2_SCENE_SHADOWS=mask` displays sun visibility on native surfaces.
* `FO2_SCENE_SHADOWS=cascades` shows near in green, far in blue and
  uncovered surfaces in gray. Shadowed areas are darker.
* `FO2_SCENE_OFFCAMERA=0` limits collection to the original view queues.

The first eligible group snapshots opaque mesh instances from 20 queues.
The producer also walks current car hierarchies and independently moving
parts within 80 m using the off-camera selector. This is read-only and
skips visible nodes, queued transforms and unsupported instanced nodes.
It handles up to 128 extra nodes, with at most three LODs per node.
The static index adds opaque surfaces and alpha-tested branches separately.
Other transparent materials and unloaded geometry are excluded.

The renderer uploads each caster once per shadow pass and reuses it across
the tiles. Projected mesh bounds select the tiles, omitting far draws for
objects fully inside the inner 79% with room for PCF. Only native materials
receive shadows, including layered terrain. The pass can interrupt the color
encoder. Normal and unlit modes skip it.

With `FO2_SCENE_STATS=1`, SHADOW reports unique snapshot entries, draws per
tile, additional off-camera mesh instances, selector failures and producer
wall time. A mesh can contribute to both tiles. Coverage excludes depth
draws but includes their encoding in native CPU time.

The shader uses transformed normals, or face normals and packed diffuse
color for XYZ + diffuse geometry. The latter uses D3DCOLOR byte ordering.
Base color is decoded from sRGB. Light values are treated as linear gains.
Fallback roughness is estimated per family (0.80, 0.55, 0.36), with dielectric
Fresnel and GGX specular. Lighting can exceed 1 in shader registers.
Without HDR layers, highlights are compressed and encoded to sRGB in the material shader.
The shared display target is SDR.
With HDR disabled, original post-processing still affects the result.

For a moving macOS test use the command below with `FO2_NATIVE_SCENE=1`,
`FO2_SCENE_DRIVE=1`, `FO2_CAR_PROBE_MOTION_CAPTURE=1` and `FO2_SSR_CAPTURE=1`.
The isolated derby test applies the saved throttle and brake bindings. Set
`FO2_SCREENSHOT_DIR` to collect frames. Omit the preview and rays flags for
timings. The native log reports counts over 120 presentation frames. Upload
bytes cover dynamic geometry pages only, excluding static creation, uniforms,
guest copies and the rest of the renderer.

## Reproduce on macOS

Run from the repository root with the private game data and an existing save.
Use a fresh session directory on each run. Quit the game after the capture.

```sh
python3 scripts/build_macos.py --host-only
session=$(mktemp -d "$PWD/work/metal/scene.XXXXXX")
python3 scripts/prepare_test_scenario.py --source gamedata --session "$session" --scene scripts/scenes/derby-puddle.json
FO2_METAL_SESSION_DIR="$session" FO2_TEST_SCENARIO=auto-race \
FO2_TEST_LEVEL=water-derby FO2_TEST_SCENE=derby-puddle \
FO2_REFLECTION_MODE=standard FO2_SKIP_LOGO=1 FO2_SKIP_INTRO=1 FO2_SSR_CAPTURE=0 \
FO2_SCENE_CAPTURE=1 FO2_SCENE_PREVIEW="$session/preview.ppm" FO2_SCENE_RAYS=1 \
work/metal/fo2-metal "$session/gamedata" --windowed
```

A first build requires omitting `--host-only`. Capture alone logs group and
instance counts. A preview path requests a single offscreen normal image at
race view 60. The optional rays flag runs the existing Metal acceleration
structure and CPU reference checks on the same triangles. The report and
mesh/distance images go in `scene-rays` alongside the preview. Unsupported
devices can still run the raster pass.

## Boundaries

* `guest/scene_reader.h` reads sorted groups at 0x557060 before the engine's
  material pass loop. 0x553CA0 is only one of its callers. Each 16-byte record
  contains object, world matrix, sort key and flags. Zero world means identity.
  0x5AD450 supplies the layout for geometry and pending uploads.
* `scene/frame.h` and `scene/geometry.h` are C++17 and depend on no platform
  graphics headers. Geometry accepts 16-bit indexed triangle lists and strips
  with float3 positions at byte zero. Camera-relative XYZ, triangle indices
  and per-triangle instance IDs are owned by TraceScene. Its forward axis is
  negative Z. The live shader uses the projection at 0x8E5F40. The snapshot uses its symmetric scale and depth terms.
* The D3D9 bridge mirrors buffer uploads and retires handles. Both passes use
  the same owned geometry. CPU streams are copied before submission.
  A different resource provider can consume the same mesh ranges. Guest keys
  have no cross-frame lifetime guarantee.
* `d3d9_metal/scene_preview.inc` owns the offscreen pipeline and device-specific
  ray pass. Materials, transparency, shader deformation, shadow passes and
  off-camera geometry are outside this preview. A successful group read does
  not imply every mesh or vertex layout is supported.

## Timing

Run separate races with `FO2_FRAME_LOG=1` and the preview disabled.
Compare the default path with `FO2_SKIP_DRAWS=encoder` (skip Renderer::draw)
and `FO2_SKIP_DRAWS=adapter` (skip Device::draw). These destructive visual
diagnostics only affect race draws. They retain Present, uploads, clears,
copies and other work. The frame log includes physics step counts. Neither
mode isolates pure GPU time. The one-frame preview waits for its own GPU work and is unsuitable
for performance measurements.

## Measuring draw coverage

Set `FO2_SCENE_STATS=1` at launch, optionally with `FO2_NATIVE_SCENE=1`.
Each `[FO2 COVERAGE]` record averages 120 consecutive race presents.
Leaving a race discards the partial window. The three values per path are
encoded draws, submitted triangles (including instances and strip degenerates)
and render-thread CPU milliseconds. The three percentages follow the same order.
Lines and points contribute draws only. Counts cover the main draw calls in
Renderer::draw and Renderer::drawScene, including UI routed through those calls.
They exclude clears, blits and separate post-processing encoders.
The renderer's SSR passes and diagnostic overlays have a separate
`renderer(draws,tris)` field and are excluded from the game percentages.
`d3d9_total` counts all encoded device draws in the window, including
rare cases where the rounded per-frame average prints as zero. A device
call replaced by scene postprocessing can still take CPU time.

CPU scopes include Device::draw, direct material batches and Renderer::drawScene
(per packet). They include preparation even if a draw is skipped. They exclude
guest packet building, state changes outside those scopes, presentation and GPU
execution. Timing adds overhead, especially on the per-draw path.
The D3D9 draw buckets use first match in printed order, starting with the
recognized driver skin vertex shader. Render state alone cannot identify assets.

Set `FO2_SCENE_INVENTORY=1` for a breakdown of the remaining guest draws.
Each `[FO2 DRAWS]` line reports average calls and triangles per frame over
the same window. The keys are the original draw's shader hashes, stream 0
stride, category and hexadecimal state bits. From low to high the bits
indicate depth test, depth write, blend, alpha test, stencil, HUD boundary
and membership in the linear scene. A HUD boundary identifies only the
recognized start of HUD rendering. The generic blend and cutout buckets
can each include several material families.

The separate `[FO2 SCENE]` sample describes a single producer frame.
Rejected groups fail queue or group reading before packet construction.
Attempted counts direct packets only. A successful enqueue does not guarantee
a draw. Groups outside the intercepted queues never enter these counters.

### Experimental unified HDR scene

Set both `FO2_NATIVE_SCENE=1` and `FO2_SCENE_HDR=1`. During races the first
full-size lit pass decodes the background into a private linear RGBA16Float
target. Native draws share it with compatible translated shaders using the
same depth buffer. Those shaders decode RGB after alpha testing and any remaining guest fog,
preserving source alpha for blending and target alpha for ambient occlusion.
Projection changes, incompatible passes and scene copies can force an early
resolve to SDR. The HUD stays in SDR.

On macOS the game skips its original color grading and bloom pass after
option setup at 0x005AA3B2 when the visible race has queued lit textured
geometry for unified HDR. Each command arena carries its own decision.
The existing Present fence checks that the renderer opened the HDR layer.
A missed layer retains guest postprocessing until a completed scene
confirms a new HDR seed. Empty menu frames cannot clear the failure.
The first scene submission publishes race visibility before queuing the
packet, even if the host has not polled input since the physics step.
Set `FO2_SCENE_DIRECT_POST=0` to retain the original pass sequence.
Prepared materials select native projected passes for these strips.
Use `scripts/check_native_races.py --case derby --guest-post --transition exit --audit-graphics player`
to check the forced sequence with strict draws and binding checks.
With `FO2_SCENE_STATS=1`, `[FO2 POST]` counts bypassed and retained calls
per 120 visits to the guest pass. In the native renderer summary,
`seeds` and `hdr_resolves` count background decodes and SDR conversions,
`linear_draws` counts translated draws sharing the target, and
`replaced_post` counts skipped draws over the reporting interval.

Set `FO2_SCENE_UNIFIED=0` to diagnose separate native layers.
This can also expose the original fullscreen passes.
RT uses separate layers too. Shadow debug views, unlit and normal previews
bypass HDR.

* `FO2_SCENE_EXPOSURE` sets a linear multiplier (1.12 unified, 0.78 separate, range 0.05–8).
  Setting an explicit multiplier locks exposure. A peak-based shoulder
  compresses highlights before sRGB encoding.
* `FO2_SCENE_AO=0` disables screen-space occlusion. Four depth samples
  estimate the tangent plane, then eight offsets at two radii estimate
  occlusion and local light transfer. The resolve uses the indirect
  luminance fraction encoded in layer alpha to attenuate ambient light.
  Alpha zero still means uncovered. Only previously drawn depth is visible.
* `FO2_SCENE_BOUNCE=0` disables local color transfer independently. By
  default it follows AO. Only covered pixels in the current HDR layer
  contribute. This approximation misses off-screen and earlier-layer light.
  Thin geometry and depth discontinuities can cause artifacts.
* HDR materials use a sky and ground ambient tint. Baked and tiled terrain
  colors are decoded separately before multiplication. The specular term
  is reduced to keep terrain highlights under control.
* Both shadow cascades interpolate adjacent 3×3 PCF footprints using 16
  nearest comparisons. Samples are clamped to the current atlas tile.

Extra resolves increase bandwidth and pass count. Compare matching camera views with HDR disabled before enabling on
mobile devices. The output remains SDR.

### iPhone build

Regenerate older Xcode projects with `scripts/build_ios.py`. The app uses
native Metal on the Home Screen and in automated runs. HDR defaults on.
The launcher controls resolution, FPS, anti-aliasing and SSR.

### macOS development launch and atmosphere

Run the development binary from the project root after a host build.

```sh
FO2_RENDER=1920x1080 NFSU2_SCREEN=1920x1080 \
FO2_NATIVE_SCENE=1 FO2_SCENE_HDR=1 \
./work/metal/fo2-metal "$PWD/gamedata" --windowed
```

`FO2_RENDER` controls the internal render size (default 720x480).
`NFSU2_SCREEN` controls window size independently. For a smaller window
with Full HD rendering, set only the latter to 1280x720.

### Environment materials

Lit HDR draws use the presets in `runtime/scene/environment.h`. The guest
reader validates the inline or heap-backed material name at offset 112.
Only a material category crosses the renderer boundary. Tree queues already
distinguish trunks from leaf cards. Unrecognized names and vehicle paint
keep their previous shading. Set `FO2_SCENE_ENVIRONMENT=0` to compare with
the previous material shaders. With `FO2_SCENE_STATS=1`, the `[FO2 ENV]`
line reports submitted mesh counts by category over each 120-frame interval.

* Asphalt, soil, mud and concrete use different roughness and relief scales.
  Tiled terrain keeps its baked diffuse map. Local slopes modulate direct
  light and the original alpha mask gates GGX highlights on meshes with
  normals. SSR uses the same roughness preset for terrain receivers.
* Metal uses a partially metallic finish with tinted highlights and a
  hemispherical sky approximation. Leaf cards transmit light towards
  the viewer when backlit. Trunks use a separate bark relief scale.
* Relief is estimated from filtered diffuse color gradients. Paint and
  markings can look raised. Slopes are limited and fade as the pixel
  footprint grows. These settings do not change collision or geometry.

### Shallow puddles

In unified HDR, standard and SSR modes can replace static `window_fresnel`
overlays. Set `FO2_SCENE_PUDDLES=0` to retain the guest draw. The producer
checks the queue, shader, blend mode, vertex layout, upward normals and
height range. If a group contains unsupported geometry the entire group
stays on the original path. This is a visual heuristic, independent of
collision data. Pools, other water shaders and RT keep their own paths.

The renderer welds UV seams and marks the rim on a private vertex snapshot.
The shader reads the opaque depth buffer to fade shallow intersections and
reject foreground objects. It blends a dark wet margin and a Fresnel-weighted
sky reflection over the road. World-space waves perturb the reflection
direction and sun glint. SSR uses material tag 14 and the shared normal
attachment. Screen-space misses retain the sky approximation.

With `FO2_SCENE_STATS=1`, `puddle` counts submitted meshes. SSR inspection
marks visible puddle receivers cyan and includes them in the water pixel
counts. The separate physics-based water replay counters are unchanged.

### HDR post-processing

Unified HDR applies sky shading, bloom, exposure and color correction in
linear space during the first eligible resolve, before the HUD. There is
no full-size SDR copy for atmosphere in this path. Separate layers retain
the earlier SDR atmosphere pass. The original sky geometry remains active.
Effects drawn after an early resolve cannot contribute to HDR bloom.

* `FO2_SCENE_ATMOSPHERE=0` disables the entire atmosphere group.
* `FO2_SCENE_AUTO_EXPOSURE=0` keeps the base exposure fixed. Otherwise,
  a 16×9 grid samples the linear scene before bloom. The geometric mean
  of bounded luminance drives a correction between −0.65 and +0.85 stops.
  Two 1×1 GPU textures retain exposure between frames. Brightening is
  slower than darkening. Resizing or interrupting the sequence resets it.
* `FO2_SCENE_BLOOM=0` skips highlight extraction and two Gaussian passes.
  Both scratch textures are RGBA16Float at one quarter of each dimension.
* Native stats count graded frames (`atmosphere`), exposure updates
  (`metered`) and completed bloom chains (`bloom`).

### Spatial antialiasing

The first unified HDR resolve in a race frame runs an analytic variant of
SMAA 1x by default. Set `FO2_SCENE_SMAA=0` to disable it. The resolve writes
tone-mapped color to a private RGBA8 texture. Three Metal passes detect
local luma contrast, search up to 12 pixels in each direction and blend
along the stronger axis. The search integrates coverage from the crossing
edges directly. This implementation uses no reference lookup textures or
dedicated diagonal search. It preserves alpha and limits blending across
thin features. There is no frame history or subpixel reconstruction.

The HUD and later SSR composite are outside the filter. Extra storage is
10 bytes per render pixel (RGBA8 color, RG8 edges and RGBA8 weights),
about 19.8 MiB at 1920×1080. The `smaa` counter reports filtered frames.
An SSR inspection saves `smaa-input.ppm` and `smaa-output.ppm` for the
same frame. The latter replays the final blend using its saved weights.

### Camera-relative daylight

The atmosphere pass reconstructs world rays from the first full-size lit
native packet. It uses a Rayleigh-like wavelength response, approximate
forward aerosol scattering and a solar disc aligned to the shadow light.
Camera translation does not move the sky. The level supplies direction and
intensity each frame. There is no independent time-of-day simulation.

This runs inside the existing pass. The original background still supplies
cloud contrast and the coverage estimate from luminance and clear depth.
A bright transparent effect at far depth can be mistaken for sky. The
original sky draw and its cost remain. Set `FO2_SCENE_SKY=0` to restore
the previous screen-space tint without disabling glow and grading.

### Aerial perspective and distant vegetation

Unified HDR reconstructs the world-space ray and distance from depth in
the existing resolve. Extinction combines a blue-biased air component and
exponential height fog with a 24 m scale height. The lower quartile of
static mesh base elevations estimates the valley floor for each track.
Forward scattering follows the level sun. The first 8 m stay clear. The
HUD and clear-depth sky are excluded. Transparent surfaces without depth
writes inherit the background distance and can still carry guest fog.

* `FO2_SCENE_HAZE` scales both components from 0 to 4 (default 1). Zero
  disables aerial perspective independently of the sky and bloom.
* `FO2_SCENE_FAR_TREES=0` keeps the original vegetation queues. With lit
  HDR enabled, the default adds missing static trunks and crowns from
  175 to 300 m, and secondary foliage from 90 to 165 m. These bands use
  horizontal distance to mesh centers and respect the camera frustum.
  The original far clip and other objects' visibility rules remain unchanged.
  An empty or unsupported queue retains the guest path.
* With `FO2_SCENE_STATS=1`, the tree log shows additional meshes (`extra`)
  and the resulting draw calls (`batches`). Distant meshes share resident
  vertex buffers and use per-frame indices. Extra foliage adds GPU work.

### Vehicle finish

In standard and SSR modes with native rendering enabled, family 2 groups can submit
directly through the scene queue. Each group needs two 2D skins and two cube
maps plus a 36-byte position/normal/color/UV layout on every mesh. The alpha
byte at offset 27 blends the damage texture. The scene pipeline uses the
current world and camera transforms, track lighting, sun visibility and
optional HDR. This estimates illumination independently of the guest paint
constants.

Tires, suspension springs and front windshields use the same scene queue. Recognition
requires a matching queue, program, family, blend mode and material name.
Every item needs its own transform and a 32-byte position/normal/UV
layout. Missing resources or an unsupported item leave the entire group
on the guest path. Before submission, the scene module applies either
`y += x * w` (program 11) or `y *= w` (program 12) to spring positions,
using the fourth parameter from the object and preserving authored normals.
Set `FO2_SCENE_VEHICLE_PARTS=0` to disable these three material categories.

Drivers use the sorted slot 17 group at `0x00557140` (program 26, family 17).
Each entry supplies a palette descriptor. The CPU blends two bone transforms
per vertex from the packed color bytes, then stores positions relative to
the root translation. The opaque shader uses the diffuse lighting cube.
Invalid groups, missing resources and unsupported layouts fall back to the
guest loop. Set `FO2_SCENE_DRIVERS=0` to force that loop.

Both deformations produce a separate 32-byte vertex stream per item.
Motion replay retains the previous stream for TAA and MetalFX. With
`FO2_SCENE_STATS=1`, `drivers` and `springs` count native draws while
`driverPoses` and `springPoses` count matched items with changed local
positions during motion replay.

Tires use the diffuse lighting cube, track lighting, sun visibility and
a threshold of 8/255 on texture alpha before blending. Windshields use the
environment cube, a Fresnel term and destination transmission. The shader
uses a shared approximation of the observed glass coefficients. Both
materials write depth and participate in motion replay.

Set `FO2_SCENE_BODIES=0` to compare with the previous Metal body shaders
fed by guest draws. RT, non-SSR debug views, unavailable maps and unsupported
layouts retain that route. Set `FO2_SCENE_PAINT=0` to request original layered programs.

The native stats field `direct_body` counts meshes submitted by scene packets.
`body` counts specialized draws over paint candidates remaining on the guest
queue. `glass` counts specialized guest glass draws. `tires` and
`windshields` count direct meshes and contribute to native draw coverage.

On the guest queue, optional `Draw::vehicleMaps` inputs share the paint UVs and can replace paint
and damage or add tangent-space normals and linear RGB parameters (roughness,
metallic, clearcoat). There is no asset pack loader or automatic tire/chrome
classification. Ordinary cars still use the authored reflection mask.

For a reproducible vehicle selection in the isolated auto-race setup,
add `FO2_TEST_FLATMOBILE=1` (menu index 40, asset directory Car_41) or
`FO2_TEST_ROCKET=1` (menu index 43, Car_44). Rocket takes priority if both
are set. Use Timberlands with `FO2_SCENE_DRIVE=1` and
`FO2_CAR_PROBE_MOTION_CAPTURE=1` to capture both jets under throttle.
Grid placement, opponents and lighting angles can vary between runs.

### Vehicle fades and driver silhouettes

During a fade the material queue handles the layered paint and damage maps,
reflection cube, lighting cube and per-vertex damage alpha. Blended driver
meshes and the separate silhouette pass both read the original two bone
weights and row offsets from a packed color. Their native vertex programs
use the palette starting at c37 and clip rows c33–c36. The mask takes its
intensity from c95. Opaque scene packets keep the CPU pose path described
above. The game controls the timing and blend state.

With `FO2_SCENE_STATS=1`, `faded_paint` and `faded_driver` in `[FO2 LIT]`
count these blended batches. The driver silhouette contributes to `masks`.
The active ghost body effect (slot 38) selects blended paint. The skin
effect (slot 26) selects the blended driver only when its depth, blend,
alpha test and vertex layout match. Unsupported program pairs retain
device dispatch.

For a Timberlands run with `FO2_TEST_SCENARIO=auto-race`,
`FO2_TEST_LEVEL=timberlands`, `FO2_TEST_ROCKET=1` and `FO2_SCENE_DRIVE=1`,
set `FO2_SCENE_RESET_CAPTURE=1` to steer right after launch, release
the throttle and brake from 6.8 to 8 seconds, then tap Reset at 9.5
seconds after scenario readiness. In the macOS race check, compare
`[FO2 RESET]` key frames with `[FO2 RESET DECISION]` for the same human
player. The input and manual request must coincide, followed by reset
timer activation by key release. With `FO2_SCENE_INVENTORY=1`, the first
blended body draw per 300 presents logs its frame and requests a screenshot.
The check requires a grouped draw after activation and nonzero paint
and driver counts in that draw's reporting window.

### Vehicle glass and projected shadows

In standard and SSR races, the material queue handles the remaining
verified car glass program. Its vertex shader uses the per-draw world
transform, eye position, Fresnel coefficients and transmission. It shares
the environment reflection and fog calculation with the guest draw path.
A separate 36-byte window layout supplies position, normal, packed tint
and UV. Its program blends the base texture with a reflection cube using
view angle and base alpha, then adds a highlight from cube alpha. The
`glass` counter includes both programs.
The front windshield group above uses its own material. Set
`FO2_SCENE_DIRECT_GLASS=0` to compare with the previous glass path.

Each car also has a projected shadow independent of the sun cascades.
The game allocates and clears the target, binds the geometry and supplies
the projection and filtering parameters. The direct mask pass renders
position-only meshes into that target without depth. The receiver pass
filters four samples and multiplies the road color using the game's blend
state. On Timberlands with eight cars, the observed targets were 256×256
with five silhouette draws per car and one receiver draw per car.
`FO2_SCENE_CAR_SHADOWS=0` routes both steps through the original device
draws. It keeps shadows visible.

With `FO2_SCENE_STATS=1`, the `[FO2 LIT]` fields `glass`, `masks` and
`projections` count these direct draws over 300 presents. The separate
`[FO2 NATIVE]` field `glass` continues to count guest draws only.
Unsupported resources, render states or programs keep the device path.
RT keeps the previous routing.

### Strict race diagnostics

Set `FO2_NATIVE_SCENE=1 FO2_NATIVE_STRICT=1` for standard or SSR races.
The switch defaults off in developer builds. RT keeps its device path. During a
visible native race, an unclassified material batch is consumed without
trying shader-pair identification or replaying a device draw. Rejected
scene packets are skipped individually. Direct device draws return success
without encoding. State, uploads, resource lifetimes and presents continue.
Inventory mode can still compare successful selections against shader IDs
for diagnostics. It cannot change which program is drawn.

Search stderr for `[FO2 STRICT DROP]` and `[FO2 STRICT]`. The first
occurrence of each signature includes frame, reason, GroupProgram number,
stride and raw shader IDs. Flag bits 0 through 5 mean depth test, depth
write, blending, alpha test, stencil and indexed geometry. For scene packet
failures, bindings describe the current device state. Every 120 presents
and on leaving the race the summary counts all skipped submissions.
Only 64 signatures per window are retained. Overflow counts omitted
occurrences. A scene packet can contain multiple meshes.

`post_candidates` is a subset of `dropped` matching original fullscreen
color correction and bloom programs. The tag alone does not establish
that an effect was replaced. With `FO2_SCENE_INVENTORY=1`, look for
`[FO2 PROJECTED POST]` on the first successful submission of each native
projected program. For a negative test set
`FO2_SCENE_LIT_MATERIALS=0` and look for additional `program-state` drops.

### Race HUD and screen effects

During a native race outside RT, orthographic draws with known
programs and layouts can use the scene queue for textured HUD elements,
vertex-color fades, dual-UV alpha masks and flares. The 16×16 visibility
target has separate position-only, alpha-tested and clip-space filtering
passes. The position-only pass also accepts a 36-byte mesh stride.
The alpha-tested and filter passes retain their narrower layout checks.
Renderer slots 15, 22, 27 and 37 share the default static effect.
Projection distinguishes its HUD use from perspective sprites. Slots 16,
23 and 41 supply vertex color, flare and race map draws. Slots 42–47 and
24 select visibility and filtering on the small target even when the host
race flag changes between physics updates. The game
retains ownership of textures, constants, vertex data and draw order.

Both paths use the same HUD boundary test for scene processing and SSR.
Only qualifying alpha-blended draws with ordinary textures can trigger
that boundary. Perspective draws sharing the HUD program stay outside
the overlay route. Recording and replay retain their existing device path.

Set `FO2_SCENE_HUD=0` to disable these direct draws for comparison.
With `FO2_SCENE_STATS=1`, `[FO2 OVERLAY]` reports boundary candidates
(`hud`), other screen draws (`effects`) and mask/filter draws (`visibility`)
over 300 presents. With inventory enabled, compare their sum with
`screen` in `[FO2 GROUPS]` to count draws still identified by shader ID.

### Foliage and particle shaders

With native rendering enabled outside RT, the scene queue supports two
Metal programs for known 24-byte XYZ/color/UV batches.
The static 2x program doubles RGB only. Its tinted variant multiplies vertex
color and alpha by the per-draw tint before texture sampling. The alpha-tested depth pass and
blended edge pass retain the game's thresholds. The dynamic modulate
program multiplies texture by vertex color for effects including turbine
flames. Static perspective meshes without depth writes also use modulate.
Blend factors come from each draw, so additive light and translucent
smoke can share a program. Particle simulation, emission and strip repair
are unchanged. Orthographic HUD draws and sampled render targets are excluded.

### Frame command queue

The asynchronous queue carries explicit draw ranges, clear regions,
surface transfers and presentation commands. The guest decoder converts
primitive counts to vertex or index counts before enqueueing. Triangle
fans expand to triangle indices in the adapter. Inline draws copy their
vertex and index data into the frame arena together. The adapter creates
transient native buffers and clears stream zero and any inline index
binding after submission. Buffer mirrors and queued writes use the same
geometry storage. A failed presentation still releases the frame wait.

The original game still needs the guest device for initialization,
synchronous queries, object lifetimes and state-block handles. A native
queue command alone does not imply a native material. Use the coverage
and strict-mode counters to check this.

### Movies, menus and loading screens

With the native scene enabled, `runtime/scene/frontend.h` recognizes the
orthographic textured and solid-color draws outside races. Movie frames
use the existing VP3 decoder and texture uploads. The selector checks
program identity, vertex layout, projection, bound images and geometry
ranges. The Metal backend uses the native sprite and color shaders with
the current blend, sampler, viewport and scissor settings. These 2D draws
do not require a depth target or trigger the race HUD transition.

The garage uses the vehicle paint program with damage and reflection
textures, diffuse lighting for the other parts and the vehicle glass
shader for windows. These passes keep the garage depth and blending
settings and require a depth attachment and the expected images.

Unknown programs and incompatible inputs use compatibility drawing
outside races in developer builds. Native-only builds skip them and log
`frontend-draw`. Set `FO2_SCENE_INVENTORY=1` to see `[FO2 FRONTEND]` counts
every 120 presents and on entry into a race. The final field counts
rejected draws in native-only builds or compatibility draws otherwise. `FO2_SCENE_HUD=0` disables the native overlay routes,
including this selector. The race strict-mode counters are separate.

The engine and lifted D3DX effect code can submit texture, program,
constant and pipeline changes through the same encoder as recorded effect
replay. A verified device descriptor and argument count are required. Simple
consecutive pushes become local C arguments. Split control flow keeps the
original stack arguments. Recording and pass tracking retain their hooks.
Set `FO2_DIRECT_STATE=0` to disable these producer shortcuts for comparison.
The Metal queue still uses the shared encoder in this mode.

The guest maps 24 device setters to `fo2render::StateUpdate` fields.
Each queued update holds resolved resources and frame-owned data.
The Metal render context applies the update to live or recorded state
in FIFO order. It also owns the recording mask and register writes.
The adapter check exercises state updates, queries and recording on
a standalone context before creating a device.
Original state keys, program register numbers and resource wrappers still
belong to the compatibility layer. Initialization, capability queries,
readbacks and unsupported fixed-function setters still use compatibility code.

The producer reserves a state-block handle immediately. Begin, finish,
snapshot, capture and apply run in FIFO order before final release. Recorded
setters bypass redundant-write filtering because even an unchanged value
must set its mask bit. They leave the live query cache untouched. Apply
invalidates cached setters and restores the tracked viewport where known.

Pipeline, transform, material, register and binding queries read active
state. Known values can be returned locally. Other reads wait for preceding
commands, then query the render context. Scalar reads copy the requested
values. Resource reads retain native storage across the thread boundary,
including stream offset and stride where applicable. The guest thread
acquires a compatible interface for both cached and uncached reads and
transfers one reference to the handle table. An invalid resource slot
returns an error and clears the output handle.

With `FO2_SCENE_INVENTORY=1`, `[FO2 STATE]` reports accepted direct calls
(including redundant writes) and queued updates by category after filtering.
The counts cover different stages and should not be added together.
`blocks` counts queued state-block commands, `cached` counts local state
reads and `reads` counts ordered adapter queries.
`legacy` counts ignored fixed-function light and clip-plane setters. Their
first use per slot is logged. Software vertex processing stays disabled.
`[FO2 INPUT]` details rejected material slots during strict runs.

The lifted engine submits stream-zero bindings directly at `0x005AB659`,
`0x005AD55A` and `0x005AD5F6`, and index bindings at `0x005AB68A` and
`0x005AD61D`. The bridge validates the device and buffer kind before
changing the shared binding cache. Retirement invalidates cached handles.
A null handle clears the binding. Dedicated FIFO commands use the same
backend ownership rules as device calls and precede final release.
Capture, pass tracking and state-block
recording retain the original calls. With `FO2_SCENE_INVENTORY=1`,
`[FO2 BINDS]` counts queued vertex and index bindings and redundant calls
removed every 120 presents, including loading screens.

Each live guest handle owns one native reference. Repeated Get* calls
return the existing handle and immediately balance the extra native
reference. Guest AddRef and non-final Release update only the guest count.
A texture handle stays valid while it has live surface handles. The FIFO
releases the last surface before its parent, after pending uploads and
bindings. Synchronous calls use the same retirement rules. Render slots
and saved state share an owner for interface identity, while draws retain
the underlying images and buffers independently. FIFO retirement does
not imply GPU completion or permission to overwrite in-flight memory.

The quad flush at `0x005AB6E1` and the mesh draws at `0x005AD582` and
`0x005AD64E` submit mesh ranges directly from the lifted engine. The fast
branch reads the fields before argument pushes, preserves the engine's
draw-cache writes and builds a `MaterialBatch` without a guest device
call or stack argument decoding. The device descriptor and handle guard the
route. The hook refresher matches the entire original instruction sequence
and rejects changed offsets. The game
still sets up texture and effect state. The batch owns its
range and follows the original uploads and binds on the same render queue.
The consumer checks the actual layout, projection and resources. Slots
0, 18, 19 and 21 use the same static 2x effect for prelit geometry, grass,
trunks and leaves. Branches in slot 20 select the tinted variant. Unresolved
programs still use the shader pair for identification.
Unsupported cases execute the original draw with its original arguments.

`[FO2 METAL PARTICLES]` reports `direct_static` and `direct_sprites` per
300 presents. These draws contribute to native coverage. `static2x` and
`sprites` count the same programs reached via the device draw path.
The counters include other geometry with matching programs and layouts.
Set `FO2_SCENE_DIRECT_SPRITES=0` to keep the device draw with the native
shaders, or `FO2_SCENE_SPRITES=0` to use translated programs throughout.

### Material geometry

`runtime/render/material_geometry.h` binds shared vertex and index storage
to an ordered material draw. It checks declared vertex and index ranges,
including signed base vertices, stream offsets and 16/32-bit indices.
Repaired strips start at zero in a separate transient buffer. The draw
keeps the backing storage alive after the adapter releases its binding.
The backend validates the actual indices separately.

### Resource uploads

The Metal bridge creates vertex and index wrappers backed by
`runtime/render/geometry_storage.h`. Queued updates copy into this storage
in draw order and advance its version. The wrapper stays alive through
the ordered release command. Legacy callers can still map the same bytes.

Whole sampled texture levels and surface updates use `PixelUpload` to
validate row widths, pitch and bounds before copying. Each queued DXT
decode owns its compressed shadow until consumption, including when
`NFSU2_DECODE_THREADS=0`. The bridge and compatibility device share the Metal factories for 2D and
cube textures. Format selection, partial locks and guest handles remain
in the compatibility layer.

### Resource bindings

`runtime/render/resource_bindings.h` holds sampled images, stream layouts,
instance rates, index storage and color/depth views. The adapter resolves
guest objects at bind time and retains their wrappers for guest queries.
Draws take shared references to the selected storage. Image updates also
refresh the track material cue, even when the sampled slot stays bound.

A color target change sets the viewport to the selected mip dimensions.
Material input validation rejects sampling the active color image or another
view of its parent. State blocks exclude targets and track stream sources
and frequencies independently. The adapter checks these cases in
`--metal-check` alongside the ordinary draw and reset tests.

### Pipeline state

`runtime/render/draw_state.h` combines resource and shader bindings with
the pipeline, viewport and signed scissor edges on the render thread.
Material selectors read depth, blending and alpha testing from this state.
`runtime/scene/material_bindings.h` validates sampled images and copies
the requested samplers into the draw. Only an intentionally empty slot
can use a default texture. An unresolved binding rejects the draw.

The adapter retains guest declarations, FVF codes, raw stream frequencies
and resource wrappers for queries and compatibility draws. It translates
each declaration into a `VertexLayout` at creation and each FVF at binding.
Setting either replaces the active layout. State blocks record and restore
it alongside the original binding. Unsupported fields keep their ordinal
and cannot match a required input.

Sprite, lighting, vehicle and overlay selectors consume this layout directly.
The scene queue uses resolved buffer storage, byte offsets, strides, native
stream rates and index widths. Non-default stream 0 frequencies still require
the compatibility path. Particle strips use the native vertex count, including
the two leading vertices, and retain the original binding for diagnostic dumps.

`runtime/render/pipeline_state.h` holds the raster, alpha, fog and sampler
settings used by material and compatibility draws. The adapter translates
individual writes and keeps raw values for guest queries. Recording updates
a separate state. Applying a state block translates only the masked fields,
including individual settings within each sampler. Reset rebuilds the native
state from device defaults. Changing the color target resets the viewport. The draw
captures both the viewport and the current scissor rectangle.

Run `--metal-check-memory` for ownership, mip and surface checks and
`--metal-check` to verify ordered geometry changes on the GPU.

### Shader bindings and parameters

`runtime/render/shader_bindings.h` stores the active vertex and pixel
program identities. The adapter resolves each identity (hash and byte
count) at bind time. Only the compatibility state inherits the register
banks in `runtime/render/shader_registers.h`. The shared `DrawState` has
no shader registers. At draw time the adapter reads the selected material
after partial writes and state-block restores. The draw owns the resulting
parameter bytes, so later writes cannot affect queued work.

The producer recognizes a subset of the PC material library at the sorted
pass loop (0x00557060). `fo2guest::groupProgram` checks the queue slot,
program index, family and blend mode. A scoped value is restored on return,
including nested or bypassed calls. Each material batch carries a copy of
the selected program, never a pointer into guest memory.

Glass, shadow projection, shear deformation and the two verified 24-byte
sprite groups can select a native program without inspecting shader IDs.
The render thread still checks vertex layout, draw state, textures and
targets. For unclassified groups and draws outside the group loop, the
producer samples the active effect at submission. Renderer slots 3 and 4
select diffuse and specular lighting. Slots 10 and 14 select the emissive
and directional variants of the same car light material. Each draw keeps
its current texture bindings. Unresolved draws retain identification by
hash and byte count. With
`FO2_SCENE_INVENTORY=1`, `[FO2 GROUPS]` compares the two selection methods
and reports successful grouped draws and mismatches.

For vehicle passes, slots 13 and 33 identify the car and driver shadow
masks, slot 17 projects the shadow, and slots 6 and 34/36 identify glass
and static windows. The consumer checks stride, declaration, target,
depth and blending before accepting the pass. Compare `[FO2 PASSES]`
with `[FO2 LIT]` over the same 300 presents. The fallback counts in
`[FO2 PASSES]` refer to successful scene batches identified by shader
pair, independently of device draw fallback in `[FO2 COVERAGE]`.

Recording a state block leaves live shader
bindings untouched. Applying it restores only the recorded constant ranges.
Only builds with the compatibility path translate bytecode for other draws.

`runtime/guest/material_update.h` translates writes into named properties
in `runtime/render/material_state.h`. The draw builders pack the properties
into the layouts in `runtime/render/material_parameters.h`. The older reader
in `runtime/guest/material_parameters.h` supplies reference fixtures. Sprite shaders receive clip rows
and a tint. Overlay passes use clip rows, visibility or filter weights
according to the selected program. Ordinary lit vertex shaders receive transform rows, ambient
lighting, light direction, eye position and material-specific factors.
Glass, windows and blended paint use a shared vehicle block with separate
reflection and transmission parameters. The alternate opaque paint shader
uses the same 224-byte layout, preserving the packed data used for ray hits.
The silhouette and projected shadow passes use explicit intensity, tap
offsets and weight. The driver and its shadow share a pose block with the
clip matrix, bone scales, ambient lighting and 219 transform rows. The
pose reader for ray tracing accepts both the native block and the original
translated register layout. `tests/live_trace_scene_check.cpp` compares
their posed vertices and checks rejection of truncated data.

The guest still supplies shader identities and constants. Removing D3D9
from the game path also requires replacing the guest producers of those
commands, resource handles and queries.

### Material textures

`runtime/scene/material_inputs.h` describes the sampled slots for each direct
material, including cube maps, square shadow inputs and permitted render
targets. The adapter resolves these slots from the ordered state, checks
for depth textures and feedback into the current output, then binds the
samplers. An orthographic modulate overlay can use an empty first slot.
Metal supplies its default black texture with opaque alpha, preserving the
vertex alpha. This exception does not apply to perspective sprites or to
bound but incompatible images. The overlay log counts these draws under
`unbound`. Unsupported combinations retain the device path. The game still
allocates resources and supplies sampler and raster states.

### Lit cutouts and vehicle lights

The same ordered material queue handles verified 32-byte position, normal
and UV meshes, including a window variant with vertex lighting. A 20-byte
position and UV layout samples just the base texture. The diffuse and specular programs sample a lighting cube
with the transformed normal. Each pass keeps its own depth, alpha and
blend settings. On Timberlands the solid pass tests against 192/255 and
the blended edge against 8/255. The specular program also uses the base
texture alpha to mask the highlight. SSR retains the original material cues.

Two spring variants scale local Y or add a shear proportional to local X
before projection. The directional variant uses ambient and directional vertex
lighting with one texture. Both contribute to the diffuse counter.

The car lamp program premultiplies lens color by alpha, then adds a separate
emissive map before blending. Each draw uses the current texture bindings.
The game still controls the light state. This does not add projected lights.
Unexpected programs, layouts, passes or missing maps use the device draw.
RT keeps the original routing. Set `FO2_SCENE_LIT_MATERIALS=0` to compare.
With scene statistics enabled, `[FO2 LIT]` counts direct diffuse, specular
and lamp draws per 300 presents.

For an isolated brake light check, add `FO2_SCENE_BRAKE_CAPTURE=1` to the
Timberlands auto-race with `FO2_SCENE_DRIVE=1` and `FO2_TEST_ROCKET=1`.
The test accelerates from 4 to 6 seconds after ready, then brakes until
8 seconds. Screenshots at 5.6 and 6.5 seconds replace the usual motion
capture. The default driving timeline is unchanged without this flag.

### Native SSR materials and local reflections

Enable `FO2_REFLECTION_MODE=ssr FO2_DEBUG_VIEW=ssr` with `FO2_NATIVE_SCENE=1`
in the development binary. The second color attachment records reflectivity,
roughness, material identifier and coverage. Vehicle coverage uses paint
alpha after damage blending. Glossy terrain uses baked and tiled alpha.
Other opaque native draws clear the mask on depth-tested fragments. Glass
and water still rely on the guest renderer's material classification.

Add `FO2_SCENE_CUBE=1` for the experimental local cube in standard or SSR
mode. One 128×128 face is rendered per active frame from the gameplay camera
position, using world-aligned axes and up to 1024 submitted static meshes with
persistent, aligned buffers. The first six updates initialize the cube.
Transparent texels preserve the authored environment. Stats report
`cube_faces` and `cube_meshes` separately from camera draws.

This is a shared approximation. The probe misses geometry culled by the
game, moving cars and unsubmitted scenery. Individual faces can lag during
fast motion. The extra draws are opt-in, especially on mobile.

### Vehicle-to-vehicle SSR

During native material capture a third RGBA8 attachment stores interpolated
view-space normals and an 8-bit, frame-local vehicle ID. The owner comes from
the same read-only mesh hierarchy walk used for off-camera shadow casters.
Attached and detached parts share their owner's ID. Without that walk (for
example with shadows disabled) the ID stays zero and same-owner rejection
is unavailable. Other native surfaces write zero. The attachment is saved
with the selected depth and material segment.

Paint rays use the smooth normal, denser near-field sampling within the
48-step budget, same-owner rejection and a depth agreement fade after hit
refinement. The existing screen-edge and confidence blend leaves the base
environment visible on a miss. Screen-space hits require both surfaces to
be visible. The optional local cube still captures static scenery only.

During SSR inspection, `[FO2 SSR CARS]` counts nonzero-confidence ray grid
samples between distinct known owners before the full-resolution composite.
This extra inspection pass and readback run only for diagnostic captures.
The `cube_culled` counter reports static draws skipped by testing cached
world-space bounds against the current cube face. Boxes touching face seams
stay eligible on both sides.

### Motion vectors

Use the unified race pass with `FO2_NATIVE_SCENE=1 FO2_SCENE_HDR=1`.
Motion is off by default and is enabled automatically by TAA. Set `FO2_SCENE_MOTION=1` to produce the texture
while keeping the normal image, or `FO2_SCENE_MOTION=debug` to display it.
Use standard reflections for inspection to avoid later SSR overlays.
Gray means stationary. Red and green encode horizontal and vertical
offsets relative to gray. Magenta indicates unavailable history.

The RG16Float target stores previous UV minus current UV with positive Y
downward. The invalid value is (2,2). At 1920×1080 the texture costs about
7.9 MiB. A fullscreen depth pass reconstructs camera motion, including
rotation-only sky motion. Moving native meshes replay with equal depth
and no depth writes. Immutable snapshots preserve previous positions for
deformed parts and previous transforms for rigid parts including rims.
Unchanged geometry can use camera motion alone. Frame gaps, resizes and
large camera jumps invalidate history. Changes to topology or ambiguous
object identities prevent reuse of the previous mesh.

With `FO2_SCENE_STATS=1`, the motion log counts matched mesh submissions,
body and rim matches, body meshes with changed local positions and queued
replays. Counts accumulate across frames. Run `--metal-check` for the
GPU displacement and occlusion fixture.

The motion pass itself does not accumulate color history. Transparent effects, animated
water shading and guest-only draws have no independent object vectors.
The HUD is composited separately. Temporal consumers must still reject
disocclusions and handle these effects.

### Temporal antialiasing (experimental)

Set `FO2_NATIVE_SCENE=1 FO2_SCENE_HDR=1 FO2_SCENE_TAA=1` for unified races.
TAA takes precedence over SMAA. Omit the TAA flag to keep the default
SMAA path. Motion debug visualization takes precedence over both.
The native log counts actual resolves under `taa=` and `smaa=`.

Eight centered Halton offsets shift the scene viewport, including guest
draws in the linear pass and the equal-depth motion replay. Motion vectors
exclude the viewport offset so history stays on a stable pixel grid.
After tone mapping, the temporal pass reprojects the previous image,
rejects unavailable history and inconsistent view distances, and clips
color against a 3×3 YCoCg neighborhood. Motion and large color changes
lower the history weight. Two RGBA16Float images store display RGB and
view distance, separately from later reflections and HUD compositing.
History resets on resize, skipped frames and motion camera cuts.

At 1080p the two history textures, resolve input and motion field total
about 47.5 MiB. Rapid depth changes can reduce smoothing. Guest-only
transparent effects without dedicated motion can leave trails. SSR
composited later is outside the temporal filter.
Run `--metal-check` to verify reprojection, depth rejection, camera cuts
and preserved display alpha.

### MetalFX temporal upscaling (experimental)

On iOS, choose MetalFX
in the launcher for a two-thirds input scale on supported devices.
The following environment controls apply to macOS.

For a 2560×1440 scene reconstructed into a 3840×2160 game frame, run

```sh
FO2_NATIVE_SCENE=1 FO2_SCENE_HDR=1 FO2_SCENE_METALFX=1 \
FO2_RENDER=3840x2160 NFSU2_SCREEN=1920x1080 \
./work/metal/fo2-metal "$PWD/gamedata" --windowed
```

The example displays the 4K frame in a smaller window. Set the window
size separately for your display. `FO2_RENDER` is the output size of the
scaler. Set `FO2_SCENE_METALFX=1` for two thirds of each output dimension
or pass a percentage from 50 through 99. A value of 50 renders 1920×1080
for a 4K output. Unset the variable or set 0 for native resolution.

The unified scene uses reduced color, depth, motion and optional SSR
mask targets. MetalFX receives tone-mapped color, depth and motion in
input pixels. Its history resets on camera cuts, gaps and resizes. The
renderer restores full-size depth and masks before later effects and HUD
draws. The HUD stays at the game output resolution. The pre-existing
sky, some guest draws, SSR and presentation can still incur full-size
costs. Lower internal resolution does not guarantee a higher frame rate.

MetalFX takes precedence over TAA and SMAA. Motion debug bypasses it.
Unsupported devices and scaler setup failures keep native resolution.
Check the startup line `[FO2 MetalFX] temporal` and the per-interval
`metalfx=` count. On supported Macs `--metal-check` exercises the scaler
with solid colors, history resets, output resizing and backbuffer transfer.

### Remaining guest D3D9 calls

See the [dependency audit](renderer-dependencies.md) for per-race counts,
remaining guest responsibilities and the Stunt shader constant call.

Set `FO2_D3D9_INVENTORY=1` and redirect stderr to a fresh log for each run.
Run `python3 scripts/d3d9_inventory.py path/to/run.log` to resolve method slots
against the bundled SDK. The report includes total calls, frames containing
each method on each path, and calls per frame including empty frames.

Each completed guest Present closes one interval. The first interval includes
startup. The race visibility predicate at Present assigns the whole interval
to `race` (including a visible paused race) or `frontend` (including loading).
A transition can put setup calls in the first race frame. Work after the last
Present is outside the report.

- `shortcut` counts successful cached device and reference calls.
- `deferred` counts calls accepted by the general queue path, including
  filtered calls, immediate answers and effect replay.
- `sync` counts indirect calls that need a result after the producer
  declines them. Some can be answered locally without waiting for the GPU.
- `hud` counts accepted replay operations separately from recording.
- `factory` records Direct3DCreate9.

The report measures remaining dispatch through these entry points.
Direct scene commands, native state submissions and internal backend calls
are outside its scope. Use `FO2_SCENE_INVENTORY=1` for direct path counters.
Logging adds synchronization and per-frame I/O. Disable it for timing runs.

The startup hooks validate the receiver and its descriptor before reading
the remaining stack arguments. For example, slot 4 consumes one word for
the adapter and three for a shader. A handled call returns the consumed
byte count in the high word even when its status is zero. Returning zero
for the whole pair would run the original call again.

Direct setup and upload sites can use compatibility objects internally.
A clean race interval only establishes that the guest did not go through
the measured dispatcher paths in that interval.

### Renderer startup

The native Metal build recognizes the two SDK 32 adapter requests in
the lifted game. Each gets its own guest handle. Only the later device
request opens a renderer on the render thread, after the host has prepared
the window. The compatibility device takes ownership of that renderer.
A headless GPU check can open the same renderer with a null window.

With the direct hooks enabled, the adapter requests bypass the original
import. With `FO2_DIRECT_STATE=0`, the inventory should show two factory
requests through the import. Both routes use the same Metal initialization.
The legacy import name remains available to the guest.

### Guest graphics ABI

The macOS and iOS build definitions no longer generate COM stubs or
include DXVK headers. The inventory script still reads the bundled
header offline to name slots in historical logs.

`runtime/guest/graphics_abi.h` records numeric keys, status codes and
layouts shared with the lifted game. Pointer-bearing records for mapped
pixels and presentation parameters are host-only. The bridge translates
the guest addresses explicitly. `graphics_handles.h` defines the host
objects behind the handle table. Their C++ method order is independent
of the guest slots. Surface parent queries retain a typed texture handle.

Run `tests/scene_graphics_abi_check.cpp` as a standalone C++17 test to
check guest offsets and pixel regions without an SDK include path.
The Metal memory and GPU checks cover ownership across queued releases,
reset, surface aliases and texture uploads.

### Mapping guest graphics call sites

The ordinary inventory counts dispatches. A lifted call may bypass all
those counters while still loading a descriptor or returning its value
in a guest register. For an address-level inventory, build the diagnostic
executable separately on macOS. It recompiles the guest and keeps its
objects under `work/graphics-sites`. Normal builds have no site probes.

```sh
python3 scripts/build_macos.py --production --graphics-sites
python3 scripts/graphics_sites.py --csv work/graphics-sites/static.csv
work/graphics-sites/fo2 gamedata --windowed 2>work/graphics-sites/game.log
FO2_DIRECT_STATE=0 work/graphics-sites/fo2 gamedata --windowed 2>work/graphics-sites/control.log
python3 scripts/graphics_sites.py --log work/graphics-sites/game.log \
    --control work/graphics-sites/control.log --csv work/graphics-sites/sites.csv
```

Use the same lift for compilation and reporting. Repeat `--log` or
`--control` to combine scenarios. The probes log the first occurrence of
each outcome per generated line, so the report measures coverage rather
than frequency. Use `FO2_D3D9_INVENTORY=1` for per-frame dispatch counts.
The instrumented build adds locking and logging and is unsuitable for
frame-time comparisons.

| Dependency | Meaning |
|---|---|
| factory | Opens an adapter directly and returns a guest handle |
| load | Looks up the cached device descriptor, reading guest memory on a miss |
| restore | Returns a descriptor to preserve guest register values |
| descriptor | Checks the receiver's descriptor against the current object |
| state | Checks the descriptor kind and argument count for a known method |
| status | Returns only success when the destination is overwritten |
| indirect | Observed an actual guest graphics token outside a known hook |

Each row groups copies of a hook at one original instruction. A single
address can probe both state-block and setup interfaces. The accepted
and declined columns can both be set. A declined probe alone does not
identify a graphics call because unrelated interfaces reuse slot offsets.
The indirect and control columns list observed graphics targets separately.
Disabling direct state leaves the mesh hooks enabled. A blank target gives
no information about unobserved branches. Unhooked indirect calls only enter
the report when a graphics token was observed.

The CSV marks `overwritten` only for direct device setters whose successful
arm clears the destination immediately or whose next straight-line moves
overwrite it before a read. Every generated copy must pass this check.
These sites now return a success flag on the direct path. The fallback
still needs the receiver to select the correct method.

#### Initial macOS coverage before descriptor conversion (8.1)

The baseline lift contained 1,825 hook expansions at 1,131 original instruction
addresses. Nine addresses have two different probes. The table counts a
hook once per original address, including duplicates of lifted blocks.
The observed column combines startup, menus, water derby and Rocket on
Timberlands with SSR. It counts addresses where the probe succeeded at
least once, including cache hits in the load row.

| Dependency | Address and hook pairs | Observed |
|---|---:|---:|
| Factory | 2 | 2 |
| Load | 231 | 49 |
| Restore | 376 | 145 |
| Table | 355 | 112 |
| Token | 176 | 37 |

Those runs covered 344 distinct addresses with successful probes and
no observed indirect graphics tokens. A separate water derby run with
`FO2_DIRECT_STATE=0` identified 76 distinct graphics methods at 279
addresses, all within the mapped hooks. At `0x005AD84F` the same call
released both 2D and cube textures. Keep receiver validation there.

Of the 298 direct device setters, 46 pass the local overwrite check.
Four of them were confirmed in the normal and control runs.

| Original address | Method |
|---|---|
| `0x005A5F95` | SetTransform |
| `0x005A64BC` | SetRenderState |
| `0x005A6568` | SetRenderState |
| `0x005AA999` | SetSamplerState |

#### Graphics descriptors (8.2)

The guest handle points to a four-byte object. Since
[22.3](renderer-defects.md#223--descriptor-reuse), its first word encodes
the interface kind and a 20-bit generation assigned per guest address.
Use the address and descriptor together. Native caches use a separate
64-bit creation serial. No guest method array is allocated
or freed. This removes 119 words per device and 22 per 2D texture.

The refresh pass rewrites aligned register-relative indirect call operands
through `FO2_SLOT`. For graphics descriptors the resolver synthesizes a
compatibility token from the kind and a bounds-checked method index.
Other interfaces still load the original function pointer from memory.
This pass handles call operands only. Audit separate method pointer loads
when adding new lifted code.

The same 1,131 addresses now have 46 status, 330 restore, 355 descriptor,
176 state, 231 load and two factory probes. The 46 status addresses account
for 74 generated copies. The coverage figures above describe the original
inventory, not an execution of every converted site.

### Native submission and compatibility boundaries (8.3–8.8)

**Resource access (8.3).** The guest receives a staging address for buffer
access. Both ordered and synchronous writes commit through
`GeometryStorage::upload`. Only a committed write advances the revision.
A partial replacement clears the other bytes. A synchronous read copies
the requested range without exposing the backing store. Releasing a handle
also cancels its pending staging allocation. A pixel mapping retains the
texture storage and addresses a face and mip directly, including cube faces.
The adapter still interprets guest rectangles, formats and access flags.

**Materials (8.4).** The compatibility layer preserves raw constants for
queries and recording. Vertex and pixel writes also update overlapping
material properties, even if the corresponding shader is currently unbound.
For instance row 33 supplies both glass Fresnel parameters and the first
row of the driver projection. State replay runs the same conversion.
`scene_material_update_check.cpp` compares the packed results with the
reference reader after each partial upload and after full-bank replacement.

**State (8.5).** Each recording has a separate working state. Capture
compiles the mask into a sequence of edits to the live context. Adjacent
constant rows share an edit. Saved edits own only selected bindings and
never retain color or depth targets. Recapture replaces the sequence.
The original effect producers still issue Begin, End, Capture and Apply.
These operations must stay ordered with uploads and draws.

**Submission (8.6).** `DrawPacket` fits the nine-word FIFO payload and
covers bound geometry, frame-arena inline geometry and grouped materials.
Scene groups keep their richer mesh packet. The consumer resolves bindings
against its context in FIFO order. Production draws do not call Device
draw methods. The development build can still exercise the translator.

**Opaque ordering experiment (17.13).** Set `FO2_SORT_OPAQUE=1` or use
`scripts/check_native_races.py --sort-opaque` to try grouping opaque
track packets inside a published geometry window. The default keeps
producer order. Five race cases showed no reduction in material changes.
Pass inventory computes the candidate order even when disabled and records
the active mode in `passes.json`. Cube capture always keeps producer order.

**Deferred geometry (17.12).** The render consumer collects at most 32
published mesh packets from a single context and ray mode. A cached
`GeometrySchedule` prepares visibility and UV layout for the entire group
before drawing. The FIFO owns the packets up to retirement. A different
command kind ends the group, including an upload, object group or readback.
Material prefixes and raster commands execute in original order.
Direct renderer calls can still compute visibility immediately.

**Pass dependencies (17.7–17.11).** `live_frame_graph.h` maintains one
version history for the frame. It seals completed scene encoders, then
schedules postprocessing and presentation against their actual attachment
versions. A completed encoder cannot move across a later draw or readback.
`geometry_graph.h` schedules each
native submission, including any shadow refresh, geometry preparation
and rasterization. Compatible draws share an encoder. Changing masks or
sampling road depth can split the encoder while retaining the HDR layer.
`shadow_graph.h` prepares casters once
for the two tiles of the sun atlas. `post_graph.h` imports the scene
attachments and schedules camera velocity, optional object corrections,
exposure, bloom and HDR resolve. TAA and MetalFX use the latest velocity
version. Spatial AA remains available independently. `presentation_graph.h`
selects reflections or a debug view, then overlay, optional capture,
optional cube face update and presentation. Each segment checks for cycles
before encoding. Main scene draws and transfers still run in producer order.

**Cleanup (8.8).** The FIFO has one draw opcode for the three ranges.
The experimental state replay bypass and the old geometry mapping methods
are gone. The original guest graphics ABI, raw state query data, indirect
method tokens and effect recording remain in use. Removing these also
requires changing the corresponding lifted call sites.

### Material state packets

With `FO2_SCENE_INVENTORY=1`, `[FO2 MATERIAL PASS]` counts packets,
writes and packets terminated by a barrier. The state counters include
the individual input writes. `FO2_EFFECT_PASSES=0` disables batching.
The guest register producers remain independent of batching.

### Game-side shader constants

The game prepares some constants outside D3DX passes. At `0x005A6D33`
the guest bridge multiplies world and view using the affine path, rounds
the intermediate rows to float, adds the translation, and projects the
result. VS registers 0–9 receive two transposed matrices and two padded
vectors. At `0x005ACE95` the bridge copies one vector to VS register 22.
Both sites preserve the original guest destinations and submit through
the shared register shadow and command queue. The refresher checks both
producers and the two lifted matrix helpers for changes.

At `0x004CDA51` Stunt has already computed VS registers 80–83 at
`esp + 0x10`. The bridge snapshots all 64 bytes before the stack can be
reused and queues the same vertex parameter update as the other producers.
This site leaves the source untouched. The fast path and lifted reference
both submit native rows. The reference keeps its original source address
and arithmetic without constructing a guest device call. Scratch registers
that previously held the method table are cleared on both paths.

At `0x005B11AA` the material key controls two updates. Bits 16–23 scale
VS 17–19 with a separate offset for each fourth component. Bits 24–31
scale VS 21–22 and refresh the PS 2 copy. A forced refresh updates both
groups. The guest owns VS 16 and 20 and keeps unchanged components.
When enabled and the tint changes, PS 2 precedes the full VS 16–22
upload. The original epilogue records the key and clears the refresh flag.

`[FO2 MATERIAL REGISTERS]` counts VS and PS submissions before filtering,
the two independently refreshed groups, and declined calls. With
`FO2_EFFECT_EVAL=verify`, both this log and `[FO2 REGISTERS]` separate
two kinds of comparison.

* `verified` counts lifted producers. Compare register range, source
  address, bytes before filtering and normalized return registers. For material
  updates also check setter order and the PS copy even if unused.
  Stunt always takes this path during verification.
* `groupChecked` counts native group submissions checked before queueing.
  An independent scalar calculation reads the original globals and
  compares transform, vector or material rows, including unchanged
  components and pixel selection. These groups have no lifted return
  registers. A mismatch stops the run before the write.

`FO2_EFFECT_EVAL=0` disables the shortcuts and is incompatible with
native-only scenes that require group submission.
The pass collection switch alone does not affect these sites.

### Queued scene images

The guest bridge resolves the native image when it wraps a texture.
Each queued scene retains its own references to base, detail, leaf,
damage and cube images until the frame arena is recycled after Present.
The references identify storage. Uploads still run in FIFO order, so
queueing a scene does not take a snapshot of the pixels. A color texture
from an earlier pass can be sampled after switching targets. The registry
excludes depth textures. At execution time the adapter rejects feedback
through the current color target, including mip and face views of the
same storage. The Metal check exercises a nonzero mip alias.

The scene command reads the current viewport and targets through the
render context. The compatibility device owns this context even when
the inventory reports zero calls.

### Pixel uploads

The bridge resolves a texture or surface to a `PixelTarget` when creating
its guest handle. The target retains the storage, face and mip. A queued
upload owns that target until the render thread consumes it. DXT jobs also
retain the guest's compressed bytes for later reads. Both worker and inline
decoding produce RGBA8.

Surface shadows read the selected mip on the render thread before the
first edit. Mappings are tracked per face and mip across aliases. An upload
cannot overwrite a mapped level. Unsupported locks still use the synchronous
guest path before submission. The FIFO no longer retries a failed upload
through LockRect.

### Vertex and index bindings

Direct hooks and ordinary state setters submit the same stream and index
updates. The producer tracks native storage for 16 streams and one index
buffer. Stream comparisons include offset and stride. Ordered guest release
protects queued writes. Live state and recorded blocks share storage. Draws retain
the underlying bytes through their own buffer references.

A valid producer entry answers GetStreamSource and GetIndices without
a queue barrier. A query returns the existing guest interface while
it is live. A query after final release recreates the interface over the
same storage, including the original buffer description. The Metal check
records both bindings, retires their interfaces, restores the block and
checks the data, layout, identity and final release.

### Texture slots

The producer cache, 16 sampler slots and saved state blocks retain texture
storage for both 2D and cube textures. Material selection and guest setters
compare the same native texture identities. Restoring a material clears
only its affected cache entries. The FIFO borrows the storage pointer until the
ordered release, just as it does for geometry. The draw bindings use the
image and its render target and depth flags.

GetTexture reuses a live interface, including one kept alive by a child
surface. If the interface has expired, the query recreates it over the
same storage. The LOD, mip filter and original DXT blocks survive this
round trip. The Metal check exercises slot 15 with both texture types,
including a read of the last cube face, and checks that unbinding releases
the compressed data after the recorded block and guest handles retire.

### Color and depth attachments

The backbuffer, automatic depth buffer and current targets retain native
surface descriptors. Each descriptor selects a specific image, mip and
cube face. Setting color slot zero resets the viewport to the selected
view dimensions. Changing depth alone preserves the viewport.

Texture storage keeps weak references to child views. A target query can
recreate both the surface interface and its texture container after guest
release. Queries through either interface share the same live surface.
The producer retains the native views for color slot zero and depth.
It distinguishes an explicitly disabled attachment from an unknown one.
Guest interfaces can retire independently of the cached views.
Reset replaces the default attachments and can disable or recreate
depth/stencil without creating guest interfaces.

### Shader and vertex declaration bindings

The guest bridge checks the resource kind before updating the state cache.
The FIFO borrows the storage pointer until the ordered guest release. Live
state and saved blocks retain shader bytecode, program identity and vertex
declarations independently of the guest interfaces. The native vertex
layout is decoded once at creation. The original declaration, including
its terminator, stays available for guest reads.

For texture, shader and declaration queries the producer can return a
known binding, including an explicit null, without draining the queue.
It recreates a missing interface over the same storage. Unknown bindings
still require a read from the consumer. Recording does not update the
live cache. Applying a state block invalidates it.

The declaration and fixed vertex format (FVF) invalidate each other.
The Metal checks compare bytes after guest retirement, verify that a
recreated interface still filters duplicate writes and switch layouts
in both directions.

### Surface transfers and texture copies

The bridge converts guest rectangles and points to pixel regions relative
to the selected mip. The FIFO stores both regions inline and borrows the
two storage descriptors until their ordered release. Uploads copy rows
with independent pitches. Blits and readbacks use the renderer associated
with the source storage. A readback still waits for the GPU before the CPU
can inspect the result.

Texture copies check the face count and mip count independently. For a
DXT destination the original compressed blocks follow the decoded pixels,
including on block-aligned partial uploads. The GPU check queues a partial
upload, texture copy, scaled blit and readback, overwrites the input
rectangles, retires the guest handles and compares all 64 output pixels.

### Native command queue

The FIFO and backend command declarations compile with the C++ standard
library alone. Commands refer to a CommandContext and recorded state
through a StateSnapshot. The guest bridge supplies an ordered retirement
callback for objects that must survive earlier commands. Synchronous
guest calls use the same callback slot as other synchronous work. The
caller waits for completion before releasing the slot.

Viewport, scissor, transform and material updates use native payloads.
The consumer copies them from potentially unaligned arena storage.
Some numeric state keys still follow the guest encoding. The adapter
interprets those keys. A zero inventory only describes the measured route.

The Metal check queues matrix multiplication, material updates and two
clipped clears, reads the state back and compares all 256 output pixels.

### Indirect graphics calls

The guest still uses method tokens and stdcall stack sizes. Cached and
uncached indirect calls share a single queue attempt. The generated COM
method switches and render-thread token interpreter have been removed.
The Metal build always starts the render thread. The former
`NFSU2_RENDER_THREAD=0` bypass is gone. `FO2_DIRECT_STATE=0` still exercises
indirect calls through the same command queue.

Setup, reset, locks, target queries and final releases can require ordered
work. The guest waits for these operations without holding the object map
lock. A rejected transfer returns an error without attempting a second
copy. An unknown interface slot stops at the guest boundary with the kind
and slot in the log because its stack cleanup cannot be inferred safely.

### DirectX dependencies on macOS (10.8)

The Zoom executable imports three functions from d3dx9_30.dll. The Mac
player binds all three to host code before resolving guest modules.

| Original import | Host implementation |
| --- | --- |
| D3DXCreateEffect | FMT1 lookup and native material installation |
| D3DXSaveSurfaceToFileA | Metal readback and full or cropped BMP output |
| D3DXLoadSurfaceFromMemory | Pixel copies, alpha extraction and BC conversion |

The normal Mac player needs no DLL file. The app package omits it.
The game retains its graphics device ABI, resource
handles and shader model 1.1 token streams.

Full-level BGRA/BGRX copies and BGRA alpha extraction use guest surface
formats. A compressed texture may have RGBA backing storage. The native
converter handles the observed square BC3 atlas reductions to 2048 and
1024 or 2048 square BGRX uploads to BC1. It decodes four source rows at
a time and uses a separable triangle filter with eight horizontal rows
in flight. Color and alpha endpoint selection can produce different
pixels from the original lossy compressor. Unsupported pairs return an
error and log their formats.

Five resize slots and three compression slots use separate native cache
files keyed by the input digest, dimensions, format, filter and encoder
revision. Disabling the cache or missing an entry runs the same native
converter. `FO2_VERIFY_STARTUP_SURFACE_CACHE=1` recomputes hits and compares
blocks exactly. `FO2_D3DX_TRACE=1` reports the module handle, conversion
paths and cache hits.

### Separate material compiler on macOS (11.1)

The Mac build links two executables. Only the local `-effects` executable
links the lifted D3DX objects and their dispatch table. The app ships
the player and its FMT1 pack. Local lifting and the compiler still need
the original DLL. Both preparation scripts take the player path and
invoke the adjacent compiler automatically.

Run `work/production/fo2 gamedata --check-runtime` without the DLL to
check the player. Run `work/production/fo2-effects gamedata --check-runtime`
with the DLL for the additional shader compiler tests. Use
`FO2_VERIFY_PACKED_SURFACES=1 work/production/fo2-effects gamedata`
to compare uncompressed uploads. The player rejects reference mode.

### Prepared materials on iOS (11.2)

The device and simulator compile the game units only. CMake applies the same
verified direct material calls as the Mac player to a build-local copy of
`recomp_0024.c`. Keep `FO2_SPRITE_BATCHES` enabled on both `recomp_0023.c`
and `recomp_0024.c` for direct draw ranges, buffer bindings and the post
gate. Without these hooks the strict renderer drops HUD draws.
Both iOS graphics profiles use the prepared FMT1 pack in
`gamedata` inside the signed bundle. The Mac compiler runs during asset
preparation. Its executable and the original DLL stay outside the bundle.
The iOS host points the shared loader at that pack before starting the game.
The shared native BC converter handles cold cache loads and uses new
`native-*.dxt` files in the sandbox cache.

### Dynamic windows and offline D3DX hooks (11.3)

Slot 35 and the source digest of `pro_window_dynamic.sha` select
`LitWindow`. This pass uses 32-byte position, normal and UV vertices,
depth writes, blending and alpha testing. Slots 34 and 36 use the
36-byte static window layout with vertex color. The two programs share
a pixel shader. Keep the vertex layout and effect slot checks separate.

Both Apple players omit the guest DLL loader and legacy effect evaluator.
Only the offline compiler links the lifted module. Game register uploads
and packed material state snapshots remain active. To check a simulator race, set
`SIMCTL_CHILD_FO2_VERIFY_MATERIALS=1` and `SIMCTL_CHILD_FO2_D3DX_TRACE=1`
when running `scripts/ios_simulator.py --mode race`. Check the 120-frame
strict race summaries separately from frontend rejections.

### Frontend glass (11.4)

The garage and car selector use the glass program pair with a 32-byte
position, normal and UV stream, depth testing, blending, no alpha test
and a cube map on slot 1. Check for positive `glass` and zero `rejected`
in the frontend summaries before the first race. The simulator race
script goes through the car selector.

### Native race checks (11.5)

Run `python3 scripts/check_native_races.py` after a production Mac build.
Use `--case rocket`, `--case derby`, `--case impact` or `--case stunt` for one run. Each
case uses temporary game data. Logs, scenario status and screenshots
remain under the printed directory in `work/production`.

Additional transition and memory checks (13.1–13.2) use the same silent
audio driver and isolated profile. Run these separately from timing tests.

```sh
python3 scripts/check_native_races.py --audit-graphics player --case stunt --intro
python3 scripts/check_native_races.py --audit-graphics player --case garage
python3 scripts/check_native_races.py --audit-graphics player --case impact --pause
for mode in eager lazy; do
    python3 scripts/check_native_races.py --audit-graphics player --case rocket --texture-memory "$mode"
    python3 scripts/check_native_races.py --audit-graphics player --case derby --disable-bc --texture-memory "$mode"
done
```

`--intro` requires decoded video frames. The optional garage case follows
the normal menu route through car selection. It requires paint and diffuse
draws and reports glass separately since some cars have none. The pause
check sends Escape twice and captures the menu and the resumed race.
Inspect the captures for visual correctness. Any logged frontend rejection,
scene submission rejection, guest pass restoration or strict drop fails
the run. Check `[FO2 VIEWS]` separately for secondary and multi-view coverage.

* Timberlands selects Rocket and resets it after a turn. Require particles,
  faded paint and a faded driver.
* Water Derby verifies the eight-car grid and throttle input. The impact
  case places two rows of four cars 38 metres apart on the same level.
  Compare the start and motion captures for contact and damage.
  For both grids the host logs the gas key interval in `[FO2 THROTTLE]`.
  The isolated scene checks the human car on each physics tick through
  tick 6000. The test requires a transition to full gas in that interval
  in `[FO2 THROTTLE INPUT]`. Periodic `[FO2 SCENE INPUT]` lines remain
  useful for diagnostics but can miss a short press.
* Stone Skipping keeps the track visible when the tutorial suspends
  physics with the same race manager. Input still follows physics.
  Slot 40 uses position and UV with an ordinary texture or a separate
  render target. Slot 25 uses the animated water patch with two wave
  maps and two environment cubes. Check both counters in `[FO2 GROUPS]`.
  This test covers the tutorial and pool pass, not a complete jump.

Each case requires a full 120-frame strict window after readiness, no
reported dropped draws and no program comparison mismatches.

### Legacy graphics cleanup (11.6)

The compiler now uses the original lifted pass code. During the first
build from a cached lift, the refresher removes only the fingerprinted
evaluator hooks in `d3dx_recomp_0020.c`. Fresh lifts need no patch there.
The player retains direct register verification and state snapshots.
The unused NFSU2 HUD replay, per-item recording, pass conflict watch and
software draw replay have no producers in FlatOut 2 and were removed.

### Prepared materials on macOS (10.6)

The Mac build prepares the required `fo2-materials.bin` from local
`gamedata` by default. Override the archive directory with
`--prepare-effects GAMEDATA`. To regenerate the pack for an existing player
run `python3 scripts/prepare_effects.py work/production/fo2 gamedata`.
The player searches beside the executable and in the app's Resources
directory. `FO2_MATERIAL_PACK` overrides this path.

The scanner deduplicates sources by SHA-256. The tested archives contain
71 candidates. The build prepares 43 catalogued sources plus the base
car window and body variants normally overridden by zoom_platform.bfs.
It skips 25 emu variants and pro_decalpaint. Both decalpaint variants
were rejected by the original compiler. Only catalogued materials are
compiled. The lifted compiler remains part of the headless build check.

FMT1 entries contain a technique, texture mask, stream format, ordered
writes and separate shader model 1.1 token streams. The builder checks
a byte-for-byte round trip. The loader checks entry bounds, checksums
and shader termination. Missing or corrupt packs stop material loading.
An unknown source returns an error to the game and logs its SHA-256.
There is no automatic source compilation or guest FX factory on macOS.
The old FFX1 file and FX reference switches are unused.

### Portable content pack (12.1)

Both Apple builds prepare `fo2-content.bin` from local BFS archives.
The Mac player looks beside its executable and in the app Resources.
iOS reads the signed bundle's gamedata directory. Both still use the
original archives and `fo2-materials.bin`. Keep game-derived files local.

A renderer developer can prepare just the content with Python 3 and
a host C++17 compiler. The commands below require no player, D3DX
compiler or Metal device.

```sh
python3 scripts/prepare_content.py gamedata --output work/assets/fo2-content.bin --max-side 128 --catalog work/assets/models.json
python3 scripts/check_content.py work/assets/fo2-content.bin
```

The optional local JSON catalog maps the original archive name and
eight-digit BFS key to each unpacked model SHA-256 and ordered material
slots. Each slot contains the source name and three texture references.
A skin name can refer to a per-car asset. Keep the original model context
when resolving it. Compare `directory_sha256` with bytes 8–39 of the
pack header before using a catalog with a different build.

The two application build scripts call the texture bound `--content-max-side`.
The default 128 includes all DDS mip levels up to that size, including
the smaller levels of larger textures and each declared cube face.
It does not reduce rendering resolution. Set 0 for geometry and material
IDs only. The upper limit is 2048. Larger profiles increase disk usage.
For a Mac race with a byte comparison on each hit run
`python3 scripts/check_native_races.py --case rocket --verify-content`.

#### Renderer integration

Use `runtime/content/asset_pack.h` and `runtime/content/model.h` with C++17.
Construct `fo2content::Pack(path, sha256)` once per pack. The digest callback
takes `(const void*, size_t)` and returns 32 bytes. The CommonCrypto adapter
in `apple_assets.h` is optional. FAC1 uses little-endian fields and 64-bit
file offsets, including on 32-bit hosts. No GPU handles are serialized.

* `pack.texture(mode, width, height, blocks, bytes)` returns tightly packed
  RGBA8 in source row order for DXT1, DXT3 or DXT5 (mode 1, 3 or 5).
  The source digest covers one mip's compressed blocks. Extra trailing
  bytes are ignored. Missing or damaged entries return an empty vector.
  The Apple player then decodes the original data. Keep texture creation,
  per-instance changes and sampling policy in the renderer.
* `fo2content::readModel(pack, sha256OfUnpackedModel)` returns validated
  immutable source data for supported v2 MATC models. Each stream has
  a stride, layout, count and bytes. Layout 0x002 is position only
  (12 bytes). Layout 0x112 is position/normal/UV
  (32 bytes). Layout 0x152 adds packed color before UV (36 bytes).
  Surface ranges use element units. Indices are absolute uint16 values
  within the referenced vertex stream. Use base vertex zero. The strip
  flag selects a triangle strip or list. Material slots are model-local.
  The game owns model selection, skins and deformation updates. See
  the scene binding rules below for runtime stream reuse.
* Program names are keyed by source digest in `config/material_programs.inc`.
  Compiled effect state lives separately in FMT1.

The 40-byte FAC1 header contains magic, a uint32 entry count and the
SHA-256 of the trailing directory. Each 92-byte record contains four
uint32 key fields, source SHA-256, payload SHA-256, uint64 file offset
and uint32 length. Payloads start at 16-byte boundaries. The directory
stays resident and reads verify payloads on demand. See
`scripts/prepare_content.py` for record kinds and binary layouts.

Set `FO2_CONTENT_PACK` to override the path. Since 12.13 the production
constructor requires the matching pack. Only the diagnostic executable
supports disabling the pack with an empty string. `FO2_CONTENT_TRACE=1` logs RGBA hits and program usage.
`FO2_VERIFY_CONTENT=1` compares hits to the DXT decoder and checks the active
effect slot. Disable verification for regular play.

### Binding FAC1 geometry to scene packets (12.2)

The Apple scene producer calls `fo2scene::ModelBindings::bind(packet, verify)`
before publishing a native draw group. A separate C++17 renderer can own
the same binding cache per scene producer. Keep the pack alive for the
lifetime of the cache. Prune expired source owners periodically. The
binding layer has no graphics API dependencies and uses the existing FAC1
directory. There is no dependency on the optional JSON catalog.

1. `fo2content::ModelIndex` reads mesh descriptors and maps the size and
   digest of each index stream to candidate surfaces. Commands retain shared
   snapshots, even if a game buffer is released before rendering.
2. A moving item can reuse indices when the whole source index buffer
   matches and the surface has matching topology, stride and ranges.
   Material, skin, owner, transform and motion history stay on the
   original item. Multiple models can share the same index stream.
3. Resident vertices require a matching stream ID or an exact comparison
   of the active range.
   Results are valid only for the same live resource and upload revision.
   Deformations, CPU streams, dynamic vertices and nonzero base offsets
   keep the game's vertices. Posed springs stay on the pose path. A
   missing or corrupt pack leaves the existing draw path available.

### Recognizing geometry on upload (12.3)

Call `fo2scene::uploadModel` with the registry and the same pack used by
the scene producer. For a complete static upload, the pack filters by
stream kind and size before computing SHA-256. FAC1 stores raw geometry,
so a match against both the directory ID and checksum allows the scene
to keep the original snapshot. The renderer queue can borrow its bytes
until the corresponding frame fence by retaining the returned snapshot.
A null result means the queue must copy its input. The registry still
tracks ordinary uploads. Partial writes clear the ID and copy on write
protects earlier frames.

The catalog retains surface descriptors. Untagged buffers load only the
candidate streams needed for comparison. Verification mode also reads
matched payloads at upload time to check them against the game bytes.
The original game still reads its archives and builds CPU geometry for
damage and other consumers. Backend storage still receives the upload.
A pack hit alone does not measure memory savings or frame time.

Run `python3 scripts/check_native_races.py --verify-content --case rocket
--case impact` for reset and contact tests. Verification compares the
selected geometry with the live packet, including on cache hits.
`[FO2 MODELS]` counts queued surface submissions per 120 scene frames.
`pairs` counts both streams from FAC1 and `indices_only` counts a prepared
index buffer with live vertices. `layered` is the subset of both counts
using layered paint. `early_indices` and `early_vertices` count draws that
reused the corresponding upload directly. All counters include repeats.

### Compressed model files (12.4)

The fallback and comparison paths in sections 12.4–12.12 describe
the diagnostic build. Section 12.13 covers the player and iOS app.

FAC1 kind 6 uses (raw size, stored size, zero, SHA-256 of the stored
BFS entry). Its payload is the 32-byte mesh source ID, a little-endian
uint32 prefix length, the original material prefix up to the stream count
and the opaque object data after the surface table. The geometry lives in
the mesh and stream records. Section 12.11 covers uncompressed files.

The Zoom guest hooks cover the 16 KiB read/seek refill at 0x560720 and
close at 0x560570. On first access, check sizes and read the actual
stored bytes from the open archive with pread. The portable
`fo2content::openModel` checks the complete logical source digest
before exposing any bytes. Missing records, altered files or bad
payloads leave the original BFS reader available. The file object owns the
verified byte view until close. Older packs without kind 6 remain usable.

Matching compressed entries bypass guest inflation. The adapter still
reads the stored source for identification and preserves the original
CPU parser for compatibility. `FO2_CONTENT_TRACE=1` logs each successful open as
`[FO2 MODEL FILE]`. Run the impact and rocket checks above to exercise it.

### Constructing CPU surfaces (12.5)

A verified model file also retains its FAC1 surface table and stream
layouts until close. At 0x58D888 the Zoom loader has resolved materials,
created buffers and allocated the array of 52-byte surface objects.
The guest adapter binds live handles to FAC1 element ranges and derives
flags from the current material. It checks all rows before writing the
array and moving the file cursor to the object table at 0x58DA06.
Unsupported ranges, other readers and pending asynchronous work keep
the original loop. This adapter has no graphics API dependencies.

With `--verify-content`, the impact scenario sets
`FO2_COMPARE_MODEL_SURFACES=1` to run the original loop and compare every
byte of its results to the new builder. Rocket uses direct construction.
Trace output records the mode and row count per table under
`[FO2 MODEL SURFACES]`. The original CPU loader still handles material creation, the object
hierarchy and files without a verified table.
The compatibility reader can supply the original surface records on demand.

### Creating model buffers from FAC1 (12.6)

Each verified stream retains its kind, count, stride, layout and payload
offset in the file view. At 0x58D5E0 the Zoom loader can use these fields
as the inputs to its vertex or index buffer constructor. The game retains
ownership of allocation, locking, unlocking, and reference counting. At
0x58D695 and 0x58D72E the guest adapter copies the complete FAC1 payload
into the locked buffer in one operation. This skips the 16 KiB reader
loop. The verified stream owns the data for this copy.

The adapter checks the current stream slot, remaining count and file
position before supplying a header. Before copying it also checks kind,
length and writable destination. Each successful step moves the file
cursor to the next boundary and invalidates the old read window. If a
step declines, the original read starts at the same boundary. Pending
asynchronous work also takes the original path.

With `--verify-content`, impact sets `FO2_COMPARE_MODEL_STREAMS=1` and
compares the game's reads against the verified bytes before unlock.
Rocket exercises direct construction. The check requires every stream
in the opened model files, including both buffer kinds, and compares
the ordered direct header and payload sizes in the trace.

### Model material tables (12.7)

FAC1 kind 7 uses the material count, prefix size, zero and SHA-256 of
the original model prefix. Models sharing a prefix reuse one table.
Each 108-byte record contains four uint32 byte lengths for the material
name and three texture names, six uint32 fields in factory order
(1, 0, 3, 2, 4, 5), four 16-byte vectors and a final 4-byte scalar.
Strings refer to the verified prefix and preserve the original encoding.
The game skips 24 bytes between the six fields and the vectors.

The portable reader checks the complete table against the verified file
before exposing rows. Older packs and invalid rows use the original
material loop. At 0x58D2A1 the Zoom adapter stages the four strings in
the invalidated read window, uses the game's own string assignment routine
and passes prepared values to the original material factory. The factory
still chooses textures and applies per-instance skins. An oversized row
or pending I/O leaves the file position untouched for the guest reader.

With `--verify-content`, impact sets `FO2_COMPARE_MODEL_MATERIALS=1` to
compare the original loader's four strings and 92 parameter bytes for
every slot. Rocket checks the same values after direct construction.
`[FO2 MODEL MATERIAL]` records the mode and ordinal within the model.

### Model hierarchy (12.8)

FAC1 kind 8 uses the surface count, tail byte length, zero and SHA-256
of the verified bytes following the surface table. The index has three
sections in BMOD, MESH and OBJC order. Each starts with a uint32 count.
Rows store four uint32 values (tail-relative start, primary and secondary
name lengths, reference count). BMOD rows additionally contain ten floats
for the minimum, maximum, center and radius. The cooker derives the radius
from the half extents, matching the Zoom loader. Names, transforms and
reference ordinals share the existing file view.

The portable reader validates tags, lengths, links and section boundaries.
Unknown or incomplete tails leave the original object reader available.
Only the full Zoom constructor uses this index. It supplies BMOD bounds,
MESH and OBJC names and matrices, and the surface and group ordinals.
The game allocates its containers, assigns strings, resolves each live
pointer and manages subsequent animation and damage. The second name
remains in the source view because this constructor discards it.

In `--verify-content` races, impact uses `FO2_COMPARE_MODEL_OBJECTS=1`
to compare the original output against the table. Rocket checks the
direct path. Both check group bounds and surface pointers, mesh links,
node names and both copies of each transform. `[FO2 MODEL NODE]` logs
kind, slot and link count per row. The original guest handles files without an index.

### Unified model loader (12.9)

`fo2content::openModel<Hash>(pack, rawSize, storedBytes)` replaces
`modelFile` and its separate `SurfaceTable` output. The result is an
optional `PreparedModel`. The FAC1 format and the standalone `readModel`
API are unchanged. Provide a streaming SHA-256 implementation with
`update(data, length)` and `finish()` returning a `Digest`. The Apple
adapter supplies `AppleSHA256`.

Each stream owns its FAC1 bytes. Material string offsets refer to
`prefix`, while object offsets refer to `tail`. Add `tailOffset` to an
object offset only when interacting with the guest file cursor.
`visit` traverses a logical range in order. It feeds the hash directly
from the parts and synthesizes original headers and surface records
on the stack. Its callback must consume each span before returning.
`read` copies a requested range, including ranges across section
boundaries, without allocating a contiguous model image.

Compatibility reads use windows of up to 16 KiB. With
`FO2_CONTENT_TRACE=1`, `[FO2 MODEL READ]` reports logical size, bytes
copied into the guest file window and direct 32-bit words at close.
These counters exclude archive I/O, verification, string assignment
and uploads to render buffers.

### Direct model version and counts (12.10)

At the empty-window branch of the synchronous BFS read (0x5605EE),
a four-byte request can use `PreparedModel::scalar`. It recognizes
the validated material header, stream and surface counts, hierarchy
section counts and MESH group counts. Empty sections still have a
count word. The adapter writes the value to the caller's destination,
advances the logical cursor and resumes at the original read epilogue.
An unknown position, unavailable index or pending I/O leaves the read
to the existing refill path. Forward seeks retain their original hook.

Through 12.14 Rocket expected seven words per model plus one per mesh
and zero window bytes. See 12.15 for the current count.
Impact sets `FO2_COMPARE_MODEL_SCALARS=1` alongside the four
existing comparison flags and expects every byte through the window
with zero direct words. Neither check measures filesystem traffic.

### Uncompressed BFS models (12.11)

The packer also emits kind 6, 7 and 8 records for supported raw BFS
entries (flag 0). Stored size equals logical size and the kind 6 key
uses the mesh source digest. Equal raw entries share one record.
Raw and zlib versions of the same source have distinct storage keys
but share the mesh, streams, materials and object tables.

Both the four-byte read and refill hooks now accept either storage
mode. The size pair narrows the lookup before any archive read.
The adapter verifies the stored digest and the reconstructed logical
digest before advancing the cursor. Older packs without raw records
continue through BFS. Trace lines for model opens include
`storage=raw` or `storage=zlib` from the guest compression flag.

The mixed archive test in `tests/test_prepare_content.py` checks both
keys, alias deduplication and rejection of changed raw bytes. A race
only exercises uncompressed reads if its log includes `storage=raw`.

### Auditing the original model parser (12.12)

Set `FO2_CONTENT_TRACE=1` to audit compatibility reads. After the first
version read in the Zoom constructor (0x58D223), the adapter checks
whether the file actually acquired a prepared model. This catches
missing pack entries and loose files that never reach a successful
FAC1 open. Each prepared constructor logs `[FO2 MODEL VERSION]`.
The file address can be reused after close.

`[FO2 MODEL FALLBACK]` reports the file address, section and logical
byte offset. An unprepared constructor reports `unprepared` at offset
zero. Prepared reads are reported at window refill, before any data is
copied. One refill can serve multiple field reads. A section identifies
the beginning of that refill. The direct adapters invalidate the window
as they advance. String assignment using scratch space is independent
of these refills.

Set `FO2_STRICT_MODELS=1` to stop guest execution on the first such
fallback, even without tracing. This also requires the version word to
arrive directly with the expected cursor and value. Leave the variable
unset for ordinary compatibility or intentional comparison runs.

`scripts/check_native_races.py --verify-content` enables strict mode
for direct runs. Impact leaves it off and requires a reference header
refill for every prepared constructor. Both modes reject unprepared
constructors. This checks parser coverage while the original allocation,
resource locking and object construction code is still in use.

### FAC1-only model constructor (12.13)

The macOS production player and the iOS app compile a private copy
of `recomp_0023.c` generated by `scripts/model_calls.py`. The generator
verifies the constructor and its lifted suffixes before dropping the
material, stream, surface and object parsing blocks. The 12.13 version
retained eight four-byte read sites, reduced to seven in 12.15.
Section 12.17 covers their replacement and the pending I/O check.

The game still owns material factories, strings, buffer creation,
locks, object layouts, references and cleanup. The direct loader fills
their inputs. Twelve of the sixteen secondary entry points can resume
through native dispatch since 12.18, including one with a separate x87 prologue. The
four entries inside the removed surface loop stop with an address.
A declined direct adapter or an unprepared file also stops loading
with `[FO2 MODEL ERROR]`. Rebuild the pack from the same archives as
the player when changing models. Unsupported custom models require
the diagnostic player until the packer supports them.

`python3 scripts/build_macos.py --production` also links
`work/production/fo2-model-reference` using the untouched comparison
object. It uses the same packs as `fo2`. Only the main executable is
packaged in the app. Use the reference binary for `FO2_COMPARE_MODEL_*`
flags. The race checker selects it for Impact with `--verify-content`.
Impact without that option exercises the production constructor.

### Native material and buffer construction (12.14)

The production constructor calls `fo2_model_build_materials` and
`fo2_model_build_streams` in `runtime/guest/model_resources.inc`.
Both enter with synchronized guest registers. The adapter checks the
stack pointer and restores the argument registers and indirect target.
`callGuest` checks the stack balance for each callback.

For every material, C++ assigns four strings from the checked FAC1 row
and passes the parameters and model context to the game's material
factory. The constructor frame has room for 512 material handles.
The existing string assignment routine retains ownership of any heap
storage. The reference executable still uses the lifted material loop.

C++ allocates the stream array through Zoom with its four-byte count
prefix and 20-byte rows. It takes typed metadata from FAC1, calls the
device's vertex or index factory, locks the resource, copies the stream
and unlocks it before publishing the row. The original object retains
the handles for drawing, deformation and destruction. Secondary entries
D5E0 and D7D1 reuse the existing array and resume at the current or next
row. The allocator, device methods and destructor are still guest calls.

With `FO2_CONTENT_TRACE=1`, each completed table emits a
`[FO2 MODEL BUILD]` line. The verified race checks require both totals
for every direct model and no native build messages in reference mode.

### Native model hierarchy (12.15)

`fo2_model_build_nodes` in `runtime/guest/model_nodes.inc` fills three
arrays initialized by the game through 12.15 and by C++ since 12.16.
Groups resolve FAC1 surface indices
into guest pointers. Meshes store up to three group pointers and LOD
distances, using the first group's bounds. Meshes and named objects
receive both copies of their transform and a game-owned string.
The game's allocator still manages the surface pointer vectors. Array
construction, physics attachment and destruction retain their original
ownership rules.

The direct path reads exactly seven scalar words per model, including
counts for empty sections. Mesh link counts come from FAC1 rows.
`FO2_VERIFY_CONTENT=1` checks the resulting links, bounds, LOD distances,
names and matrices. With `FO2_CONTENT_TRACE=1`, each nonempty hierarchy
section emits a build total. Run `scripts/check_native_races.py` with
`--verify-content --case rocket --case impact` to exercise the direct
constructor in Rocket and compare the original constructor with FAC1
in Impact.

For manual eight-car test scenes, set `FO2_SCENE_DAMAGE=1` in the
player environment. Every 25 ticks through tick 6000, `[FO2 SCENE DAMAGE]`
reports loose and released parts whose owner matches the car and whose
node has no parent. These are instantaneous counts. Use
`FO2_SCENE_MOTION=1` separately to observe body vertex changes.
Neither probe requires the RT car pass.

For the extended Impact check, use a temporary copy of
`scripts/scenes/derby-impact.json` with `park_ai` false and change the
two rows from Z = ±19 to ±23. Run the production player for 48 seconds
after race readiness with both probes enabled. AI collisions vary, so
the standard race check keeps its fixed grid and has no damage quota.

### Native model arrays (12.16)

The direct constructor calls `fo2_model_array` in
`runtime/guest/model_arrays.inc` for each nonempty section. It passes
the allocation size to the game's heap and publishes the first row
through the existing model fields. The count is at the start of the
allocation. The original deleting destructors depend on these offsets.

| Section | Row bytes | Prefix bytes | Initial state |
| --- | ---: | ---: | --- |
| Surface | 52 | 4 | Flags 0x300 and topology 4 |
| Group | 60 | 4 | Group vtable, one reference and an empty vector |
| Mesh | 288 | 16 | Mesh vtable, one reference, two identity transforms, empty name and invalid index |
| Named object | 240 | 16 | Base vtable, two identity transforms and empty name |

Secondary entry DA50 initializes the remaining group rows in place.
The other publication entries accept an existing allocation. The
reference player retains its lifted allocation and initialization loops.

`python3 scripts/check_native_races.py --verify-content` compares the
array trace against surface and hierarchy totals. On the direct path it
sets `FO2_VERIFY_MODEL_ARRAYS=1`. The first use of each section exercises
three private arrays with 3, 1 and 2 rows. Group, mesh and object deletion
must return the allocation address. Surface rows use a direct heap free.
The check also exercises a group with allocated vector storage. It does
not unload a live race or measure heap leaks.

### Native version and section counts (12.17)

The production constructor calls `fo2_model_word` for the version and
the material, stream, surface, group, mesh and named object counts.
The generator removes each call to 0x54C5A0 and its argument setup.
The material builder initializes the four temporary strings previously
set up between the arguments and the second call.

The adapter drains pending I/O through 0x559D50 before looking up the
open file. It checks the BFS reader type, requires an empty read window
and verifies the section order and logical cursor against FAC1. Empty
sections still consume one count word. The first lookup still reads
the archive entry for fingerprinting through 12.18. Section 12.19
describes the production lookup by path.

Through 12.19, with `FO2_CONTENT_TRACE=1`, each production model closed with
`window=0 words=7 native=7`. The native count excludes values delivered
by the compatibility reader. The Impact comparison in
`scripts/check_native_races.py --verify-content` expects the full logical
size through the window and both word counters at zero.

### Native constructor dispatch (12.18)

`runtime/guest/model_constructor.inc` owns the production sequence from
file open through cleanup. The main entry creates a 16-byte aligned guest
frame, clears the model fields up to the material factory and opens the
requested path through Zoom. C++ drives the seven FAC1 reads, builds the
resources and fills the four arrays. It then closes the handle, destroys
the four temporary strings and releases the file wrapper through the
shared game routines. The caller retains the model and its resources.

The generator checks the original region digest and emits 17 ABI wrappers.
Each uses its own entry address for register and x87 handling. Twelve
secondary entries resume work using the existing stack frame. The four
retired surface entries still fail before reading the frame. The original
constructor remains available in the comparison executable.

`tests/model_constructor_check.cpp` uses simulated memory and callbacks
to check entry routing, section order, stack cleanup and restored registers.
In live races, `--verify-content` requires one
`[FO2 MODEL CONSTRUCTOR] entry=0058d1d0 closed=1` per direct model and
none in the reference run. This marker follows the handle and FAC1
registration checks. It does not indicate destruction of the loaded model.

### Path-indexed model loading (12.19)

Rebuild `fo2-content.bin` with the game whenever model files or archive
mount order change. Older packs lack the path index. During cooking,
`scripts/bfs_names.py` decodes the BFS filename dictionary. The two
16-bit halves of each entry's key select the directory and filename.
Paths use forward slashes and lowercase ASCII. The last archive listed
in `filesystem` takes precedence, including when its replacement asset
cannot be prepared.

FAC1 type 9 uses the SHA-256 of the full normalized path as its key.
Its payload contains the original and stored sizes as little-endian
32-bit integers, the stored digest and the normalized path bytes.
Multiple paths may point at one type 6 model record. The reader checks
the path and target and verifies the reconstructed model digest.
Bad or absent entries stop loading and report the requested path.

In 12.19 the production constructor owned its logical cursor and a temporary
16 KiB guest string buffer. It no longer opens a Zoom file or reads
the original model bytes. The buffer and FAC1 registration are released
when the session ends. The comparison executable still uses the BFS
reader. Both applications still need archives for other assets.

`--verify-content` requires `storage=fac1 path=...` for each direct
model and rejects those markers on the reference path. The path test
in `tests/test_prepare_content.py` also loads a model after removing its
temporary input archives and checks the opposite mount order.

### Direct access to model tables (12.20)

In 12.20, after FAC1 lookup and integrity checks, `takeModelTables`
converted the verified model into owned
material names and parameters, streams, surfaces and three node arrays.
Each named node contains its transform. Links are indices within the
surface or group array. Stream payloads, surface storage and link vectors
move into the tables. The temporary prefix and tail can then be released.

The production constructor gets counts from those arrays. It resumes
partially constructed resources by row index and still drains outstanding
game I/O at section boundaries. It uses guest scratch space for one name
at a time. Buffer uploads still copy the payload to locked device memory.
In 12.20 this conversion still required knowledge of the original layout.

With `--verify-content`, direct runs require a `[FO2 MODEL TABLES]` marker
per model and reject file read, version read and stream header events.
The Impact reference run retains the original byte cursor and must read
the entire logical file through the window.

### Build-time model tables (12.21)

Rebuild `fo2-content.bin` for macOS and iOS. The production loader requires
FAC1 type 10 (`FMD1`) for every requested model. Its key uses the same
raw size, stored size and stored digest as type 6, so existing type 9
path records select it directly. The first 32 bytes after the magic
select the mesh by its source digest. Geometry stays in the existing
mesh, vertex and index records.

The cooker writes these sections in order using little-endian 32-bit
counts, lengths and indices. Strings contain exactly the declared number
of bytes, without a terminator.

| Section | Row layout after the section count |
| --- | --- |
| Materials | Four lengths, 92 parameter bytes in factory order, four strings |
| Groups | Ten bounds floats, surface count and surface indices |
| Meshes | Name length and name, 64 transform bytes, group count and group indices |
| Named objects | Name length and name, 64 transform bytes |

`readModelTables` in `runtime/content/model_tables.h` checks payload
digests, counts, string lengths, link ranges and the final record extent.
It decodes directly into owning rows. The game still creates its own
strings and GPU resources. Original-layout records 6–8 remain available
for reference runs and offline validation. Production reports a missing
or malformed table and stops loading that model.

Use `scripts/check_content.py` to validate a complete pack. For independent
comparison, run the macOS binary built from `tests/content_model_check.cpp`
with the pack path, `--tables` and one or more model paths. It checks the
cooked materials, streams, surfaces and hierarchy against the old reader.
Verified direct races require `[FO2 MODEL TABLES] format=FMD1`.

### Named 2D textures (12.22)

FAC1 type 11 indexes complete power-of-two 2D DXT1/3/5 textures with one
level or a full mip chain. The default 128-pixel profile covers 605 paths
in the current archives. The key is the SHA-256 of the lowercase path
with forward slashes, using the same archive precedence as model paths.

Each record begins with `FTX1`, then five little-endian uint32 values
(mode, width, height, level count, path length) and the path bytes.
Each level contains the SHA-256 of its compressed blocks followed by the
blocks themselves. Their length follows from dimensions and mode. The ID
selects a shared RGBA record. Compressed bytes preserve the texture shadow
for CPU reads and later partial updates.

The named constructor resolves the path before opening the DDS. The game
keeps control of device sizing and resource creation. The bridge queues
the selected levels in order, retains the shadow and skips guest locks
and DXT decode. A missing or invalid record, a partial chain, a cubemap
or a disabled render FIFO uses the existing file path. Memory textures
and large textures can still use the RGBA cache for individual levels.

Rebuild the pack before running `scripts/check_native_races.py --verify-content`.
This requires direct uploads and compares the prepared pixels with the
CPU decoder. `tests/content_texture_check.cpp` accepts a pack and paths
for a standalone comparison with the block-based lookup on Apple hosts.

### Device-selected block textures (12.23)

FAC1 type 12 (`FTX2`) indexes large 2D textures whose complete DXT1,
DXT3 or DXT5 chain is already suitable for BC1, BC2 or BC3 sampling.
The cooker selects power-of-two dimensions from 4 to 4096 with a longest
side above 128, one level or a complete chain, and no cube or volume flags.
A full `FTX1` entry takes precedence when using a larger RGBA profile.
Setting the profile to zero disables both texture path types.

The path key and override order match type 11. After the magic, ten
little-endian uint32 fields describe the DXT mode, width, height, level
count, path length, archive name length, compression flag, offset, stored
size and uncompressed size. The next 32 bytes are SHA-256 of the entire
uncompressed DDS, followed by the path and archive name. The archive
remains required. The loader reads that range, inflates it when needed,
checks the extent and digest, and queues the selected mips together.
It does not parse the archive directory or convert texels to RGBA.

Metal selects this path only with BC support and without CPU ray tracing
material access. The regular file path remains available on other devices,
for missing or changed archive data, and with `FO2_DISABLE_BC=1`.
The sampled image shares the compressed shadow. A CPU lock, copy or mip
generation restores writable RGBA storage. Render targets stay uncompressed.
Look for `[FO2 GPU]` at startup. With `FO2_CONTENT_TRACE=1`, look for
`[FO2 BC]` per queued chain and `[FO2 METAL BC]` for actual Metal uploads.

Run `--metal-check` for sampling, alpha and CPU readback. The standalone
`tests/content_block_check.cpp` uses zlib (`-lz`) and accepts a pack,
game directory and list of paths to check archive payloads independently.

### Track geometry (12.24)

The cooker reads the material, stream, surface and fixed-object sections
of `track_geom.w32` (0x20001). FAC1 type 13 stores one `FTG1` table per
distinct track. Its key is the surface count, static count, zero and SHA-256
of the first indexed surface's complete index buffer. Last-mounted archive
paths take precedence. Conflicting tables with the same key fail the build.

* The header has four little-endian uint32 counts after the magic (streams,
  surfaces, fixed objects and materials).
* Each 48-byte stream descriptor contains kind, count, stride, layout and
  SHA-256. Vertex fingerprints cover the packed XYZ triples, so changing
  baked colours does not invalidate bounds. Index fingerprints cover every
  byte of the stream.
* Each 56-byte draw contains material slot, vertex stream, first vertex,
  vertex count, index stream, first index, index count, strip flag and six
  float32 bounds (minimum XYZ then maximum XYZ). Offsets are elements.
  Billboard rows stay zeroed to preserve surface ordinals. The fixed prefix
  is used only after checking the sequential W32 object references.

The static scene cache and tree passes use the prepared ranges and bounds.
The game still loads W32, applies lighting and creates vertex and index
buffers. FTG1 binds the current immutable revisions without storing a second
copy of those bytes. Material selection, movable objects, billboard expansion
and physics remain live. Unknown geometry or a changed stream uses the
existing live mesh reader. Retired or replaced buffers invalidate the cache.

With `--verify-content`, the macOS race check requires every eligible
surface to match the live reader, including its bounds, buffer revisions
and topology. For an independent check, compile `tests/content_track_check.cpp`
on macOS and pass the pack as its sole argument. Feed the original W32
files on stdin, each prefixed by its little-endian uint32 byte length.
The checker reconstructs the live buffer bindings and compares every
indexed range and box, including surfaces outside the static cache.

### Native scene resource lifetime (12.25)

The producer builds a `Packet` using game handles. Before queueing a draw,
`Submission::resolve` looks up native images in the scene registry and
checks the expected texture type for each material slot. Shadow views
resolve foliage masks once when collecting casters. Both paths preserve
the first vertex of each captured buffer range and clear the buffer
handles. Metal consumes the resulting submission and native targets.

Retiring a handle removes its registry entry. Already queued draws retain
their images and immutable geometry revisions through the frame arena.
Reusing a handle cannot redirect an older draw. Uploads to the same image
still follow command order. Motion history compares weak image ownership
so a recycled address cannot inherit the previous texture's motion.
Shutdown drains the worker and releases both arenas and the registry.

The game still initiates loads, uploads and releases. The bridge publishes
the aliases and checks the active device. The native scene renderer needs
no game object lookup to draw a submitted mesh.

The standalone C++17 checks in `tests/scene_resource_bindings_check.cpp`,
`tests/scene_motion_check.cpp` and `tests/scene_track_check.cpp` exercise
handle reuse, buffer offsets, texture types, motion and foliage ownership.

### Texture-only scene groups (12.26)

Stone Skipping includes six opaque quads using program 40 in queue 1.
Their 20-byte XYZ + UV vertices (layout `0x102`) store the UV pair at
byte 12. The live reader and FTG1 use the same layout check. The scene
submission retains the color image and skips surface lighting and shadow
sampling. In HDR the shader converts the sampled color to linear RGB.

The Stunt check requires a positive `unlit_draws` count and equal attempted
and queued group counts in every reported sample. Other texture draws
and the pool water pass still have separate checks. The tutorial keeps
physics paused, so this check covers the starting view.

For an iOS Simulator race, set both `SIMCTL_CHILD_FO2_TEST_LEVEL` and
`SIMCTL_CHILD_FO2_TEST_SCENE` to `stone-skipping` and set
`SIMCTL_CHILD_FO2_SCENE_STATS=1` before running
`python3 scripts/ios_simulator.py --mode race`. The simulator creates a
private copy of the bundled game data in its temporary directory, using
the same timestamp and process ID as the log directory. The regular race
and physical device builds use the bundled assets directly.

### Native material passes on macOS

The game still calls its original loader import. The adapter hashes the
source, selects the prepared record and exposes the technique, parameter
names and stream format through the existing game interface. A single
material owns its native texture storage and program pair. Device loss and
release drop them. Program creation waits for first use unless material
verification explicitly exercises Box4.

The T0 converter accepts explicit texture assignments, clamp, point and
linear filtering and literal float4 constants. A parameter may feed
multiple slots, including the four shadow taps. Values come from the
compiled literal programs. Box4 uses a separate fingerprinted layout
with four sampler expressions and an inline pixel shader.

### Direct game material submission on macOS (10.7)

Each Apple build applies `scripts/material_calls.py` to a private compilation
copy of recomp_0024.c. Six complete instruction ranges are checked by
SHA-256 before replacement. The shared lift stays unchanged.
The loader table retains metadata, device reset and release methods only.

The texture producer at 005AD305 sends four resolved handles in one call.
The adapter resolves the used slots to native storage at this boundary.
When a slot changes or clears, the frame arena holds the old storage
until pending and queued writes can no longer reference it.
Three wrapper entries capture texture and sampler state and report one
pass. Selection at 005B1650 submits the ordered writes and shaders after
game-side constants are ready. Repeated selection resubmits the writes.
The wrapper at 005B1090 clears the selected index and restores the saved
bindings once, leaving shaders bound. No virtual pass or texture setter
is installed.

Selection walks the prepared writes in order. Each write supplies a
typed renderer field with a native resource pointer when needed.
Constant rows go directly from the prepared material into the frame
arena. Synchronous
selection consumes the same rows while the material is live. Both paths
bind the vertex and pixel programs last, including explicit nulls.
The loader proxy ends at its format string. Its old scratch row and the
runtime readers for D3DX assignment, pass and technique layouts are gone.

Each packed material with textures owns a native snapshot. The FIFO
flushes pending material writes before capture and restore. Capture keeps
the texture storage and sampler keys 1–12 for each selected slot. Restore
refreshes derived image views and invalidates only the matching entries
in the producer cache. The snapshot releases its texture references on
restore. On reset or destruction its storage retires after the last queued
operation. The same FIFO retires the program pair after pending commands.

Program storage is created directly from the bounded bytecode ranges in
the prepared record. The queue borrows those pointers until retirement.
Live state and saved blocks share ownership. A guest shader query can
create a compatibility interface over the same storage on demand. The
producer retains the bound program storage. Retiring a material or
an unrelated guest handle leaves the cached identity valid. A pixel-only pass
explicitly clears the previous vertex program. A pass without texture
slots owns programs but queues no capture or restore.

With scene inventory enabled, `[FO2 MATERIAL PASS]` reports `captures`,
`restores` and `binds` separately from general state block operations.
Repeated selection and passes without textures can make the bind count
differ from the number of snapshots. The
[dependency audit](renderer-dependencies.md) tracks the migration.

`FO2_D3DX_TRACE=1` logs `prepared=1` at load and `[FO2 PROGRAMS] native`
at first use. The direct bind counter reports every 10,000 submissions.
`FO2_VERIFY_MATERIALS=1` checks the active material program
and compares the bytes and stage of each prepared program against the
loaded record, including Box4 even when the pass is never drawn.
