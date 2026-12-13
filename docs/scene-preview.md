# Native scene rendering

## Build profiles

The macOS release (`python3 scripts/build_macos.py --production`) and
the iOS native preview (`FO2_IOS_SCENE_PREVIEW=ON`) define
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
translated shaders and fixed-function rendering. The regular iOS profile
retains the compatibility path.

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
A missed layer restores guest postprocessing for subsequent frames.
Set `FO2_SCENE_DIRECT_POST=0` for the previous path. In that path the
renderer recognizes redundant draws by shader IDs and texture dependencies.
With `FO2_SCENE_STATS=1`, `[FO2 POST]` counts bypassed and retained calls
per 120 visits to the guest pass. In the native renderer summary,
`seeds` and `hdr_resolves` count background decodes and SDR conversions,
`linear_draws` counts translated draws sharing the target, and
`replaced_post` counts skipped draws over the reporting interval.

Set `FO2_SCENE_UNIFIED=0` for separate native layers and original filters.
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

### iPhone preview build

Configure the device Xcode project with `cmake -S ios -B work/ios/iphoneos
-DFO2_IOS_SCENE_PREVIEW=ON` after the initial iOS setup. Signed builds from
this configuration use native-only rendering even when launched from
the Home Screen. HDR defaults on.
The launcher still controls resolution, FPS and SSR. Set the CMake option
back to `OFF` for the regular build defaults.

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
set `FO2_SCENE_RESET_CAPTURE=1` to steer right after launch and tap Reset
9.5 seconds after scenario readiness. This is timed input. Traffic or
an automatic reset can change the outcome. With `FO2_SCENE_INVENTORY=1`
the first blended body draw per 300 presents logs its frame and requests
a screenshot in this test. Compare it with `[FO2 RESET]` input frames.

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
color correction and bloom programs. These draws normally reach ScenePost
and can be superseded by native HDR. Verify against `replaced_post` in
a control run with strict mode off and `FO2_SCENE_DIRECT_POST=0`. The tag alone
does not establish that an effect was replaced. For a negative test set
`FO2_SCENE_LIT_MATERIALS=0` and look for additional `program-state` drops.

### Race HUD and screen effects

During a native race outside RT, orthographic draws with known
programs and layouts can use the scene queue for textured HUD elements,
vertex-color fades, dual-UV alpha masks and flares. The 16×16 visibility
target has separate position-only, alpha-tested and clip-space filtering
passes. Renderer slots 15, 22, 27 and 37 share the default static effect.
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
textures, plus diffuse lighting for the other parts. It shares the race
shaders but keeps the garage depth and blending settings. Both selectors
require a depth attachment and the expected 2D and cube map bindings.

Unknown programs and incompatible inputs use compatibility drawing
outside races in developer builds. Native-only builds skip them and log
`frontend-draw`. Set `FO2_SCENE_INVENTORY=1` to see `[FO2 FRONTEND]` counts
every 120 presents and on entry into a race. The final field counts
rejected draws in native-only builds or compatibility draws otherwise. `FO2_SCENE_HUD=0` disables the native overlay routes,
including this selector. The race strict-mode counters are separate.

The engine and lifted D3DX effect code can submit texture, program,
constant and pipeline changes through the same encoder as recorded effect
replay. A verified device token and argument count are required. Simple
consecutive pushes become local C arguments. Split control flow keeps the
original stack arguments. Recording and pass tracking retain their hooks.
Set `FO2_DIRECT_STATE=0` to disable these producer shortcuts for comparison.
The Metal queue still uses the shared encoder in this mode.

The guest maps 24 device setters to `fo2render::StateUpdate` fields.
Each queued update holds resolved resources and frame-owned data. The
adapter applies the update to the live or recorded state in FIFO order.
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
commands, then read the adapter state without dispatching a guest method.
A resource read transfers one owned reference to the handle table.

With `FO2_SCENE_INVENTORY=1`, `[FO2 STATE]` reports accepted direct calls
(including redundant writes) and queued updates by category after filtering.
The counts cover different stages and should not be added together.
`blocks` counts queued state-block commands, `cached` counts local state
reads and `reads` counts ordered adapter queries.
`legacy` counts light and clip-plane setters routed to synchronous compatibility
handling. Software vertex processing stays disabled. `[FO2 INPUT]` details rejected material slots during strict runs.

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
call or stack argument decoding. The device token and handle guard the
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
banks in `runtime/guest/shader_registers.h`. The shared `DrawState` has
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

`runtime/guest/material_parameters.h` maps the original register layout to
`runtime/render/material_parameters.h`. Sprite shaders receive clip rows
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

In iOS builds configured with `FO2_IOS_SCENE_PREVIEW=ON`, choose MetalFX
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
- `sync` counts the synchronous dispatcher, including resource and surface
  fallbacks. Rejected queue attempts do not add another count.
- `hud` counts accepted replay operations separately from recording.
- `factory` records Direct3DCreate9.

The report measures remaining dispatch through these entry points.
Direct scene commands, native state submissions and internal backend calls
are outside its scope. Use `FO2_SCENE_INVENTORY=1` for direct path counters.
Logging adds synchronization and per-frame I/O. Disable it for timing runs.

The startup hooks validate the receiver and its method table before reading
the remaining stack arguments. For example, slot 4 consumes one word for
the adapter and three for a shader. A handled call returns the consumed
byte count in the high word even when its status is zero. Returning zero
for the whole pair would run the original call again.

The inventory still reports the two adapter factory requests during startup.
Direct setup and upload sites can use compatibility objects internally.
A clean race interval only establishes that the guest did not go through
the measured dispatcher paths in that interval.
