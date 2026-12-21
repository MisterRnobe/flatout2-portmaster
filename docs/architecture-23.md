# Stage 23.1 — removing the graphics ABI from the player

Source baseline a3ab176 (22.3), branch codex/native-scene-renderer. The local
22.4 stress draft is outside this work. The existing macOS production
artifacts postdate 22.3 and may contain diagnostics from that draft.
Race observations below use only the archived 22.3 logs. No new device runs.

Goal: retain recompiled game logic and its ordinary virtual calls. Each
player links exactly one graphics backend. No D3D9 guest device, method
slots, descriptor dispatch, graphics COM emulation or D3DX effect proxy
may be required or compiled into that target. Offline tools can remain separate.

## Reproduce the baseline

After a full macOS production build, run from the project root:

```sh
python3 scripts/fo2_abi_inventory.py
python3 scripts/check_renderer_dependencies.py
python3 -m unittest discover -s tests -p test_renderer_boundary.py
```

[Inventory](../scripts/fo2_abi_inventory.py) writes local CSVs under
work/abi-inventory. Keep the matching lift and objects together. The
script reads existing files and cannot prove their freshness. No private
generated source is checked in.

* hooks.csv groups by source, original instruction and hook. It reuses
  [graphics_sites](../scripts/graphics_sites.py) on the 41 game C units,
  substituting the production models and materials variants of 0023 and
  0024. Excludes d3dx_recomp, dispatch and import data. This is a source
  scan before preprocessing, including conditional paths. It misses
  uninstrumented calls, inline helpers and calls via aliases.
* device.csv maps literal references to the device and game renderer
  globals. Multiple generated copies may share a PC. Blank PC means
  no original instruction annotation on that line.
* links.csv matches undefined Mach-O symbols to global definitions in
  seven host/render objects, with a separate presence check in the player.
  Each entry is an object/symbol pair per candidate provider, not a call
  count or evidence of execution. Inspect before stripping. The production
  model variants of guest_runtime, 0021 and 0023 replace reference objects.

## Where the old contract survives

[macOS](../scripts/build_macos.py) and [iOS](../ios/CMakeLists.txt) both
define FO2_NATIVE_ONLY alongside FO2_METAL and NFS_D3D9_BACKEND and compile
the bridge, adapter and Metal checks. The current [dependency test](../scripts/check_renderer_dependencies.py)
even requires backendApplyState, backendReadBinding and backendReadState.
It checks selected libraries and symbols, not absence of D3D9 semantics.
The [iOS build](../scripts/build_ios.py) targets arm64 and iOS 17.0.
Older targets need separate platform work even after graphics migration.

| Consumer → current provider | Symbol references present in macOS player | Consequence |
| --- | ---: | --- |
| main → bridge | 4 | Move window, size, compatibility settings and shutdown to host lifecycle. |
| generated C → bridge | 10 across 3 objects, 8 names | 0010, 0023 and 0024 call target save/restore, mip binding, post selection, texture open/finish and register verification directly. |
| guest_runtime → bridge | 54 | Split native packet submission and resource services from ABI decoding. |
| bridge → guest_runtime | 6 | Account for callbacks and waiting with game lock released. |
| bridge → metal_adapter / renderer | 55 / 3 | Move backend work behind native commands. |
| metal_adapter → bridge | 4 | All four are test functions. Isolate checks from player linkage. |
| guest_runtime → metal_adapter / renderer | 6 / 1 | Removing the bridge alone leaves platform coupling. |

### Generated game code

449 hook sites on 447 PCs, 1,051 generated copies. 275 sites in 0023
and 174 in 0024. Two PCs (005AD974, 005B0AEE) probe STATE_ARGS and
SETUP_STACK. Counts below are sites, not executed calls.

| Family | Sites | Dependency to retire |
| --- | ---: | --- |
| OPEN_ADAPTER, SETUP_STACK | 2 + 31 | Factory, capabilities and setup queries |
| DEVICE_LOAD, DEVICE_DIRECT, DEVICE_ACTION | 88 + 111 + 5 | Device identity, returned register values and state writes |
| DEVICE_ARGS, DEVICE_STACK, DEVICE_STACK_LW | 12 + 46 + 35 | Method numbers and calling conventions |
| STATE_ARGS, STATE_STACK | 7 + 18 | State and block operations |
| RESOURCE_ARGS, RESOURCE_REF, RESOURCE_STACK, RESOURCE_TAIL | 3 + 31 + 22 + 1 | Resource identity, reference counts and lifetime |
| SURFACE_STACK | 25 | Surface access, transfers and queries |
| BIND_BUFFER, DRAW_RANGE | 5 + 3 | Stream and indexed draw arguments |
| SCENE_BOUNDARY, CLEAR_FRAME, PRESENT_FRAME | 2 + 1 + 1 | Frame lifecycle and restored device descriptor |

95 of 111 DEVICE_DIRECT sites are sampler (42), texture stage (28) or
raster state (25). See [state decoder](../runtime/guest/state_update.h).
Separate from these hooks, 9,454 FO2_SLOT occurrences cover mixed virtual
calls including fallback arms. Do not remove ordinary game virtual dispatch.
[arm64_guest.h](../runtime/guest/arm64_guest.h) selects tokens for graphics
descriptors and memory reads otherwise. [graphics_descriptor.h](../runtime/guest/graphics_descriptor.h)
encodes 15 kinds. [guest_runtime.cpp](../runtime/guest/guest_runtime.cpp)
also handles tokens under __ANDROID__, independently of NFS_D3D9_BACKEND.

* 0x8DA788 device: 270 literal lines, 217 annotated PCs, including the
  store at 005A6150. Native group submission and register hooks read it too.
* 0x8DA718 game renderer: 619 lines, 324 annotated PCs across 17 units.
  This includes viewport, scene and model services. Preserve game object
  behavior. [ModelCalls](../runtime/guest/model_resources.inc) supports
  both descriptors and normal virtual methods. Trace actual receivers
  before classifying these calls as graphics ABI dependencies.

### Startup, content and frame execution

The game import table names Direct3DCreate9 and three D3DX functions.
[Guest binding](../runtime/guest/guest_modules.inc) redirects surface load,
bitmap save and effect creation to host functions. [Deferred effects](../runtime/guest/deferred_effect.inc)
still install an eight-entry guest method table. Dropping the DLL leaves
this interface. Replace callers and account for original executable import
binding, startup cache, material release and screenshot paths.

[Group submission](../runtime/guest/group_submission.inc) still reads the
device. [FIFO execution](../runtime/guest/group_execution.h) publishes
queryable final state even for state-only groups. Preserve ordering, CPU
readback, mapped writes and resource retirement while removing guest
queries. Keep [SceneConsumer](../runtime/render/scene_consumer.h) and its
CPU tests. They check packet semantics, not GPU pixels.

### Archived 22.3 observations

work/production/r223-normal.log and r223-sync.log show zero measured
dispatches in frontend and race intervals in all four cases. Normal
producer averages below use separate sampled race windows.

| Case | Sampled frames | Direct state/frame | Locks/frame | Mip targets/frame |
| --- | ---: | ---: | ---: | ---: |
| Derby | 960 | 66.1 | 12.6 | 8.0 |
| Impact | 840 | 66.7 | 12.6 | 8.0 |
| Rocket | 1200 | 95.4 | 19.8 | 9.8 |
| Stunt | 960 | 69.0 | 16.0 | 3.0 |

These counters show work outside generic dispatch. They do not measure
COM calls or prove coverage of cold startup, reset, every material or iOS.

## Proposed sequence and acceptance

1. **23.2 — Scene boundaries.** Replace 005AAC2C and 005AACBF in the
   [hook generator](../scripts/refresh_guest_hooks.py). The current
   [bridge](../runtime/guest/d3d9_bridge.cpp) returns a descriptor and
   queues no draw. Check ECX liveness, EAX status, stack, invalid-device
   paths and intervening game callbacks. Remove both slot fallbacks and
   the helper from production. Verify both PCs, object symbols and visible
   frames. A lower hook count by itself is insufficient.
2. **23.3 — Clear and Present.** Migrate 005A5804 and 005A6183 to typed
   commands. Verify reset, window loss, pause/resume, frame accounting,
   FIFO fences and presentation. Separate host lifetime and test linkage.
3. **23.4 — State producers.** Start with slots 69, 67, 57. Match the
   last observable values, block capture/apply, inherited bindings,
   explicit clears, HUD, particles and water before retiring query state.
4. **23.5 — Resources and materials.** Trace factories and final readers
   from cold startup through race unload. Replace texture, geometry,
   surface and material proxies in complete ownership chains. Check
   mip pixels, DXT reads, screenshots, restart and return to menu.
5. **23.6 — Device removal.** Once consumers are gone, retire the two
   adapter sites 005A5869 and 005A5A08, device global, import handlers,
   graphics token branch and bridge. Preserve unrelated virtual calls.
6. **23.7 — Target gates.** Build from clean inputs excluding compatibility
   objects. Check compile sources, generated calls, link map, symbols and
   libraries for each backend. Verify CPU packet tests, actual GPU images,
   both FIFO configurations and device lifecycle. Require an independent
   backend build without Metal headers or frameworks before declaring
   portability. No Android or legacy Apple build was validated here.

## 23.2 — Scene boundaries removed

The Apple lift refresh replaces the complete BeginScene and EndScene
sequences at 005AAC2C and 005AACBF, including the device loads at
005AAC20 and 005AACB7. Both a fresh lift and the 22.3 shortcut form
converge on the same result. Missing or duplicate markers fail refresh.
The named helpers, trace wrapper and FIFO acceptance of device methods
41 and 42 are gone. The inventory still recognizes the previous hook
to detect regressions.

Neither marker owns a render pass. Both return success without consulting
device state, including when there is no device. No descriptor is returned
in ECX. Begin saves ESI and EDI, retains the receiver and overwrites ECX
at 005AAC41 before its next call. Its separate slot 94 constant upload at
005AAC66 still needs a device. End keeps the game callback at 005AACB4
and returns with volatile ECX. No marker pushes a receiver or reloads
flags. The former shortcut's busy-wait counter reset goes away with it.
Clear, Present and state submission retain their own resets.

| macOS production inventory | 23.1 | 23.2 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 449 / 447 | 447 / 445 |
| Scene boundary sites | 2 | 0 |
| Device literal lines / annotated addresses | 270 / 217 | 268 / 215 |
| Mixed virtual call occurrences | 9,454 | 9,452 |
| guest_runtime → bridge references | 54 | 53 |

The two removed link edges were 0023 → fo2_scene_boundary and
guest_runtime → fo2SceneBoundary. Neither symbol appears in the rebuilt
player or direct model object. No new edges appeared. No changes to the
22.4 stress draft, which was present in the working tree during the build.

Rebuilt macOS production and passed dependency and Metal functional checks.
Python discovery ran 201 tests with one skip for missing paired RT captures.
Derby, Impact, Rocket and Stunt passed both runs below. Across 8,160
audited views there were no invalid views, declined ranges or rejection
reports. All measured race dispatch counts were zero. No iOS run.

```sh
python3 scripts/check_native_races.py --jobs 4 --audit-loops --audit-graphics player
python3 scripts/check_native_races.py --jobs 4 --small-fifo --sync-surface-locks --audit-loops --audit-graphics player
```

## 23.3 — Native clear, present and window lifetime

[Generator](../scripts/refresh_guest_hooks.py) handles fresh and previously
hooked game units. Clear at 005A5804 takes the game mask, ARGB and depth
bits directly. The saved ESI was immediately popped, so the replacement
leaves ESI and ESP alone. Present at 005A6183 saves the game receiver in
EBX, publishes the lifted registers before waiting and reloads them after.
The [frame API](../runtime/guest/frame_submission.h) returns queued,
unavailable or reset. This removes the device probe at 005A6194. A reset
continues at 005A619E into the existing recovery routine. An unavailable
window goes to the failed-frame branch. Neither queues a present. The
game clock cap on missed presentation, success-only pacing, inventory
and prior-frame arena fence remain in place.

Clear copies a native ClearRegion and any clipped rectangles into the
FIFO. The native context still comes from device creation. Ordered final
release and shutdown detach it. The bridge no longer implements device
slots 17 and 43. The remaining counters flag rejected legacy attempts.
The [production checker](../scripts/check_renderer_dependencies.py) also
rejects the retired frame helpers and old host entry points.

[Host window](../runtime/render/host_window.h) exposes one backend-owned
attachment, render size and presentation count. SDL retains window
ownership. Prepare the backend view before publishing the pointer, clear
it before destroying the view. Preserve the player defaults for CPU
decoding of legacy compressed images and a minimum of one back buffer.
Prepared native textures keep their independent format selection.

| macOS production inventory | 23.2 | 23.3 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 447 / 445 | 445 / 443 |
| Clear / Present legacy sites | 1 / 1 | 0 / 0 |
| Device literal lines / annotated addresses | 268 / 215 | 265 / 212 |
| Mixed virtual call occurrences | 9,452 | 9,449 |
| main → bridge references | 4 | 1 |
| guest_runtime → bridge references | 53 | 52 |

The three removed device references are 005A57E9, 005A6170 and 005A618C.
Frame submission still lives in the bridge translation unit alongside
the FIFO. main still calls shutdownD3D9Bridge on full teardown. Four
adapter references to bridge test functions still need separate test
linkage. Device creation, reset implementation, state and resource APIs
remain compatibility work. No iOS or Android run.

The production build, dependency check and Metal check passed. The
offscreen fixture exercises the reset and absent-window results without
advancing the queue, checks clipped clears against 256 pixels and verifies
context retirement. Python discovery ran 201 tests with one missing
paired RT capture skipped. The two race commands from 23.2 passed all
eight cases with 8,280 audited views and zero invalid views or declined
ranges. Across all complete 120-frame log intervals, including frontend,
12,240 presents and 76,888 clears had zero legacy attempts.
Separate Derby pause-menu runs passed with both `--transition restart`
and `--transition exit`. These exercise game transitions, not physical
device loss, app suspension or OS window recreation.

## 23.4.1 — Native sampler writes

[Sampler rewriting](../scripts/sampler_calls.py) runs after result folding
and before descriptor encoding. Of the 53 slot 69 sites in 23.3, 42 were
direct, seven used prepared arguments, one was an action and two were
stack setters with interleaved cache stores. Preserve those stores and
the success result. The remaining receiver-only call at 005ACAFE releases
a packed material at the same byte offset. Keep its dynamic dispatch and
remove the device probe. Nine device-load hooks disappear in total.

The lifted game now passes a slot, [property](../runtime/guest/sampler_submission.h)
and original value without loading the device or consulting a dispatch
table. Refresh checks both consumed instructions and emitted arguments.
The producer uses the existing material scope, state block and FIFO.
The bridge still maps properties to compatibility keys and supports
method 68 reads. Only the offline effects compiler builds the method 69
setter for lifted D3DX. The native entry still lives in the bridge,
increasing guest_runtime → bridge references from 52 to 53.

| macOS production inventory | 23.3 | 23.4.1 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 445 / 443 | 383 / 381 |
| Hook copies | 1,047 | 934 |
| Slot 69 hooks including the material false positive | 53 | 0 |
| Native sampler addresses / copies | 0 / 0 | 52 / 101 |
| Device literal lines / annotated addresses | 265 / 212 | 166 / 161 |
| Mixed virtual call occurrences | 9,449 | 9,351 |

The inventory now exports samplers.csv separately. A repeat descriptor
refresh left both units byte-identical. Production build, dependency
check and Metal check passed. The fixture checks all seven properties,
live and queued values, duplicate filtering, material isolation and
state block replay. Python discovery ran 204 tests with one missing
paired capture skipped. Both 23.2 race commands passed all eight cases
with 8,280 audited views and zero invalid views. Across 102 complete
120-present windows including frontend, the producer logged 101,798
native sampler submissions before filtering. No iOS or Android run.

Next, 23.4.2 covers texture stage writes. Check the receiver and arguments
at 005AF2BE separately from the 28 direct slot 67 sites.

## 23.4.2 — Native texture stage initialization

The 28 direct slot 67 calls form one uninterrupted initialization sequence
at 005A677A..005A699A. [The rewrite](../scripts/texture_stage_calls.py)
checks the zero source at 005A6366 and the original instruction digest.
The generated C makes one receiver-free fo2_reset_texture_stages() call.
The bridge publishes seven fields per stage in the original order, including
the swapped color operation and first argument order on stages two and
three. Stage zero modulates texture with diffuse for color and alpha.
Stages one through three are disabled with texture and current inputs.
No other stage fields are reset.

005AF2BE takes its receiver in ecx and pushes three arguments. Keep that
virtual call and its result, removing both the device probe and slot hook.
The raw 0024 lift also contains the one-argument FX restore at 005B10B8.
The existing material rewrite consumes it before player compilation.
Only the offline lifted D3DX build retains the slot 67 state decoder.
Method 66 reads and backend stage keys remain in compatibility code.

| macOS production inventory | 23.4.1 | 23.4.2 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 383 / 381 | 353 / 351 |
| Hook copies | 934 | 904 |
| Slot 67 hooks including the false positive | 29 | 0 |
| Device literal lines / annotated addresses | 166 / 161 | 138 / 133 |
| Mixed virtual call occurrences | 9,351 | 9,323 |
| guest_runtime → bridge references | 53 | 54 |

Both refreshed units were byte-stable. Production build, dependency check
and Metal check passed. The fixture verifies isolation during recording,
block replay and all 28 resulting values after direct submission. Python
discovery ran 207 tests with the missing paired capture skipped. The two
race commands from 23.2 passed all eight runs with 8,640 audited views,
zero invalid views and one native stage reset per session across 102
complete log intervals. No iOS or Android run.

Next, 23.4.3 covers raster state. Classify 66 slot 57 candidates before
rewriting them (25 direct, two action, 15 stack and 24 local-window stack).
The stage rewrite currently uses the raster load at 005A69A0 as its end
marker. Update the repeat-refresh check when migrating 005A69AC.

## 23.4.3 — Native raster writes

[Raster rewriting](../scripts/raster_calls.py) accounts for all 66 slot 57
addresses in the 23.4.2 player inventory. The 25 direct, two action and
20 stack setters load the game device. They now pass a
[typed property](../runtime/guest/raster_submission.h) and the original
value bits to fo2_set_raster. Keep the game cache stores, both attachment
branches, local x87 windows and success result. The stage reset accepts
the migrated depth write at 005A69AC on repeat refresh.

The other 19 calls use engine receivers and share the 0xe4 offset.
Keep their ordinary virtual dispatch, stack arguments and return values.
Removing device probes also eliminates 36 load hooks, including 16 on
non-device receivers. Seven other addresses using the same offset in
units 0018, 0019, 0020 and 0022 remain mixed virtual calls outside this
hook set. The inventory exports native writes in raster.csv.

| macOS production inventory | 23.4.2 | 23.4.3 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 353 / 351 | 251 / 249 |
| Hook copies | 904 | 802 |
| Slot 57 hooks including unrelated virtual calls | 66 | 0 |
| Native raster addresses / properties | 0 / 0 | 47 / 26 |
| Device literal lines / annotated addresses | 138 / 133 | 91 / 86 |
| Mixed virtual call occurrences | 9,323 | 9,296 |
| guest_runtime → bridge references | 54 | 55 |

The bridge maps the properties to existing backend keys. The FIFO still
handles duplicate filtering, material pass ordering and state block
recording. The player retains method 58 readback. Only the offline D3DX
build decodes method 57. The fixture explicitly binds its frame context
at device creation, matching the player, since the first setter no longer
initializes it through legacy dispatch.

Refreshing both 23.4.2 inputs matched the production lift byte for byte
on the first and second runs. The ordered MEM32 stores and branch labels
were unchanged. Production build, dependency checks and Metal checks
passed, including all 26 fields, bias payloads, duplicate filtering and
state block replay. Python discovery ran 210 tests with one missing
paired capture skipped. The two race commands from 23.2 passed eight
runs and 8,160 views with zero invalid views. Across 102 full 120-present
windows, including frontend, there were 228,242 native raster writes
before filtering. An additional Rocket run with --pass-inventory standard
checked HUD, transparency and particles across 1,223 traced race frames.
No iOS or Android run.

Next proposed step for 23.4 is to classify the four slot 65 and seven
slot 75 candidates against actual receivers before changing texture
bindings or scissor handling. Retain the query and block paths until
their remaining consumers are accounted for.

## 23.4.4 — Retire false texture and scissor setters

All four slot 65 and seven slot 75 candidates are engine virtual calls.
At 0059CEAC ecx comes from 008DA718 and the engine stores the returned
eax. At 005AF1D9 the caller passes four arguments with the receiver in
ecx. At 005AA309 the caller pushes five arguments. These calls share
offsets 0x104 and 0x12c with device methods.

[The rewrite](../scripts/engine_virtual_calls.py) restores ordinary loads,
pushes and indirect calls, including all four copies of 005AF1D9 and both
copies of 005AF672. Refresh verifies the counts and full restored sequences.
Across both units the ordered pushes, MEM32 stores and branch labels match
23.4.3. All 11 calls and 11 associated table probes account for the entire
inventory delta. No new texture or scissor producer was needed.

| macOS production inventory | 23.4.3 | 23.4.4 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 251 / 249 | 229 / 227 |
| Hook copies | 802 | 772 |
| Slot 65 / slot 75 hooks | 4 / 7 | 0 / 0 |
| Device literal lines / annotated addresses | 91 / 86 | 91 / 86 |
| Mixed virtual call occurrences | 9,296 | 9,290 |
| guest_runtime → bridge references | 55 | 55 |

The player no longer decodes either setter. Only lifted D3DX retains the
slot 65 decoder (22 generated copies). No slot 75 setter was found there.
Native material texture bindings, scissor state and snapshot support remain,
as do compatibility reads at slots 64 and 76. The FIFO fixture submits
native texture storage directly for recording, duplicate binding and unbind.

Production build, dependency checks and Metal checks passed, including 2D
and cube lifetime, compressed mip restoration and recorded draw regions.
Python discovery ran 213 tests with one missing paired capture skipped.
The two race commands from 23.2 passed all eight runs with 8,160 audited
views and zero invalid views. A separate garage run passed navigation and
paint/diffuse checks in eight windows. It recorded no glass draws.
No iOS or Android run.

Proposed 23.4.5 covers the viewport at 005A5768 (slot 47) and surface
material at 005A661A (slot 49). Verify stack-relative payload construction,
queued copies, target changes and state block replay before retiring the
player decoders.

## 23.4.5 — Native viewport and initial surface material

[The rewrite](../scripts/view_material_calls.py) verifies both stack
payloads before removing the device loads, argument pushes and dispatch.
At 005A5768 the game supplies x, y, width and height with depth range
0..1. Keep the four game cache stores, saved esi and original 20-byte
argument cleanup. At 005A661A the only game material is a fixed initial
value with white diffuse and ambient, zero specular, emissive and power.
The lifted game now calls fo2_set_viewport and fo2_reset_surface_material.

Both submissions copy typed values into the frame arena before returning.
The live viewport, recorded value and block snapshots use fo2render::Viewport.
Target zero still resets the viewport to the attachment size. Recording
a viewport changes the pending block while preserving the live value.
Methods 48 and 50 remain compatibility reads. Only the offline D3DX
build retains setter decoding for 47 and 49 (six and two lifted copies).
The FIFO entry points still reside in the bridge translation unit.

| macOS production inventory | 23.4.4 | 23.4.5 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 229 / 227 | 225 / 223 |
| Hook copies | 772 | 768 |
| Slot 47 / slot 49 hooks | 1 / 1 | 0 / 0 |
| Device literal lines / annotated addresses | 91 / 86 | 89 / 84 |
| Mixed virtual call occurrences | 9,290 | 9,290 |
| guest_runtime → bridge references | 55 | 57 |

The removed probes were 005A575F and 005A6617. Both passes over the
23.4.4 input matched the production lift byte for byte. Mutating either
payload failed refresh as expected. Production build, dependency checks
and Metal checks passed, including queued payload lifetime, target reset,
capture and replay. Python discovery ran 216 tests with one missing
paired capture skipped. The two race commands from 23.2 passed all eight
runs with 8,160 audited views and zero invalid views. Across 101 complete
120-present intervals including frontend, the logs recorded 81,242
viewport writes and eight initial material submissions. No iOS or Android run.

Proposed 23.4.6 covers transform submission. Classify the ten slot 44
addresses (eleven copies) and check the remaining uses of multiply and
readback before changing the matrix path.

## 23.4.6 — Native matrix submission

Seven addresses (eight generated copies) now submit owned matrix payloads
through fo2_set_transform and the render FIFO. The bridge still maps the
five native slots to backend keys. The inventory lists them in matrices.csv.

- 005A5F56, 005A5F6B, 005A5F80 and 005A5F95 submit world, view, texture 0
  and texture 1 in order. Removing a push moves the same stack local from
  esp+0x20 to esp+0x1C.
- Both copies of 005A7362 submit projection. 005AB470 submits a temporary
  stack projection and 005AB4B3 restores projection after the dirty flag.
- 0059252D, 005964ED and 0059964C are engine virtual calls. Preserve those
  calls and remove only the device instrumentation.

Slot 44 decoding remains only for the offline FO2_D3DX_LIFTED build.
Neither lift called slot 46. Remove its decoder and retain the typed
MultiplyTransform command with current * supplied order. Slot 45 remains
available for compatibility readback.

| macOS production inventory | 23.4.5 | 23.4.6 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 225 / 223 | 210 / 208 |
| Hook copies | 768 | 752 |
| Slot 44 hooks / copies | 10 / 11 | 0 / 0 |
| Native matrix addresses / copies | 0 / 0 | 7 / 8 |
| Device literal lines / annotated addresses | 89 / 84 | 81 / 77 |
| Mixed virtual call occurrences | 9,290 | 9,284 |
| guest_runtime → bridge references | 57 | 58 |

Two refresh passes matched production. Mutations at 005A5F3F and 005AB469
were rejected. A separate local C comparison matched all eight ordered
slot and payload pairs across 256 inputs, including stack and flag checks.
The macOS production build, dependency checks and Metal checks passed,
including unaligned input, queued lifetime, recording, readback and
noncommutative multiplication. Python discovery ran 218 tests with one
missing paired capture skipped. Both 23.2 race commands passed all eight
runs with 8,160 audited views and zero invalid views. Logs reported 152,791
matrix writes across 102 complete 120-present intervals including frontend.
No iOS or Android run.

An additional Stunt run with --audit-graphics registers --audit-loops
stopped at the first scene group. FO2_EFFECT_EVAL=verify selects mode 2,
submitNativeGroup accepts only mode 1 and native-only scene sorting has
no fallback. These conditions already exist at a3ab176. This run does
not verify Stunt registers. No verification checks were disabled.

Proposed 23.4.7 should first make register verification work with native
groups and rerun Stunt. Then classify shader constant writes at slots
94 and 109 before migrating them.

## 23.4.7 — Register verification and constant inventory

Native groups and standalone draws accept verify mode. They compare
pre-submit rows against a scalar reference built from guest globals.
The comparison covers affine rounding, matrix order, unchanged lighting
and tint rows, pixel bytes and pixel selection. A mismatch stops submission.
Only lifted writers arm a probe and return to the original instructions.
Those comparisons still cover the actual setters and return registers.
The race checker requires compact groups in both modes and accounts for
verified and groupChecked separately. Group checks cannot cover Stunt.

The macOS production host rebuild, dependency audit and Metal checks passed.
All four cases passed with --audit-loops --audit-graphics registers, with
player, and with player --small-fifo --sync-surface-locks. These 12 runs
covered 12,240 audited views with zero invalid views. Complete register
intervals in the four verification runs, including frontend, reported:

| Producer | Lifted comparisons | Native group comparisons |
| --- | ---: | ---: |
| Transform, vector and Stunt | 266,720 | 1,126,484 |
| Material updates | 6,255 | 409,567 |

The lifted total includes 1,069 Stunt writes. No rejection or mismatch.
The additional standalone Stunt verification also passed. C++ tests
mutate individual rows, register destinations and lighting payloads.
No iOS or Android run.

### Constant calls before migration

The new constants.csv records the call instruction and original stack
operands for each VS/PS float write. For direct hooks it reads the fallback
once. The operands are expressions at push time. Check the producer and
stack offsets before replacing any pushes.

| Slot | Stack | Stack LW | Direct | Args | Action | Unhooked | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 94 VS | 9 | 2 | 3 | 1 | 0 | 1 | 16 |
| 109 PS | 3 | 7 | 3 | 0 | 1 | 0 | 14 |

- 004CDA62 is the extra VS80–83 Stunt comparison/fallback. It is absent
  from hooks.csv. Normal player runs skip this indirect call.
- 005A6ED5 writes VS0–9. 005ABA5B and 005ACED2 write VS22. The material
  pair 005B13A3 / 005B13BA writes optional PS2 before VS16–22.
  Preserve these reference producers during migration.
- 005AB26C / 005AB283 / 005AB29F form the palette sequence starting
  at VS32, VS33 and VS37. The last count depends on the mesh.
- 005AB445 / 005AB45C split VS0–7 into two blocks. The first call
  interleaves pushes, stack reads and x87 stores.
- Remaining VS writers target 14, 15, 32 and 64–66. Remaining PS
  writers submit one row each in PS0–6.

No setter was removed here. Production remains at 210 hooks, 208 addresses,
752 copies and 81 device literal lines. Proposed 23.4.8 introduces typed
float constant submission for fixed ranges outside the reference writers.
Check unaligned payload lifetime, range bounds and recording before moving
the variable palette and the verification paths.

## 23.4.8 — Fixed float constant submission

The lift now sends 9 vertex and 13 pixel writes through
`fo2_set_float_constants(stage, first, rows, data)`. The native caller
needs no device, table, method number or descriptor. The bridge validates
nonempty ranges against 256 vertex or 32 pixel rows before copying.
The existing queue handles duplicate filtering, arena ownership, material
ordering and state block recording. The native endpoint still lives in
d3d9_bridge.cpp. This stage does not remove that build dependency.

[The generator](../scripts/constant_calls.py) verifies the original and
cached blocks. It retains saved registers and rebases local accesses only
after the corresponding argument push. At 005AB445 this includes x87
stores. At 005B10DF the source is EAX before the success result clears it.
The inventory reports native and remaining writes in constants.csv.

| macOS production inventory | 23.4.7 | 23.4.8 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 210 / 208 | 171 / 169 |
| Hook copies | 752 | 713 |
| Legacy VS / PS writes including Stunt | 16 / 14 | 7 / 1 |
| Native VS / PS writes | 0 / 0 | 9 / 13 |
| Device literal lines / annotated addresses | 81 / 77 | 59 / 55 |
| Mixed virtual call occurrences | 9,284 | 9,279 |
| lift → guest_runtime references | 397 | 399 |
| guest_runtime → bridge references | 58 | 59 |

The 39 removed hooks comprise 22 setters and 17 device loads. Two
refreshes of each previous lift matched the final generated files.
Changes at 005AB3D2 and 005AD0EF correctly failed refresh. A local C
comparison across 256 inputs per site matched all 5,632 submissions,
including source addresses, ranges, bytes, stack locals and stack pointer.

The production build, dependency audit and Metal checks passed. The
Metal fixture covers unaligned sources overwritten before consumption,
the last two rows of both banks, invalid and overflowing ranges, recording
and replay with consumer readback. All 12 race runs from 23.4.7 passed
with 12,240 audited views and zero invalid views. Both player modes
reported zero indirect graphics dispatches. The register audit retained
1,070 Stunt comparisons in complete intervals. After these runs only
generated instruction comments changed in the lift. The rebuilt player
passed the Metal checks again. No iOS or Android run.

Proposed 23.4.9 covers the driver palette as one sequence at 005AB26C,
005AB283 and 005AB29F. Check the variable row count before multiplication
and preserve the existing palette layout and guest-visible copies.
Keep the five reference writers available for comparison until their
diagnostic path is separate from the production build.

## 23.4.9–23.4.15 — Close the game state producers

Scope is the shared lift after the production model and material passes.
The bridge, the offline effects compiler and compatibility checks have
different lifetimes. The build still requires the bridge. The new
[state pass](../scripts/state_calls.py) runs after the earlier guarded
rewrites and checks both original and cached producer regions.

### 23.4.9 — Driver palette

Validate the count at 005AB15C before the transpose loop can write to
shared scratch. Recheck before multiplying by four. VS32 receives the
scale at esp+0x30, VS33–36 the clip matrix at esp+0x40 and VS37 onward
the transposed bones at 008E9D90. Zero bones retains the first five rows
and omits the empty write. The maximum is 54 complete matrices. Tests
cover 0, 1, 2, 54, 55 and counts that would overflow a 32-bit shift.

### 23.4.10 — Reference register producers

All 30 addresses now submit native rows. The five reference writers keep
their guest calculations, stack locals and visible stores. Verification
observes the native call before FIFO filtering. It compares stage, order,
address, range, data, return values and applicable stack positions.
Scratch registers formerly holding method tables are zero on both paths.
No reference writer needs a device descriptor. The runtime verify option
remains usable in the player. It compares the original calculations through
the native endpoint and no longer dispatches a legacy setter.

### 23.4.11 — Vertex declaration

005A62ED, 005AD42F and 005B142C use the typed declaration binding,
including explicit unbind. The object table still resolves the declaration
until resource ownership moves in 23.5. Metal checks cover fixed layout
invalidation, redundant binds, readback and wrapper retirement.

### 23.4.12 — Color and depth attachments

005AAD40 and 005AADB0 save and restore retained views without publishing
temporary guest interfaces. 005AAE60 binds a texture mip or cube face
directly. Keep the existing depth attachment when requested without an
override, explicitly clear it when disabled and preserve viewport reset.
The producer no longer falls back to transient surface calls. Invalid
attachments fail at the native boundary. FO2_ASYNC_TARGETS still controls
the remaining compatibility surface operations. 005A6061 uses six lighting
arguments and the engine receiver in ESI. It remains a game virtual call.

### 23.4.13 — State blocks and unrelated receivers

None of the 25 production STATE sites was a game state block operation.
Three device slot 5 calls request managed eviction, already a successful
no-op on this backend. Restore the other 22 original virtual or setup
calls with their full arguments. The model reference also contains a
0058E236 suffix excluded from production. The model constructor digest
changed only for the restored calls at 0058E236 and 0058E321.

Block submission now consumes BlockAction and StateScope. Only the
compatibility decoder deals with method numbers, output addresses and
error codes. Capture/apply retains viewport mirrors and invalidates
inherited state. The Metal fixture exercises recording and replay.
The compatibility block handle table and fo2_submit_state still exist
for non-game consumers and checks.

### 23.4.14 — State reads

Value reads now use StateRead with the producer shadow, material overrides
and ordered backend reads. Keep the compatibility decoder and resource
publication for live identity and reference consumers. In particular,
005A9C3F and 005AA3E0 get surfaces for the copy paths at 005A9CC6 and
005AA46D. Migrate each read, transfer and release together in 23.5.

### 23.4.15 — Production checks

| macOS production inventory | 23.4.8 | 23.4.15 |
| --- | ---: | ---: |
| Hook sites / unique instruction addresses | 171 / 169 | 115 / 115 |
| Hook copies | 713 | 591 |
| Device literal lines / annotated addresses | 59 / 55 | 36 / 34 |
| Native VS / PS writes | 9 / 13 | 16 / 14 |
| Legacy VS / PS writes | 7 / 1 | 0 / 0 |
| Mixed virtual call occurrences | 9,279 | 9,313 |
| lift → guest_runtime references | 399 | 395 |
| guest_runtime → bridge references | 59 | 56 |

The production lift contains zero DEVICE or STATE hooks. Restoring
ordinary virtual calls raises the mixed count. The intermediate 0024
still contains the 005B10B8 effect restore until the material pass.
Production disables the slot decoders for 37, 39, 87, 94 and 109.
The dependency check rejects the old device submission, descriptor load
and target helpers in the player. Both inventory runs matched. Refreshing
the three saved 23.4.8 units twice reproduced the production inputs.

Production and developer macOS builds passed. Metal checks passed with
default settings and FO2_ASYNC_TARGETS=0. Python ran 227 tests with one
missing raw/prepared capture pair skipped. Four scenarios in each of
registers, player and player with small FIFO and synchronous surface locks
covered 4,080 + 4,080 + 4,200 audited views, zero invalid views and zero
indirect graphics dispatches. Complete register intervals include 1,069
Stunt comparisons. Garage passed with 1,688 frontend frames. The separate
developer Derby water audit passed with 960 RT frames and four samples.
Visual spot checks of the four player scenarios show vehicles, environment,
effects and HUD. Different race timing and vehicle positions preclude a
pixel parity claim. No iOS or Android run.

### 23.5.1 — Resource ownership inventory

The [ownership audit](resource-ownership-23.md) and [site ledger](resource-ownership-23.csv)
cover 115 sites and 591 generated copies. The inventory reproduced 23.4.15.
Production Derby exit and restart passed. A separate cold-surface Derby
exit observed 47 sites and no surface hooks. Twelve release sites have
tentative owners and four still need receiver identification.

### 23.5.2 — Temporary color copies

[Color copy lifting](../scripts/color_copy_calls.py) replaces both complete
ranges in the [23.5.1 snapshot](resource-ownership-23.md) after state lifting.
The input digest covers acquisition, description, rectangle construction,
level lookup, transfer and both releases. A second refresh of the saved
23.5.1 unit reproduced the production input.

[copyColorToMip](../runtime/guest/d3d9_render_thread.inc) takes the current
color view or performs an ordered attachment read when the mirror is unknown
or asynchronous targets are disabled. The destination is still resolved
from a texture handle. The FIFO holds both views through frame arena pins.
The blit uses the full source and the requested top-left destination extent
with point sampling. No temporary guest surface is published. Missing views
take the acquisition error exit. Rejected transfers leave pixels unchanged
and continue as in the original callers, which ignored the transfer result.

| Player inventory | 23.5.1 | 23.5.2 |
|---|---:|---:|
| Unique hooks / copies | 115 / 591 | 107 / 583 |
| Surface / release sites | 21 / 28 | 17 / 24 |
| Device literal lines / addresses | 36 / 34 | 32 / 30 |

The four indirect lookups at 005A9C59, 005A9C9E, 005AA3FA and 005AA445
also disappeared. The ledger remains a historical baseline.

macOS production built. Metal checks passed with default settings and
FO2_ASYNC_TARGETS=0, including 8x8 to 4x4 pixel readback, alias and invalid
extent rejection, immediate release and pin cleanup. The Python suite had
one skipped capture test. Two modules initially missing Capstone passed
on rerun with work/venv/lib/python3.14/site-packages on PYTHONPATH.
[Branch tests](../tests/test_color_copy_calls.py) cover both owners,
stack and failure exits. Standard player Derby exit and restart passed
with 627 and 1072 race frames respectively and zero indirect dispatches.

**Diagnostic limitation.** Setting FO2_SCENE_DIRECT_POST=0 in the Derby case
settings forces the guest post path. The old graphics-sites player recorded
both copy chains and 12 indirect calls per race frame (1085 frames).
The new production exit run recorded two transfers per frame and eight
indirect calls per frame (627 frames), all device slot 81. Both runs failed
strict draws, material bindings and zero indirect dispatches. The old trace
identifies 005AD582 declining DrawPrimitive. Both logs show unknown post
programs. Preserve these checks and track this separately with geometry
and material migration. No full-frame parity claim or mobile run.

### 23.5.3 — Texture and mip ownership

[Image lifting](../scripts/texture_calls.py) runs after state and color
rewrites. It verifies the complete replaced ranges, including the two
loader layouts and the cube face argument. Regenerating both saved
23.5.2 units twice produced byte-identical player inputs.

The 2D and cube factories now publish opaque 32-bit keys. The guest
allocation keeps the engine field size and carries a zero word. These
keys have a registry serial but no method descriptor or descriptor
generation. Legacy publication remains available to other callers.
The [image calls](../runtime/guest/frame_submission.h) resolve levels,
extents, map, unmap, copy and release through native storage. Final
retirement waits for child views and transfers storage to the FIFO when
possible. Ordered retirement handles outstanding guest mappings.

[The bridge](../runtime/guest/d3d9_bridge.cpp) still interprets guest format,
usage, pool, status and rectangle conventions. The Apple packed conversion
uses the parent key, face and level directly when eligible. Aliased views
and reference verification can still publish a temporary owned surface.
Other platforms retain the conversion import. These changes do not
remove the compatibility backend from a target build.

| Player inventory | 23.5.2 | 23.5.3 |
|---|---:|---:|
| Hook addresses / generated copies | 107 / 583 | 69 / 94 |
| Surface / release sites | 17 / 24 | 3 / 14 |
| Device literal lines / addresses | 32 / 30 | 28 / 26 |

The 38 removed sites comprise 14 surface calls, 13 stack resource calls,
one tail unlock and ten releases. No new hook address appeared. Plain
surface creation, lock and unlock remain at 005AAF6D, 005AEA39 and
005AEA96. Track their release at 005AB080 and screenshot readback
independently of the texture loaders.

Production macOS and Metal checks passed with normal and synchronous
texture creation and mapping (NFSU2_ASYNC_TEXTURES=0 and NFSU2_ASYNC_TEX=0).
The fixture covers opaque 2D and cube keys, invalid faces and levels,
double map/unmap, DXT1 byte readback and parent retirement after the last
alias. The memory check drained 128 DXT uploads and exercised 2592 cube
face/mip uploads. Python ran 231 tests, including the [lifted argument
checks](../tests/test_texture_calls.py), with one missing raw/prepared
capture pair skipped.

Player Derby cold-cache exit and small-FIFO restart with synchronous
surface locks passed with zero indirect graphics dispatches. Frame
captures showed the vehicles, arena and HUD before and after restart
and the menu on exit. These are spot checks. No mobile build, pixel
parity comparison or new claim about forced guest post processing.

### 23.5.4 — Geometry ownership

The [geometry pass](../scripts/geometry_calls.py) replaces six factories,
four maps, two unmaps, five binds, three draws and six releases. Vertex
wrappers hold the key at +24h (size at +34h) and 16-bit index wrappers
at +1Ch (size at +2Ch). The vertex releases are 005ABD0C, 005ABD99 and
005B0E72. The index releases are 005ABD54, 005ABDE0 and 005B0C12.
Final release clears the matching engine binding cache before key reuse.

The player stores opaque 32-bit keys without method tables. Mapping
shares the dynamic mirror and static upload paths with the compatibility
backend. FIFO retirement keeps buffers alive through queued reads.
When material submission declines a range, the bound draw uses the
current state directly and remains subject to strict material checks.
Guest flags and status conventions and the compatibility backend remain.

| Player inventory | 23.5.3 | 23.5.4 |
|---|---:|---:|
| Hook addresses / generated copies | 69 / 94 | 43 / 68 |
| Device literal lines / addresses | 28 / 26 | 14 / 12 |

Across 41 units, exactly the 26 sites above disappeared. Remaining hooks
cover 30 setup calls, eight resource references, three surface calls and
two adapter opens. Two refreshes reproduced the same recomp_0024.c.

Production macOS, Metal checks with default settings and
NFSU2_ASYNC_BUFFERS=0, and the Metal memory check passed. The geometry
fixture exercises opaque keys, DISCARD, rebinding and FIFO retirement.
Python ran 233 tests including [geometry argument and drift
checks](../tests/test_geometry_calls.py). One capture comparison was
skipped for lack of paired inputs.

Player Derby exit (627 race frames) and small-FIFO restart with synchronous
surface locks (1075 race frames) passed with zero indirect graphics
dispatches and zero rejection reports. Captures showed cars, arena and
HUD on both sides of restart. No mobile build or pixel parity comparison.

Forcing FO2_SCENE_DIRECT_POST=0 exercised 005AD582. Indirect dispatches
fell from eight per race frame to zero over 627 race frames. This diagnostic
still failed strict draws and material bindings (48 rejection reports,
rawLocal=8.0). Unknown stride-24 post programs include 10ded902ac423d66
and 0342a50a518a255d. Keep both checks enabled for the materials work.

### 23.5.5 — Plain surfaces and readback

The [readback pass](../scripts/readback_calls.py) replaces both branches
of 005AAF30. Save the full frame or the window crop directly from a FIFO
snapshot sized from the back buffer. Staging storage is scoped to the
capture and never enters the guest registry. This removes the display
query, factory 005AAF6D, front buffer call, both save imports at the
call sites and both releases (005AB080 and the uncounted 005AB05A).
The compatibility import handler remains for other consumers.

005AEA39 and 005AEA96 now map and unmap the wrapper's +50h surface
directly. Plain pixels stay ordered. Eligible texture children retain
their guest shadow until invalidation or the periodic sweep.

| Player inventory | 23.5.4 | 23.5.5 |
|---|---:|---:|
| Hook addresses / generated copies | 43 / 68 | 39 / 64 |
| Surface / release sites | 3 / 8 | 0 / 7 |
| Device literal lines / addresses | 14 / 12 | 11 / 9 |

The 41 units retain 30 setup, seven reference and two adapter sites.
No new hook address appeared. Two refreshes from the prior units reproduced
both generated files byte for byte. Hook counts exclude raw virtual calls.

Four previously ambiguous releases have distinct receivers. Keep them
with their factories until those lifetimes migrate.

| Release | Receiver and origin |
|---|---|
| 005AC4BF | Effect at esp+10h from 005AC497 (D3DXCreateEffect), rejected by the subsequent check |
| 005AC501 | Optional diagnostics buffer at esp+3Ch from the same call |
| 005ACE0A | Vertex declaration at +84h created at 005ACDD5 |
| 005ACE17 | Owned effect at +54h passed from 005AC638 through 005B1740 and stored at 005ACC3C |

Production macOS and Metal passed with default and synchronous surface
locks. Checks cover full BMP bytes against the previous backend readback,
crop pixels, invalid bounds, standalone writes and reads, duplicate maps,
retirement and shadow cleanup. Metal memory checks passed. Python ran
235 tests including [crop and stack checks](../tests/test_readback_calls.py)
with one missing capture pair skipped. Derby exit (628 race frames) and
small-FIFO restart with synchronous surface locks (1083 race frames) had
zero indirect graphics dispatches and zero rejection reports. Spot checks
showed the menu on exit and the arena, vehicle and HUD after restart.
No in-game screenshot key test, mobile run or full pixel parity comparison.

### 23.5.6 — Depth surfaces

The [depth pass](../scripts/depth_calls.py) replaces six adapter probes
(005ADCAC through 005ADD71) and the device factory at 005ADD9D.
005AEDAC recreates from the wrapper and 005AFC54 passes the initial
dimensions. Both still use the original status branch and accounting.
[Format selection](../runtime/guest/depth_choice.h) tries wrapper tags
80, 73, 71, 77, 75, 79 in order. Modes 6 and 0x12 skip the first two.
Metal accepts 80, 71, 77 and 75 through the same predicate as the
compatibility adapter. These tags describe guest requests and do not
specify the physical GPU format.

The +54h field records the selected tag. The +50h field holds an opaque
surface key without a method table. 005AAEC5 binds its storage and
005AAED6 clears it. Type 1 takes the release branch at 005AD854. The
registry drops the key immediately, while queued work and the current
attachment retain storage through the last reader.

| Player inventory | 23.5.5 | 23.5.6 |
|---|---:|---:|
| Hook addresses / generated copies | 39 / 64 | 39 / 64 |
| Direct virtual candidates outside hooks | 10 | 3 |
| Adapter literal lines / addresses | 59 / 39 | 53 / 33 |
| Device literal lines / addresses | 11 / 9 | 10 / 8 |

The [inventory](../scripts/fo2_abi_inventory.py) now includes 8DA784 and
writes direct_virtuals.csv. The new scan follows literal receiver loads,
table reads and final pushes within a linear call window. Aliases, tail
calls and arbitrary control flow are outside its coverage. Recounting
the prior production sources found exactly the seven removed calls plus
005A622F (reset), 005A62AD (stream unbind) and 005A62D0 (index unbind).
All hook addresses, slots and copy counts matched across 41 units.
Two refreshes from the prior lift reproduced recomp_0024.c byte for byte.

Production macOS and Metal passed with defaults and with both
NFSU2_ASYNC_BUFFERS=0 and FO2_ASYNC_TARGETS=0. The fixture checks
invalid extents, both preferred tags, descriptor-free keys, release
before consumption, and storage expiry after unbinding. Metal memory
checks passed. Derby exit (627 race frames) and small-FIFO restart with
synchronous surface locks (1075 race frames) had zero indirect graphics
dispatches and zero rejection reports. Spot checks showed the menu on
exit and the arena, vehicles and HUD after restart. No mobile build or
pixel parity comparison.

Python ran 238 tests including [fallback order, wrapper arguments,
drift and receiver detection](../tests/test_depth_calls.py). One raw
and prepared capture comparison was skipped for missing inputs.

### 23.5.7 — Geometry unbinding

The [geometry pass](../scripts/geometry_calls.py) replaces 005A62AD and
005A62D0 together after the engine cleanup at 005A6282. With no active
context the function still exits before changing the caches. Otherwise
fo2_unbind_geometry submits null stream zero (zero offset and stride)
and null indices in that order. Other streams are untouched. A final
release can clear the guest key while the bound storage is still live.
Use producer binding identity to suppress redundant writes even when
the same guest address has been issued again.

Clear 8DA7AC, 8DA7B0 and 8DA7C0 before the existing declaration reset
at 005A62ED. Keep the final cache cleanup and resource teardown before
the device reset at 005A622F. No reset or recreation logic was lifted.

| Player inventory | 23.5.6 | 23.5.7 |
|---|---:|---:|
| Hook addresses / generated copies | 39 / 64 | 39 / 64 |
| Direct virtual candidates outside hooks | 3 | 1 |
| Device literal lines / addresses | 10 / 8 | 8 / 6 |

The direct receiver scan now reports only 005A622F within its coverage.
The removed device loads are 005A6287 and 005A62B3. Hook addresses,
slots and copy counts matched across all 41 units. Two refreshes from
the previous lift reproduced recomp_0023.c byte for byte.

Production macOS and Metal passed with default settings and with
NFSU2_ASYNC_BUFFERS=0. The fixture reissued both keys, checked the
replacement storage, repeated unbind and released all owners after
FIFO consumption. The memory check passed. Python ran 240 tests including
[cache, missing context and drift checks](../tests/test_geometry_calls.py).
One comparison lacked paired captures. A separate local harness ran
the two generated functions 005A6210 and 005A6280 with stubbed callees
for 32 combinations of cache state and reset success or failure.

Derby restart with a small FIFO and synchronous surface locks (1068
race frames) and exit (628 race frames) reported zero indirect graphics
dispatches and zero rejection reports. Captures showed the arena, cars
and HUD after restart and the menu on exit. No real device loss was
forced. Mobile builds and pixel parity remain unverified.

### 23.5.8 — Vertex declaration ownership

The [declaration pass](../scripts/declaration_calls.py) replaces the
factory at 005ACDD5 and release at 005ACE0A. The wrapper keeps an opaque
key at +84h and the original metadata at +88h. Creation copies up to 64
elements plus the terminator, including unaligned guest input. The
backend still decodes guest elements into VertexLayout. The player
requires no device receiver or method table for these two operations.
The effect at +54h and its release at 005ACE17 remain independent.

005AD42F, 005B142C, grouped materials and reset at 005A62ED now forward
declaration writes even when the numeric key matches the engine cache.
The producer compares retained storage and bypasses filtering during
recording. Replay invalidates its mirror. Final release clears matching
8DA7B8 and 8DA7BC entries while retaining storage for queued readers,
live state and recorded snapshots. Reset submits the null layout after
stream zero and indices even if the cached declaration key is zero.

| Player inventory | 23.5.7 | 23.5.8 |
|---|---:|---:|
| Hook addresses / generated copies | 39 / 64 | 37 / 62 |
| Setup / reference sites | 30 / 7 | 29 / 6 |
| Direct virtual candidates outside hooks | 1 | 1 |
| Device literal lines / addresses | 8 / 6 | 7 / 5 |

Only the two declaration hooks and device load 005ACDCB disappeared.
The direct receiver scan still reports reset at 005A622F. Two refreshes
of both previous units reproduced the production inputs byte for byte.

Production macOS and Metal passed with defaults and with FO2_FIFO_BASELINE=1
and NFSU2_ASYNC_BUFFERS=0 together. The fixture records an already-bound
layout, retires the key before consumption, reuses it with different
elements and verifies both layouts by readback across replay and reset.
Metal memory checks passed. The local generated reset harness passed 32
cache and status combinations with stubbed device calls.

Python ran 242 tests including [wrapper and cache checks](../tests/test_declaration_calls.py).
One comparison lacked paired captures. Derby small-FIFO restart with
synchronous surface locks (1086 race frames) and exit (628 race frames)
had zero indirect graphics dispatches and zero rejection reports. Spot
checks showed the arena, vehicles and HUD after restart and the menu on
exit. No real device loss, mobile run or pixel parity comparison.

### 23.5.9 — Prepared materials and effect ownership

The Apple [material pass](../scripts/material_calls.py) replaces all three
005AC497 calls with direct FMT1 lookup. The Apple variant is built from
the shared lift. The original executable import name and unused thunk
remain in the input, with no callable effect factory installed for the
player. The offline compiler retains D3DXCreateEffectCompiler. The
production build prepared 45 materials from 71 candidates.

The old table implemented eight methods. The loader used F4, E8 and 14
for single-pass technique selection, 24 for seven parameter queries and
CC for the stream format. Device loss and restoration used 114 and 118.
Offset 8 released the owner. The [registry](../runtime/guest/deferred_effect.inc)
now owns the programs, textures and bindings. The wrapper's +54h key
has no method table. The guest borrows the stream name for the existing
layout search. The mask and parameter fields come from the validated
four-bit record. The three calls gated by unsupported bits 4 through 6
at 005AD3BF, 005AD3E0 and 005AD3FA are absent from this variant.

A validated record already selects one technique. No intermediate
technique reference at 005AC4BF or compiler diagnostics at 005AC501
are produced, including the fourth cleanup suffix. Source storage is
freed before wrapper selection. Failed wrapper allocation releases the
key and skips list insertion. 005ACAFE drops live bindings, capture
recreates them lazily after reset, and 005ACE17 destroys the owner.
The three capture sites, texture assignment, bind and restore continue
to use [packed programs](../runtime/guest/packed_material.inc). They
resolve the current rendering context without a per-material device key.

| Player inventory | 23.5.8 | 23.5.9 |
|---|---:|---:|
| Hook addresses / generated copies | 37 / 62 | 34 / 54 |
| Setup / reference sites | 29 / 6 | 29 / 3 |
| Direct virtual candidates outside hooks | 1 | 1 |
| Device literal lines / addresses | 7 / 5 | 4 / 4 |

All three removed hooks were references. The device load at 005AC47C
disappeared in all three copies. The compiled material unit no longer
references sub_005FFA92. The 34 remaining hooks comprise 29 setup,
three adapter/device references and two adapter opens. The raw receiver
scan still finds 005A622F within its coverage.

Production macOS, Metal and memory checks passed. Python ran 243 tests
with one missing capture pair skipped. All five material tests passed
on a subsequent run including the added [failure cleanup fixture](../tests/test_material_lifetime.py).
Derby small-FIFO restart with synchronous surface locks (1084 race frames),
exit (628) and verified cold-surface exit with Box4 verification (627)
had zero indirect graphics dispatches and zero rejection reports. Spot
checks showed the arena, vehicles and HUD after restart and menu on exit.
No mobile build, real device loss or pixel parity comparison.

### 23.5.10 — Original post sequence on native materials

Derby submitted 13 strips per sampled race frame through 005AD582.
Five compact draws lacked scene programs. Eight wider draws fell back
to device submission because the scene routes rejected stride 48.
The two initial pixel signatures 10ded902ac423d66 and 0342a50a518a255d
correspond to luminance in alpha and signed LUT remapping.

The [source mapping](../runtime/guest/material_layout.h) and the validated
Box4 technique identify the post materials. These wrappers sit outside
the scene slot table. Submission checks the current wrapper against the
key selected by the last bind and cleared by restore. The producer
admits 48-byte strips only for the corresponding post programs.
The [selector](../runtime/render/material_selector.h) validates the
projected declaration and stride. The threshold pass declares four
coordinate sets but reads only UV0 from a 24-byte stream. Pixel hashes
are used for inventory comparison. Strict selection requires a typed
material. Existing texture, alias, range and local binding checks apply.

The [Metal passes](../runtime/d3d9_metal/projected_post.h) use the
submitted strips, including the 22-triangle blur strips, viewport,
half-pixel convention, samplers and raster state. Pixel rows 3–5 now
carry the scale or cutoff, gain and luminance weights. The default HDR
gate is unchanged. Forcing the guest sequence can add color grading
and bloom over the native resolve, so the two modes can look different.

Reproduce with `python3 -B scripts/check_native_races.py --case derby --guest-post --transition exit --audit-graphics player`.
The harness checks that seven distinct programs ran on both stream
widths. Each run below had zero indirect graphics dispatches, zero
strict rejection reports, matching local starts and ends, zero
program mismatches and zero rawLocal (previously 8.0 with 48 reports).

| macOS Derby run | Race frames | Strict windows |
|---|---:|---:|
| Guest post, player exit | 627 | 5 |
| Guest post, verified cold-surface exit | 628 | 5 |
| Default post, small FIFO and synchronous surface locks, restart | 1069 | 8 |

Production build, Metal and memory checks passed. RGBA readback covers
all eight programs, including highpass4 absent from the Derby trace.
The Python suite ran 244 tests with one missing capture pair skipped.
Frame checks showed the arena, vehicles and HUD, the menu on exit,
and the race after restart. No full-frame pixel parity or mobile run.

### 23.6.1 — Device lifetime audit

Audited the macOS production lift and host sources. No player code changed.
Reproduce after a production build with
`python3 -B scripts/fo2_abi_inventory.py --out work/abi-inventory/23.6.1`.
The [scanner](../scripts/fo2_abi_inventory.py) now recognizes unsigned
address arguments and a receiver push followed by simple field stores.
The [fixtures](../tests/test_device_inventory.py) also cover register
clobbers, stack writes and hook fallbacks. Historical counts above used
the narrower scan. Both newly counted sites already existed in 23.5.10.

| Source | Findings |
|---|---|
| hooks.csv | 41 units, 34 addresses, 54 copies. Setup 29/49, reference release 3/3, adapter open 2/2 |
| device_lifetime.csv, adapter 8DA784 | 49 loads and 4 stores in the lift, 33 distinct PCs |
| device_lifetime.csv, device 8DA788 | 3 loads, 1 store and 1 address argument in the lift, plus 2 runtime reads |
| direct_virtuals.csv | Adapter 005A5B47 slot 8 and device 005A622F slot 16 outside hook fallbacks |
| device.csv, engine renderer 8DA718 | 619 lines, 324 PCs. Includes ordinary engine operations |

These are static candidates. The scanner follows literal hexadecimal
addresses and a local register window. It does not prove reachability
or identify all aliases. The hook, link, constant, matrix, raster and
sampler CSVs matched the 23.5.10 outputs byte for byte.

#### Probe, configuration and creation

* 005A5860 opens a probe at 005A5869, publishes 8DA784, queries count
  and caps, releases at 005A5975 and clears the global at 005A5979.
  005A59D0 reuses an existing adapter or opens at 005A5A08 and stores
  at 005A5A0F. Both fast paths retain an import fallback through
  005FFA80 and Direct3DCreate9. [openGuestAdapter](../runtime/guest/d3d9_bridge.cpp)
  starts the render queue and wraps the adapter. Renderer::open waits
  until device creation.
* The conditional path testing bit 0x04 of the byte at EBP+0x28
  (005A5A59, 005A5A81, 005A5B01) loads 8DA784 at 005A5B2B.
  Two field stores follow the receiver push. 005A5B47 calls
  GetAdapterDisplayMode with receiver, adapter index and an output record.
  adapterSetup implements slot 8, but [setupWords](../runtime/guest/state_update.h)
  omits (1,8). If reached through finishGuestGraphics the call risks
  the unsupported-call exception. The earlier Derby run does not
  establish coverage of this branch. Preserve the two stores, 12-byte
  cleanup and mode output when replacing it.
* Of 29 setup PCs, 27 are adapter queries. Format checks account for
  18 (005A6320, 005A6BC0, 005AEAC0 and 005B08F0). The remaining nine
  cover count, identifier, mode count, mode enumeration, type,
  multisampling and three caps calls. 005B06F7 and 005B0785 each have
  11 copies. The other two setup PCs create the device and read its
  texture budget. Slot 4 has different meanings on the two receivers.
* 005A5F0B calls 005A6A50. The adapter slot 16 at 005A6B95 consumes
  seven words including presentation parameters at 8DA410 and the
  output address pushed as 0x008DA788u at 005A6B7D. fo2SubmitSetup
  synchronously orders creation after earlier FIFO commands. The
  [Metal device](../runtime/compat/metal_adapter.cpp) owns the renderer,
  initializes attachments and retains the adapter. On success
  rememberDevice caches the handle, native object, command context,
  descriptor, serial and retirement epoch. A serial change resets bindings.
  A negative result skips publication to the engine object.
* 005A6B9D reads the device and 005A6BA5 copies it to renderer+4.
  The renderer was published at 005A5A84. Audit this field separately
  before removing the handle. 005A6BA8 reads the texture budget (currently
  512 MiB), stores MiB at renderer+0x14 and enters 005A6320.
  [Group submission](../runtime/guest/group_submission.inc) still reads
  8DA788 in prepareMaterial and the standalone path. This key validates
  state, geometry, palette, group and range submission. Preserve stale
  generation rejection and the success contract when replacing it.

#### Reset and shutdown

* 005A6170 branches to 005A6210 at 005A61A0 on FO2_FRAME_RESET.
  Missing context/window returns unavailable. Only the test explicitly
  sets deviceResetPending true. Production derives it from a previous
  reset returning DEVICELOST. Metal reset returns success with valid
  parameters. Ordinary restart therefore cannot prove loss recovery.
* 005A6210 calls 005A6280, 005ACAD0 and 005AECE0 before loading 8DA788
  at 005A6222. Device slot 16 at 005A622F consumes two words including
  8DA410. The [queue](../runtime/guest/d3d9_render_thread.inc) invalidates
  saved targets, geometry and binding caches. The bridge drops surface
  shadows and synchronously resets the existing device. Metal waits for
  GPU work, resets state and rebuilds color, optional depth, viewport
  and scissor. Success runs 005ABE10, 005A6320, 005ACB20 and 005AED50
  in order. Failure returns 0x88760869 without rebuilding guest resources.
* 005A60B0 invokes resource cleanup before loading 8DA788 at 005A60E7.
  005A60F9 releases the device before 005A6108 releases the adapter.
  The last device reference deliberately declines fo2ResourceRef and
  queueLastRelease. Its fallback enters ordered releaseGuest. Retirement
  waits for zero references and children, clears the cached context via
  forgetDevice and advances the epoch. Device destruction waits on the GPU,
  clears currentDevice and releases its adapter reference. The lift clears
  device, adapter and engine renderer at 005A6150, 005A6156 and 005A615C.
* [Host exit](../runtime/guest/guest_runtime.cpp) also covers early return
  and exceptions. After guest threads join, shutdownD3D9Bridge runs cleanup
  on the render thread, drops locks, shadows, descriptors and remaining
  objects, then stops the queue. Preserve this independent cleanup path.

Checks passed on the existing production player with --metal-check and
--metal-check-memory, including pending reset without a queued present,
cached context invalidation and FIFO restart. All 28 focused Python tests
passed. No forced display-mode branch, physical device loss or mobile run.

### 23.6.2 — Native display discovery

The [display lift](../scripts/display_calls.py) replaces complete query
sequences with typed calls. It verifies the original instruction windows
and copy counts on first refresh and checks the emitted bodies on repeat
refresh. The 005A5B47 path now reads the current mode directly. Both
interleaved stores remain. The mode loop keeps the saved EBP and reads
the original format at ESP+0x34 after removing the two argument pushes.
Repeated refresh of both local units reproduced the same output.

The [display profile](../runtime/render/display.h) describes one logical
display at the configured render size and 60 Hz. Metal publishes this
policy before device creation. The [guest queries](../runtime/guest/display.inc)
need no adapter handle, descriptor, virtual dispatch or FIFO submission.
[Guest record conversion](../runtime/guest/display_queries.h) shares
the mode, identifier, limits and format rules with the compatibility
adapter. Results are copied from aligned local storage after validating
the output span. The engine still consumes its original 16, 1104 and
304 byte records. Physical monitor discovery and mobile profiles are
outside this step.

| Production inventory | 23.6.1 | 23.6.2 |
|---|---:|---:|
| Hook PCs / copies | 34 / 54 | 7 / 7 |
| Setup PCs / copies | 29 / 49 | 2 / 2 |
| Adapter literal lines / PCs | 53 / 33 | 7 / 7 |
| Device literal lines / PCs | 5 / 5 | 5 / 5 |
| Direct virtual candidates outside hooks | 2 | 1 |

The [inventory](../scripts/fo2_abi_inventory.py) now emits display.csv.
All 27 retired setup PCs and 47 copies matched their new query kinds,
including 11 copies each of 005B06F7 and 005B0785. The separate current
mode query brings the total to 28 PCs and 48 copies. The remaining hooks
are two adapter opens, three releases, device creation and texture budget.
The raw receiver scan finds only device reset at 005A622F within its
coverage. The two runtime device reads remain.

The [lift test](../tests/test_display_calls.py) ran the actual mode branch
with flags 0, 4 and 0x24 in a CPU harness. [Record tests](../tests/display_queries_check.cpp)
cover stack alignment, invalid outputs and format fallback. A local
comparison with the previous Metal adapter matched the mode, caps and
identifier bytes, 16 sample types and 5220 format queries. Production
macOS, Metal and memory checks passed. The Python suite ran 249 tests
with one missing capture pair skipped. Verified cold-surface Derby exit
(627 race frames) and small-FIFO synchronous-lock restart (1072) had zero
indirect graphics dispatches and zero rejection reports. Frames showed
the menu on exit and the arena, vehicles and HUD after restart. The
conditional mode branch was exercised in the harness, not forced in the
full player. No mobile build or device loss test.

### 23.6.3 — Group context ownership

[Group submission](../runtime/guest/group_submission.inc) now captures the
live command context generation at material preparation, including foliage
and overlays. A standalone binding keeps that generation across begin,
pass selection, draws and restore. The standalone draw without an open
binding snapshots the current generation. Neither path reads 8DA788.

The [bridge](../runtime/guest/d3d9_bridge.cpp) uses the existing 64-bit
creation serial and validates the live command context before submission.
The producer still checks recording state, availability and retirement
epoch. Unrelated resource retirement can refresh the lookup without
changing the group generation. An expired group declines before traversal.
A stale open pass stops before mutating replacement state. Buffer and
range submissions return success internally. Lifted exits that restore
EDX still receive the compatibility descriptor after a generation check.
The FIFO retains its existing ordered context lifetime.

The [inventory](../scripts/fo2_abi_inventory.py) now emits renderer_fields.csv.
005A5A84 and 005A5AD8 publish ESI to 8DA718 and 8DA798. 005A5F09 passes
that object in EAX to 005A6A50, which copies it to ESI at 005A6A56.
005A6B9D loads the new device and 005A6BA5 stores it at renderer+4.
This is the only candidate in the 41 production units. No direct load
through either global or its local register copies was found. The scan
stops at control-flow boundaries and cannot rule out indirect users
through function arguments or other memory. Retain the field until
creation and teardown move together in 23.6.5.

| Production inventory | 23.6.2 | 23.6.3 |
|---|---:|---:|
| Runtime literal device reads | 2 | 0 |
| Lifted device references | 5 | 5 |
| Hook addresses / copies | 7 / 7 | 7 / 7 |
| Direct virtual candidates | 1 | 1 |

The Metal fixture retires the device and reuses both its guest address
and backend object. The old generation fails binding preflight, buffer
binding and draw submission without advancing the FIFO. The new one
passes preflight. Production macOS, Metal and memory checks passed.
The Python suite ran 250 tests with one missing capture pair skipped.
Verified cold-surface Derby exit (627 race frames) and small-FIFO
synchronous-lock restart (1081) both reported zero indirect graphics
dispatches and zero strict rejections. Frames showed the menu after
exit and the arena, vehicles and HUD after restart. No mobile build
or physical device loss was exercised.

### 23.6.4 — Ordered presentation reset

[Refresh](../scripts/refresh_guest_hooks.py) replaces the receiver load,
table lookup, arguments and slot 16 call at 005A622F with a synchronous
frame operation. The [bridge](../runtime/guest/d3d9_bridge.cpp) snapshots
width, height, color format, depth enable and depth format from 8DA410.
Only the [presentation request](../runtime/render/presentation.h) and
command context reach the backend. The remaining indirect compatibility
route checks the receiver and uses the same reset path.

Missing window or context takes precedence over a pending retry. An
unavailable reset preserves the retry and submits nothing. Before a
real attempt the producer invalidates prepared groups, saved attachments,
bindings, viewport, scissor, surface shadows and cached scalar state.
The worker runs the reset behind prior FIFO work. [Metal](../runtime/compat/metal_adapter.cpp)
waits for the GPU, replaces color and optional depth attachments, restores
the default state and resizes before returning. A lost result blocks group
submission until a successful retry. The device identity survives.

The [lift test](../tests/test_presentation_reset.py) runs 005A6210 with
instrumented resource calls. Both outcomes release in order through
005A6280, 005ACAD0 and 005AECE0. Failure returns 0x88760869. Success
calls 005ABE10, 005A6320, 005ACB20 and 005AED50 in order and returns zero.
Both restore ESI and the stack. The Metal fixture injects loss and retry
on the render worker, checks stale state and locked surface invalidation,
and separately exercises the native resize and attachment lifetimes.

Production inventory now has zero direct virtual candidates outside hooks
and four lifted references to 8DA788 (005A60E7, 005A6150, 005A6B7D,
005A6B9D). Seven hook addresses and seven copies remain. This count
does not cover indirect compatibility dispatch or prove ABI removal.

Production macOS, Metal and memory checks passed. The Python suite ran
252 tests with one missing capture pair skipped. Verified cold-surface
Derby exit (628 race frames) and small-FIFO synchronous-lock restart
(1079) both reported zero indirect graphics dispatches and zero strict
rejections. Captured frames showed the menu after exit and the arena,
vehicles and HUD after restart. Device loss was injected. No physical
loss or mobile build was tested.

### 23.6.5 — Host session ownership

The [session lift](../scripts/session_calls.py) replaces the two factory
paths, three releases, device creation and texture budget query. Both
probes use the display profile without creating an adapter, allocating a
guest object, opening a GPU or starting the render thread. Refresh checks
the original instruction windows and accepts the emitted windows on a
second pass. The independent display queries still preserve the engine's
mode and capability records.

The [bridge](../runtime/guest/d3d9_bridge.cpp) snapshots the same five
presentation fields as reset. The game requires a host window. The
worker creates a [session](../runtime/render/presentation.h) with an
owning command context and a texture budget in bytes. Publication requires
both fields and assigns a new group generation without a guest device key
or descriptor. The [Metal implementation](../runtime/compat/metal_adapter.cpp)
keeps the existing 512 MiB policy. The lifted success path clears the
former pointer at renderer+4, converts the budget to MiB at renderer+0x14
and calls 005A6320. A rejected open returns 0x8876086C without publishing
either field. A worker exception unwinds the partial session, stops a
newly started FIFO and propagates the error.

005A60B0 releases engine resources first. Session closure runs behind
queued work before window teardown. The worker forgets the context and
releases ownership, then the producer joins it. The independent host
shutdown path also drops the session after resource cleanup. Duplicate
close is harmless. The Metal check exercises a missing window, an
incomplete session, an injected worker exception and two headless GPU
sessions. A queued callback observes a live context before both normal
close and host shutdown. The [lift test](../tests/test_session_calls.py)
checks failure, budget conversion, saved registers, stack cleanup and the
order of engine, session and window teardown.

| 41 production units | 23.6.4 | 23.6.5 |
|---|---:|---:|
| Literal adapter references (8DA784) | 7 | 0 |
| Literal device references (8DA788) | 4 | 0 |
| Graphics hook addresses / copies | 7 / 7 | 0 / 0 |
| Direct virtual candidates outside hooks | 0 | 0 |

The [inventory](../scripts/fo2_abi_inventory.py) covers generated
production units. The raw material lift still contains the original
005AC47C loads until material processing. The host still includes
compatibility dispatch and the Metal context still uses the existing
Device implementation internally. The zero counts do not establish an
ABI-free binary.

Production macOS, Metal and memory checks passed. The Python suite ran
254 tests with one missing capture pair skipped. Verified cold-surface
Derby exit (627 race frames) and small-FIFO synchronous-lock restart
(1074) reported zero indirect graphics dispatches and zero strict
rejections. Captures showed the menu after exit and the arena, cars and
HUD after restart. Mobile builds and device testing remain in 23.7.

### 23.6.6 — Retire game imports and graphics dispatch

The game lift drops Direct3DCreate9, D3DXLoadSurfaceFromMemory,
D3DXSaveSurfaceToFileA and D3DXCreateEffect from its import names,
dispatch table and thunk bodies. Binding the original PE also leaves
the four slots empty. The session, frame capture and prepared material
paths already own three of these operations. The 54 mip call sites and
the alternate standalone entry now use the same upload function, with
ten stack arguments and 40 bytes of caller cleanup. The material pass
still replaces three raw 005AC497 calls before compilation.

Game virtual calls read ordinary table entries. Only the offline DLL
lift and its host variant enable descriptor lookup, method tokens and
the packed surface reference conversion. The player retains ordinary
import resolution and native resource lifetime tracking.

| macOS production inventory | 23.6.5 | 23.6.6 |
|---|---:|---:|
| Game graphics imports | 4 | 0 |
| Mixed virtual calls across 41 units | 8958 | 8958 |
| Object-to-provider symbol references in links.csv | 672 | 575 |
| Monitored names in fo2 | 38 | 0 |
| Monitored names in fo2-model-reference | 38 | 0 |
| Monitored names in fo2-effects | 44 | 32 |

Run `python3 -B scripts/fo2_abi_inventory.py --out work/abi-inventory/23.6.6`
after a production build. The [link check](../scripts/check_renderer_dependencies.py)
tracks 12 retired names and 33 offline-only names in unstripped binaries.
The inventory writes per-binary matches to guest_routes.csv. The 41
units still have zero literal adapter/device references, graphics hooks
and direct virtual candidates. Symbol counts cannot establish portability.
The player still builds d3d9_bridge.cpp for native resource and session
operations and metal_adapter.cpp with its internal Device implementation.

Production macOS, Metal, runtime and memory checks passed. Resource stress
covered 32 FIFO wraps. The offline test rejected a stale descriptor after
1,048,576 generations. The Python suite ran 257 tests with one missing
capture pair skipped. Verified cold-surface Derby exit (628 race
frames) and small-FIFO synchronous-lock restart (1074) reported zero
indirect graphics dispatches and zero strict rejections.

### 23.7.1 — Clean player builds and backend isolation

The [target audit](../scripts/check_target_build.py) reports the compiler
dependency lists, selected generated sources, link inputs, Mach-O
architecture, minimum OS, libraries and remaining compatibility edges.
Run it against the directory containing the matching build, from the
repository root. A nonzero compatibility result is intentional until both
player objects and their remaining headers have been replaced.

| Target | Built here | Runtime evidence | Strict isolation |
|---|---|---|---|
| macOS 13 arm64 | Production player, 52 sources | M3 Pro Metal, both Derby transitions | Blocked |
| iPhone 15 profile | Unsigned arm64 iOS 17 player, 55 sources | No device run | Blocked |
| iPhone 6 profile | arm64 iOS 12 Metal transfer probe | No device run | Probe passed |
| iPad 4 profile | armv7 iOS 10 OpenGL ES 2 transfer probe | No device run | Probe passed |
| Vulkan on macOS | arm64 transfer probe without Metal headers or frameworks | SwiftShader software readback, 703 pixels | Probe passed |
| Android | NDK absent | No device run | Open |

Each transfer probe exercises the shared Image, ClearRegion and
SurfaceTransfer types. The probes only cover offscreen clear and readback.
They do not build a complete renderer or launch the game. The two Apple
probes use the legacy iPhoneOS 15.5 SDK. The Vulkan probe uses a local
loader and a software ICD. No device driver is bundled.

Both players compiled all 41 generated units plus dispatch and import
tables. The iOS archive retains the unused diagnostic import object.
Both have 8958 ordinary virtual calls, zero retired graphics hooks and
imports, and Metal as their only linked graphics API. The iOS audit also
checked 242 arm64 Mach-O files including the executable, 20 system
dependencies and the two prepared packs. Only the packs were staged for
this unsigned build. The device build reuses the platform video libraries.

The fresh macOS link without d3d9_bridge.o and metal_adapter.o failed
with 91 unresolved symbols. The intersection of external references with
exports of those objects gives 73 and 18 distinct names respectively.
iOS references 74 and 18, adding d3d9QueueCarProbeCamera. The JSON
provider_edges list records consumers separately so shared references
can be counted once. Neither player passes the compatibility gate.

Metal, runtime and memory checks passed, including FIFO wrap stress.
Verified cold exit (628 race frames) and synchronous small-FIFO restart
(1085) both recorded zero indirect dispatches and strict rejections.
Captures showed the menu and the resumed arena with cars and HUD.
Python ran 259 tests with one missing live capture pair skipped.

#### Reproduce

Use the prepared lift, headers, packs and platform dependencies. Choose
a fresh output directory for each run. The two player audits currently
exit nonzero after writing their reports.

```sh
out="$PWD/work/target-gates/new"
python3 -B scripts/build_macos.py --production --player-dir "$out/mac"
python3 -B scripts/check_target_build.py macos "$out/mac"
python3 -B scripts/check_native_races.py --player "$out/mac/fo2" --case derby --transition exit --audit-graphics verified --cold-surfaces
python3 -B scripts/check_native_races.py --player "$out/mac/fo2" --case derby --transition restart --audit-graphics player --small-fifo --sync-surface-locks

mkdir -p "$out/ios/video"
cp -R work/ios/iphoneos/video/install "$out/ios/video/"
cmake -S ios -B "$out/ios" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 "-DFO2_BUNDLED_GAME_FILES=$PWD/work/production/fo2-materials.bin;$PWD/work/production/fo2-content.bin"
xcodebuild -project "$out/ios/FlatOut2IOS.xcodeproj" -scheme FlatOut2 -configuration Release -sdk iphoneos -jobs 5 CODE_SIGNING_ALLOWED=NO build
python3 -B scripts/check_target_build.py iphone15 "$out/ios"

python3 -B scripts/build_target_probe.py ipad4 "$out" --developer "$LEGACY_DEVELOPER_DIR"
python3 -B scripts/build_target_probe.py iphone6 "$out" --developer "$LEGACY_DEVELOPER_DIR"
python3 -B scripts/build_target_probe.py vulkan-host "$out"
cmake -S tests/vulkan -B "$out/android" -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24
cmake --build "$out/android"
```

Set LEGACY_DEVELOPER_DIR to the legacy Xcode Contents/Developer directory.
The host Vulkan run needs a local driver selected by the Vulkan loader.
The Android command builds a standalone transfer test only.

### 23.7.2.1 — Ownership of the remaining host dependencies

The [symbol ledger](host-ownership-23.csv) assigns a migration step and
proposed owner to every symbol that another player object needs from
d3d9_bridge.o or metal_adapter.o. The provider and definition columns
describe the current build. Consumer columns contain object stems.
The internal column records the other member of the pair on both targets.
The symbol column preserves Mach-O names, including three backendRetain
overloads. The ledger covers the two player builds above. It cannot
establish which calls execute at runtime or expose inline dependencies.

| Step and proposed responsibility | macOS external | iOS external | Within pair | Distinct across both |
|---|---:|---:|---:|---:|
| 23.7.2.2 Thread identity, waits and frame statistics | 6 | 6 | 4 | 9 |
| 23.7.2.3 Display, session and presentation | 12 | 12 | 4 | 16 |
| 23.7.2.4 Images, attachments and transfers | 22 | 22 | 22 | 44 |
| 23.7.2.5 Geometry and declarations | 13 | 13 | 2 | 15 |
| 23.7.2.6 Groups, material bindings, state and scene commands | 33 | 34 | 19 | 53 |
| 23.7.2.7 Device context, resource lifetime and fixtures | 5 | 5 | 12 | 17 |
| Total | 91 | 92 | 63 | 154 |

The 91 macOS symbols form a subset of the 92 iOS symbols. The extra
reference is d3d9QueueCarProbeCamera from guest_runtime.o. Keep camera
capture conditional on the requested main view. Of the 63 shared
internal dependencies, 58 point from the bridge to the adapter. All
five reverse dependencies are check functions. Move their entry points
to the test harness before removing the two objects. nfsWaitAdd occurs
in both the external and internal sets, so count it once.

Run the [ownership check](../scripts/check_host_ownership.py) from the
repository root against matching unstripped builds with compiler
dependencies and link maps.

```sh
python3 -B scripts/check_host_ownership.py --exact work/target-gates/237/mac work/target-gates/237/ios
python3 -B -m unittest discover -s tests -p test_host_ownership.py
```

The exact check matched every consumer, provider and symbol on both
targets. During migration omit `--exact` to allow references to disappear
while rejecting new or redirected references to the pair. Keep the
baseline CSV unchanged. The separate target audit still rejects linked
compatibility objects and headers. Losing an edge alone does not prove
that its replacement works.

### 23.7.2.2 — Host thread and frame statistics

[Thread statistics](../runtime/host/thread_stats.cpp) now own a shared
array of 14 counters. Critical-section waits still charge bucket 1.
The first queuePresent selects the producer using a per-thread token.
After drain and worker join, stop clears the selection even when another
thread performs teardown. The next session may use a different producer.
The empty pacing callbacks are gone. The present wait still releases the
guest machine around waitDone.

[Frame statistics](../runtime/host/frame_stats.cpp) own the presentation
count, overlay visibility and benchmark request. The adapter publishes
once after renderer->present returns. This measures presentations at the
existing API boundary, independent of queue depth. It does not measure
display scanout. Metal still handles overlay drawing, capture and frame
sampling. The [standalone test](../tests/host_stats_check.cpp) exercises
producer handoff while the old thread is alive, worker exclusion, invalid
buckets, shared counters and publication from another thread.

| Dependencies on the two compatibility objects | Before | After |
|---|---:|---:|
| macOS external | 91 | 85 |
| iOS external | 92 | 86 |
| Between the two objects on each platform | 63 | 59 |
| Unique symbols across both players | 154 | 145 |

The six external and four internal symbols overlap at nfsWaitAdd. All
nine planned symbols moved or retired, removing 22 caller/provider
references across the two builds. The [step check](../scripts/check_host_ownership.py)
compares the exact set with the original CSV and rejects unrelated losses,
retained references and new edges. Run it against the current builds.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.2 work/target-gates/23722/mac work/target-gates/237/ios
python3 -B -m unittest discover -s tests -p test_host_stats.py
```

Clean macOS production and incremental unsigned iOS 17 builds retained
8958 ordinary virtual calls each. Both still fail full isolation while
the bridge and adapter remain. The standalone host test also linked for
armv7 iOS 10 and arm64 iOS 12 with only libc++ and libSystem. No device
execution was performed. Metal and runtime checks passed on macOS, with
32 FIFO wraps under resource stress. Cold exit (628 Derby race frames)
and small-FIFO synchronous restart (1080) had zero indirect dispatches
and zero strict rejections. Captures showed the menu and restarted race.
Python ran 263 tests with one missing live capture pair skipped.

### 23.7.2.3 — Display, session and presentation

[Display state](../runtime/host/display.cpp) publishes the window only
after the selected backend prepares its view. Detach clears the pointer
before destroying the view. Render dimensions use a single atomic
snapshot. The host coalesces screenshot requests and the renderer consumes
them on presentation. Rotation stays in the host configuration. The old
write-only rotation global was removed.

[Session code](../runtime/guest/session.cpp) now translates settings,
owns guest memory callbacks and the live session, orders reset and
teardown, and admits frames. A partial open retires the candidate on the
worker. Duplicate opens leave the live session intact. Reset invalidates
bindings and advances the epoch before queued work rebuilds attachments.
A lost surface requests recovery until reset succeeds. Close detaches the
context on the worker before stopping the queue. The selected backend
provides the display profile and [opens the renderer](../runtime/d3d9_metal/metal_presentation.cpp).
Queued presentation and reset dispatch through the native CommandContext.

| References to the two compatibility objects | After 23.7.2.2 | Original ledger remaining | Actual after 23.7.2.3 |
|---|---:|---:|---:|
| macOS external | 85 | 73 | 75 |
| iOS external | 86 | 74 | 76 |
| Internal on each | 59 | 55 | 55 |
| Distinct names across both builds | 145 | 129 | 131 |

All 16 scheduled names left the pair. Two new references remain while
the queue and Device still live there. The table counts linker symbols.
The [queue interface](../runtime/guest/session_queue.h) is one data
symbol with 13 operations, including worker execution and attachment
publication. Move its implementation out of the bridge in 23.7.2.6.
Replace createMetalContext when retiring Device in 23.7.2.7.

The original ledger and default strict comparison still flag additions.
The staged check reads a separate [transition list](host-transitions-23.csv)
and requires the exact consumer, provider and symbol on each target
for the listed interval. It rejects additional edges and expired entries.
Both full player audits still reject the compatibility objects.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.3 work/target-gates/23723/mac work/target-gates/237/ios
python3 -B -m unittest discover -s tests -p test_session_lifecycle.py
```

The clean macOS build and incrementally rebuilt unsigned iOS 17 player
retain 8958 ordinary virtual calls each. The [CPU lifecycle test](../tests/session_lifecycle_check.cpp)
passed with address and undefined behavior sanitizers. It uses a test
queue and backend to cover view failure, rejected publication, duplicate
open, lost surface recovery, repeated shutdown and producer handoff.
It also linked for armv7 iOS 10 and arm64 iOS 12 using libc++ and
libSystem only. No physical iOS run. Metal, runtime and memory checks
passed on macOS, including partial startup and worker failure and 32 FIFO
wraps. Cold exit (629 race frames) and synchronous small-FIFO restart
(1070) had zero indirect dispatches and strict rejections. Captures showed
the menu and the resumed arena with cars and HUD. Python ran 265 tests
with one missing live capture pair skipped.

### 23.7.2.4 — Images, surfaces and attachments

[Guest images](../runtime/guest/images.cpp) handles texture paths, mip
selection, depth choice, surface locks, packed transfers, bitmap encoding
and attachment calls. A cube lock covers only its face and level.
[Metal pixels](../runtime/d3d9_metal/metal_pixels.cpp) owns allocation,
mapping, views, copies and readback. The private
[storage implementation](../runtime/d3d9_metal/texture_storage.h) is still
shared with the adapter. PixelDevice borrows the active device for
allocation and attachment queries. PixelTarget retains the selected
storage through the last queued read or write.

The [queue binding](../runtime/guest/image_queue.h) has 29 callbacks.
The registry, reference counts, command publication and ordering still
live in the bridge. The images object uses both imageQueue and the
existing sessionQueue. Remove both in 23.7.2.6. The third temporary
symbol, createMetalContext, remains due in 23.7.2.7. Graphics ABI types
remain in the Metal storage and bridge until 23.7.2.8.

The original ledger lost all 22 external and 22 internal names assigned
to this step. That retires another 92 caller/provider references across
both targets, 150 cumulatively. Counting the three temporary symbols,
macOS has 54 external and 33 internal names (87 distinct), iOS has
55 and 33 (88 distinct). Both full audits still reject compatibility
dependencies. The original ledger and target rejection rules are unchanged.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.4 work/target-gates/23724/final work/target-gates/237/ios
python3 -B -m unittest discover -s tests -p test_image_storage.py
```

The [CPU test](../tests/image_storage_check.cpp) compared every copied
byte of a 2D mip and a cube face after both texture handles and the view
were released. The final pixel target alone kept the copy alive. ASan
and UBSan passed. A dependency test checks the guest image translation
unit for compatibility headers.

The clean macOS player and incremental unsigned iOS 17 arm64 build each
retain 8958 ordinary virtual calls. No physical iOS run. Metal checked
face-specific locks, aliases after parent release, attachment restoration,
depth retirement after unbinding, 64 readback pixels and full and cropped
BMP capture. Runtime and memory checks passed, including 32 FIFO wraps.
Cold exit (627 race frames) and synchronous small-FIFO restart (1074)
had zero indirect graphics dispatches and zero rejection reports. The
final captures showed the menu and the resumed derby with cars and HUD.
Python ran 265 tests with one missing live capture pair skipped, plus
both new storage and dependency tests separately.

### 23.7.2.5 — Geometry and declarations

[Geometry submission](../runtime/guest/geometry.cpp) owns the game entry
points, stream and index selection, allocation policy, range checks,
discard handling for the guest mirror and decoding of unaligned attribute
tables. It accepts at most 64 attributes and a terminator. The
[Metal allocator](../runtime/d3d9_metal/metal_geometry.cpp) owns buffer and
declaration creation. Its [private storage](../runtime/d3d9_metal/geometry_storage.h)
is shared with the adapter until the wrapper removal.

The original ledger lost 13 external and two internal names. Counting
geometryQueue and the three previous temporary names, the clean macOS
player has 42 external and 31 internal names (73 distinct), the unsigned
iOS 17 player has 43 and 31 (74 distinct). The audit counted 182 retired
caller/provider references across both builds. The bridge still owns the
FIFO, shadow registry, synchronous mapping fallback and retirement.

Metal checked declaration reuse, replay and reset, storage after guest
retirement and deferred uploads. Memory stress wrapped the FIFO 32 times.
Derby exit (628 race frames) and synchronous small-FIFO restart (1087)
had zero indirect graphics dispatches and rejection reports. Captures
showed the menu and the resumed race.

### 23.7.2.6.1 — Program storage and material ownership

[Metal programs](../runtime/d3d9_metal/metal_programs.cpp) owns bytecode
allocation and queries, material creation, stage lookup, verification
and destruction. The [storage types](../runtime/d3d9_metal/program_storage.h)
hold the original bytes separately from guest wrappers. Packed material
creation uses bounded byte ranges. The intermediate iOS link removed
exactly six names with no new references to the compatibility pair.

### 23.7.2.6.2 — Register submission and verification

[Guest registers](../runtime/guest/registers.cpp) owns constant range
validation, effect and material evaluation, palette submission, per-thread
verification probes and reporting. The guest observes the scratch copies
even when the FIFO filters a duplicate. Material writes preserve pixel
before vertex order. Driver poses require the current presentation and
complete matrices. The [queue](../runtime/guest/register_queue.h) still
borrows the producer context and snapshots the rows in the bridge.

The two command substeps remove 12 of the 53 original names scheduled
for 23.7.2.6. The original ledger remains unchanged. The step audit
checks each intermediate set and requires removal of sessionQueue,
imageQueue, geometryQueue and registerQueue by the end of 23.7.2.6.
createMetalContext remains scheduled for 23.7.2.7.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.6.2 work/target-gates/23726/final work/target-gates/237/ios
python3 -B -m unittest discover -s tests -p test_command_storage.py
```

The [geometry](../tests/geometry_submission_check.cpp) and
[register](../tests/register_submission_check.cpp) tests linked for armv7
iOS 10 and arm64 iOS 12 with only libc++ and libSystem. These are isolated
CPU programs. No physical iOS run. Both passed on macOS with ASan and
UBSan, along with the [storage test](../tests/geometry_program_check.cpp)
covering retained buffers, layout queries and shader bytes after material
destruction.

The clean macOS player has 35 external and 27 internal names (62 distinct).
The rebuilt unsigned iOS 17 player has 36 and 27 (63 distinct). Counting
both targets, 210 original references have retired. Both target audits
still reject the compatibility pair. The 8958 ordinary virtual calls in
each player are a separate inventory. Production renderer checks, offline
compiler memory checks, Metal, runtime and 32 FIFO wraps passed. Derby
exit (628 race frames) and synchronous small-FIFO restart (1065) had
zero indirect graphics dispatches and rejection reports. Captures showed
the menu and cars with the race HUD. The Python suite ran 270 tests
with one missing live capture pair skipped. All four command tests passed
separately, including the geometry submission case added during the run.

Register comparison mode ran Stunt (1060 race frames) and Derby (1075).
Across complete reporting intervals the two sessions recorded 109313
verified lifted submissions and 1087250 group checks with zero mismatches,
declines or rejections. Stunt exercised material writes and all 948
reported stunt updates. Derby exercised transforms and vectors.

### 23.7.2.6.3 — Command queue and group traversal

The [command stream](../runtime/guest/command_stream.cpp) owns the producer,
worker and private resource registry. Session, image, geometry and register
submissions now call the queue directly. All four temporary function tables
are gone. The offline dispatch include is restricted to lifted compiler builds
and rejected by the target audit. The queue still uses graphics_abi.h and
the legacy render thread and lock helpers.

The 26 transferred guest names cover state, material commands, group and
scene packets, including camera capture on iOS. [GroupScope](../runtime/guest/group_scope.h)
flushes the previous traversal before changing direction or ending the group.
The [execution check](../tests/group_execution_check.cpp) covers nested entry,
failed barriers, reverse then forward draws and the final restore.

### 23.7.2.6.4 — Metal state and material bindings

[Metal state](../runtime/d3d9_metal/metal_state.cpp) owns nine definitions
for clear, recorded state, bindings and material updates. Recorded state keeps
the device alive and uses a typed [render context](../runtime/d3d9_metal/metal_context.h).
The [CPU test](../tests/metal_state_check.cpp) checks texture lifetime,
selective sampler restoration and program retention after material destruction
without allowing renderer calls.

### 23.7.2.6.5 — Metal scene submission

[Metal scene](../runtime/d3d9_metal/metal_scene.cpp) owns six definitions
for draw submission, mesh and object groups, material defaults and scoped
ray mode. The compatibility adapter still owns Device and lifetime operations.

This completes all 53 names scheduled for 23.7.2.6, including the 12
transferred earlier. The audit checks the new definitions for the last
41 names (40 on macOS) and tracks both directions across the old boundary.
The original ownership ledger is unchanged. The clean macOS and unsigned
arm64 iOS 17 builds each have **18 distinct symbols** remaining, down from
62 and 63 respectively. Across both builds 291 original caller/provider
references have retired. The full target checks still reject compatibility
inputs.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.6 work/target-gates/237263/verified work/target-gates/237263/ios
python3 -B -m unittest discover -s tests -p test_command_storage.py
```

Headless scene, group, projection, session, geometry and register checks linked
as isolated programs for armv7 iOS 10 and arm64 iOS 12. Host records with
pointers now assert offsets and sizes for each pointer width. The scene
consumer uses get_if and rejects a missing alternative. Guest data layouts
are unchanged. No physical iOS run.

The Python suite ran 273 tests with one skipped for a missing raw/prepared
capture pair. ASan and UBSan passed group execution, projection and Metal
state checks. Production renderer checks, compiler memory, Metal, runtime
and 32 FIFO wraps passed. Derby returned to the menu after 627 race frames
with cold surfaces and restarted with synchronous surface locks and a small
FIFO (1069 race frames). Both reported zero indirect graphics dispatches
and zero rejections. Captures showed the menu and the race HUD after restart.
Register comparisons in Stunt and Derby reported no mismatches or declines.

### 23.7.2.7.1 — Isolate the Metal checks

[Metal fixtures](../runtime/d3d9_metal/metal_fixtures.cpp) own the legacy
device used by the CPU and GPU checks. The production session no longer
constructs that device. The old metal_adapter.cpp is gone. Both players
still include the fixtures to support their built-in diagnostics.

The [ownership check](../scripts/check_host_ownership.py) verifies the
five incoming calls from checks and main, and the five outgoing calls
from fixtures into queue tests. These ten references are still counted
against the original ledger. A call back from the command stream into
fixtures fails the check. The [target audit](../scripts/check_target_build.py)
also reports metal_fixtures.o until the compatibility code is excluded.

### 23.7.2.7.2 — Resource lifetime

Texture, surface and pipeline bindings take a shared reference from
the storage itself. The producer no longer asks the adapter to cast an
object or retain a wrapper. Queue transfer tests map the requested
subresource through backendMap and check the result of finish. The
legacy lock methods still exist inside the diagnostic fixture.

The [CPU state test](../tests/metal_state_check.cpp) verifies parent and
mip ownership, program retention, release of the final reference, invalid
snapshot contexts and null bindings. ASan and UBSan passed. The resource
stress check exercised 32 FIFO wraps, deferred releases, invalidated
handles and mapped upload cleanup.

### 23.7.2.7.3 — Native presentation context

[PresentationContext](../runtime/d3d9_metal/metal_presentation.cpp)
owns frame output and waits for the renderer on teardown. openSession
creates it directly. The queue borrows CommandContext for image allocation,
capture, attachment queries, state snapshots and submission. No guest
device is published for a native session. Legacy handle conversion stays
at the guest and fixture boundaries.

The [host session check](../runtime/guest/command_checks.inc) closes and
reopens the session with a snapshot still alive at shutdown. Queued work
completes, the old group becomes invalid immediately, and dropping the
snapshot releases the context. The symbol check requires the new snapshot
signature and rejects the previous DeviceHandle signature.

Both audited builds have zero references to the original pair of objects.
Of the previous 18 names per build, ten remain on the diagnostic path,
seven original runtime dependencies have retired and the temporary
createMetalContext factory has gone. This brings the total retired original
caller/provider references to 305 across both builds.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.7 work/target-gates/237271/final work/target-gates/237271/ios
python3 -B scripts/check_target_build.py macos work/target-gates/237271/final
python3 -B scripts/check_target_build.py iphone15 work/target-gates/237271/ios
```

The last two commands deliberately fail while compatibility inputs remain.
The macOS player passed Metal, runtime and memory checks. Derby returned
to the menu with cold surfaces (624 race frames) and restarted with
synchronous surface locks and a small FIFO (1082). Both captures showed
the expected screen. Register comparisons in Stunt and Derby recorded
92867 verified submissions and 1062226 group checks across complete
reporting intervals, with zero mismatches, declines or rejections.

The Python suite ran 276 tests with one skip for a missing raw/prepared
capture pair. The production library and offline compiler checks passed.

The CPU programs for scene consumption, groups, projection, session,
geometry, registers and Metal state linked for armv7 iOS 10 and arm64
iOS 12. The [shader capture helper](../runtime/render/shader_capture.h)
uses directory creation and exclusive file creation on pre-iOS 13 targets.
Only the isolated programs were linked for these profiles. Frame diagnostics
still use the C++ filesystem library. Full legacy players and physical
device runs are outstanding.

### 23.7.2.8.1 — Transitive compatibility inventory

The target JSON now lists compatibility_users from compiler dependency
files, including graphics_abi.h, graphics_handles.h and d3d9_locks.inc.
On both macOS and iOS 17 nine translation units include graphics_abi.h and eight include
graphics_handles.h. The guest runtime reads the numeric ABI without the
object interfaces. The command stream and seven Metal units include both.
Only the command stream includes the old lock and render thread helpers.

### 23.7.2.8.2 — Buffer and declaration storage

[Geometry storage](../runtime/d3d9_metal/geometry_storage.h) takes byte
length, index width and dynamic usage. It has no guest pool, FVF, object
pointer or interface mutex. Test descriptors and wrapper identity reside in
[Metal fixtures](../runtime/d3d9_metal/metal_fixtures.cpp). A re-created
wrapper can still describe the buffer after its previous wrapper retires.

The [guest input reader](../runtime/guest/program_input.h) translates vertex
elements to VertexLayout, including unsupported field markers. It preserves
the exact declaration bytes and end marker for queries. The native backend
receives an owned layout and an opaque byte vector.

### 23.7.2.8.3 — Program storage and queries

[Program storage](../runtime/d3d9_metal/program_storage.h) receives owned
bytecode. Token scanning, comment and operand lengths, query units and
guest error codes stay on the input side. The [CPU test](../tests/geometry_program_check.cpp)
covers unaligned bytes, embedded end tokens, truncated input, retained
programs and a changed source declaration after publication.

### 23.7.2.8.4 — Image storage and mappings

[Texture storage](../runtime/d3d9_metal/texture_storage.h) uses packed
pixel encodings, attachment flags and a region with a byte pitch. The
[conversion layer](../runtime/d3d9_metal/metal_pixel_input.cpp) still needs
the guest ABI. The original format, usage and pool tags survive for exact
queries. Texture and surface interfaces are separate from storage. Mapping
a face and mip pins the parent. Cancelling releases the transfer barrier
without uploading. [Tests](../tests/image_storage_check.cpp) cover copy
ordering, mip identity, cancellation, row conversion and invalid regions.
Palette data without a palette, depth and block data cannot be interpreted
as a row of four-byte colors.

The [compiler test](../tests/test_renderer_boundary.py) and the ownership
audit check metal_geometry, metal_programs and metal_pixels independently.
The audit requires definitions in the linked objects and rejects guest
headers and ABI symbols. Both clean Apple builds have seven translation
units including graphics_abi.h (previously nine) and six including
graphics_handles.h (previously eight). The new pixel input unit accounts
for one of the six. The full compatibility checks still fail as expected.
Both builds retain ten diagnostic links and no calls to the old adapter pair.

```sh
python3 -B scripts/check_host_ownership.py --through 23.7.2.8.4 work/target-gates/237282/verified work/target-gates/237282/ios
python3 -B scripts/check_target_build.py macos work/target-gates/237282/verified
python3 -B scripts/check_target_build.py iphone15 work/target-gates/237282/ios
```

The Python suite ran 278 tests with one missing capture pair skipped.
ASan and UBSan passed. Geometry and program, image and Metal state checks
linked as CPU executables for armv7 iOS 10 and arm64 iOS 12. The complete
iOS 17 player was built without signing. No physical device run.
The macOS player passed Metal, memory and runtime checks. Derby returned
to the menu with cold surfaces (628 race frames) and restarted
with a small FIFO and synchronous surface locks (1070).
Stunt and Derby recorded 106134 verified register submissions and 1206028
group checks in complete reporting intervals. No mismatches or declines.
The macOS inventory still reports 15 references from the queue to the pixel
input module. These are separate from the seven native image operations.

### 4.1 — State, scene submission and presentation

This closes the state and presentation work previously listed as 23.7.2.8.5.
The shared [Metal context](../runtime/d3d9_metal/metal_context.h) uses
[renderer state](../runtime/render/state_values.h) and native resource owners.
Snapshots retain the context. The fixture supplies a reference-counted owner
for its device and converts success or failure to its original result codes.
The [input adapter](../runtime/guest/state_input.cpp) still decodes numeric
raster and sampler values, stream rates, vertex formats and attachment tags.
It initializes the defaults and preserves exact query values for replay.
The queue still transports those values.

The group binding interface now lives in [render](../runtime/render/group_execution.h).
Native scene submission uses vertex semantics for HUD tracing. Fixed-function
shader diagnostics remain available in the diagnostic build. The compiler
test and ownership audit cover metal_state, metal_scene and metal_presentation
alongside the three resource modules. The audit checks linked definitions,
imports and transitive headers for each module.

```sh
python3 -B scripts/check_host_ownership.py --through 4.1 work/target-gates/41/final work/target-gates/41/ios
```

Both Apple players passed this audit. Across the two targets the six Metal
modules have no guest, compatibility or SDK shim headers and no guest ABI
symbols. The full compatibility gate still fails. On each target five
translation units include graphics_abi.h (previously seven) and three
include graphics_handles.h (previously six). The production inventory
records six calls or symbol references from metal_state to state_input and
one from metal_scene. Each player keeps ten diagnostic fixture references.

The suite ran 278 tests with one missing capture pair skipped. An additional
negative audit test passed in the nine-test ownership suite. ASan and UBSan
passed. CPU probes linked for armv7 iOS 10 and arm64 iOS 12. The complete
iOS 17 player built unsigned. No device or Android run.
The macOS player passed Metal, runtime and memory checks with 32 FIFO wraps.
Derby returned to the menu with cold surfaces (627 race frames) and restarted
with a small FIFO and synchronous surface locks (1076). Stunt and Derby
recorded 101679 verified register submissions and 1077763 group checks in
complete reporting intervals with no mismatches, rejections or declines.

### 4.2 — Native command execution

[The producer](../runtime/guest/d3d9_render_thread.inc) owns handle lookup,
the registry, arena allocation, publication and retirement policy.
[The consumer](../runtime/render/command_consumer.cpp) runs the worker,
executes the ordered [packets](../runtime/render/command_queue.h), plans
mesh windows, completes texture decoding and signals frame and query fences.
It reports rendering failures through a callback supplied at startup.
The worker has no direct dependency on guest runtime shutdown or lookup.

Payload lifetimes still matter. State updates borrow native storage until
the corresponding ordered release. Decode jobs own the destination and block
shadow. Input bytes stay pinned through worker completion. The producer
still supplies synchronous functions and release callbacks, including a
legacy release path for wrappers. Moving execution out of the producer
does not remove those adapters from the player.

[The CPU test](../tests/command_consumer_check.cpp) runs the worker without
a registry, GPU or game. It covers ring wrap, material prefixes, state block
replay, ordered retirement, failed presentation, exception propagation and
decoded uploads after producer references expire. The compiler and ownership
checks require a clean consumer object and a linked call from the producer
to its run method.

```sh
python3 -B scripts/check_host_ownership.py --through 4.2 work/target-gates/42/final work/target-gates/42/ios
```

The macOS production inventory reports seven references from command_stream
to command_consumer. The consumer references metal_state, metal_scene,
metal_pixels and thread_stats. The producer still has 15 references to
metal_pixel_input. The suite ran 281 tests with one missing capture pair
skipped. The standalone worker test passed 50 ASan and UBSan runs and
linked as CPU probes for armv7 iOS 10 and arm64 iOS 12.

Metal, runtime and memory checks passed on macOS. Resource stress passed
32 wraps each with 65536 slots and with 1024 slots and no background decode.
Derby returned to the menu with cold surfaces (627 race frames) and restarted
with a small FIFO and synchronous locks (991). Stunt and Derby recorded
105286 verified register submissions and 1201179 group checks in complete
reporting intervals without mismatches, rejections or declines.

Both Apple players passed the 4.2 audit for all seven modules. The unsigned
iOS 17 build reused the iOS FFmpeg installation from the 4.1 build.
No device or Android run. The full compatibility gate still fails on both
targets. Neither compatibility queue header is used. Five translation units
still include graphics_abi.h and three include graphics_handles.h. Both
players still retain ten diagnostic fixture links.

### 4.3 — Pixel input, numeric state and resource ownership

[Pixel input](../runtime/d3d9_metal/metal_pixel_input.cpp) consumes a
[texture descriptor and a mapping request](../runtime/render/pixel_input.h).
The mapping keeps storage alive through completion or cancellation. The
[guest adapter](../runtime/guest/pixel_input.h) translates format, usage and
pool values and preserves exact query tags. The Metal input module has no
guest interfaces. The producer has eight references to it, down from 15.

The renderer now decodes a packed vertex format directly into a VertexLayout.
The reference decoder is retained for comparison. Numeric state keys and
display records remain necessary for lifted code. The [state decoder](../runtime/guest/state_decoder.h)
and [display output](../runtime/guest/display_output.h) use fixed-width inputs
and no device interfaces. The compatibility headers reuse the same numeric
definitions. The runtime still writes the original 16, 304 and 1104 byte
records into guest memory.

The [registry](../runtime/guest/resource_registry.inc) holds one shared owner
per handle. The FIFO releases it after outstanding commands, including child
surfaces before their parent. Device identity uses the command context and
serial. [Diagnostic wrappers](../runtime/guest/fixture_registry.inc) adopt
their returned reference at publication. The reset check verifies both
queued owners and the order and timing of destruction.

Five wrapper calls previously provided by metal_pixel_input now resolve to
metal_fixtures. The 4.3 audit checks their original, exact ledger signatures
in addition to the ten older fixture links. The total is 15 per diagnostic
build. A separate producer object compiled with FO2_NO_GRAPHICS_FIXTURES
imports none of the fixture exports. This switch alone does not remove
checks from the host executable.

```sh
python3 -B scripts/check_host_ownership.py --through 4.3 work/target-gates/43/verified work/target-gates/43/ios
```

Both Apple builds passed the audit for eight native modules. Only
command_stream.cpp and metal_fixtures.cpp include graphics_abi.h,
graphics_handles.h or backend_compat.h. The full compatibility gate still
fails. The production inventory counts five references from command_stream
to metal_fixtures, which reduces the ledger's retired count to 295 across
both targets until the diagnostic callers are excluded.

The suite ran 283 tests with one missing capture pair skipped. ASan and
UBSan passed. The layout comparison covers 288 packed vertex formats.
CPU state and pixel tests linked for armv7 iOS 10 and arm64 iOS 12. The
unsigned iOS 17 player used the iOS FFmpeg installation from 4.2.
No physical device or Android run.
The macOS Metal, runtime and memory checks passed, including 32 FIFO wraps
each at 65536 slots and at 1024 slots with threaded decoding disabled.
Derby returned to the menu with cold surfaces (627 race frames) and restarted
with a small FIFO and synchronous locks (1074). Stunt and Derby recorded
109471 verified register submissions and 1088539 group checks in complete
reporting intervals without mismatches, rejections or declines.

### 4.4 — Clean player links and verification

The packaged macOS player and the standalone --player-dir build both
exclude checks.cpp, metal_fixtures.cpp and the guest fixture interfaces.
The iOS application uses the same split. A regular macOS --production
build also creates fo2-diagnostics for CPU and Metal checks. The model
reference and offline effects executables remain separate. The game
keeps --check-runtime. Use the following commands for renderer checks.

```sh
python3 scripts/build_macos.py --production
work/production/fo2-diagnostics --metal-check
FO2_RESOURCE_STRESS=1 work/production/fo2-diagnostics --metal-check-memory
FO2_RESOURCE_STRESS=1 FO2_QUEUE_BITS=10 FO2_ASYNC_SURFACE_LOCKS=0 NFSU2_DECODE_THREADS=0 work/production/fo2-diagnostics --metal-check-memory
```

command_producer.inc publishes the native FIFO and pixel_mapping.inc
handles image mappings. The older method adapters in d3d9_render_thread.inc
and d3d9_locks.inc only serve fixtures and the effects compiler. Only the
effects compiler includes d3d9_inventory.h and the lifted DLL's msvcrt
table. The player retains the game's numeric resource and state encodings
and its ordinary virtual calls. The Metal source directory retains its
historical name.

FO2_FRAME_PHASES=1 marks frontend and race frames for the audit runner.
It aligns producer counters with complete 120-frame intervals. These
markers provide no dispatch counts. Use the compiler dependencies,
link map and symbols to check for legacy code. The runner also reads
older inventory logs.

```sh
m=work/target-gates/44/verified
i=work/target-gates/44/ios
python3 scripts/check_host_ownership.py --through 4.4 "$m" "$i"
python3 scripts/check_target_build.py macos "$m"
python3 scripts/check_target_build.py iphone15 "$i"
```

Both ARM64 Metal audits passed. The macOS 13 build had 66 inputs
and the unsigned iOS 17 build had 69. Each included all 43 generated
units and retained 8958 ordinary virtual calls. The compatibility lists
and their user maps were empty. The eight storage and consumer units
passed their header and symbol checks. All 325 caller/provider references
in the original ownership ledger have retired across the two builds.

The production inventory found zero graphics imports and zero legacy
routes in fo2, fo2-diagnostics and fo2-model-reference. The effects
compiler retained 32 routes. The historical FO2_D3DX_TRACE setting and
FO2 D3DX upload log label still let the race runner track native material
loads. It checks prepared objects directly and rejects a nonzero DLL
handle in older traces.

On macOS, --check-runtime passed. The diagnostics executable passed
Metal checks and 32 stress rounds at FIFO capacities 65536 and 1024.
The offline compiler passed its CPU memory checks.

The standalone macOS player passed Derby exit with cold surfaces
(628 race frames), restart with a small FIFO and synchronous surface
locks (1070 race frames), and the garage (65876 singles, zero fallback).
Stunt and Derby recorded 105895 verified register submissions and
1217522 group checks in complete reporting intervals. There were no
mismatches, rejections or declines. Captures showed the career menu
after exit, the arena after restart, Stunt and the car selection screen.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/check_native_races.py --player "$m/fo2" --case derby --transition exit --audit-graphics verified --cold-surfaces
python3 scripts/check_native_races.py --player "$m/fo2" --case derby --transition restart --audit-graphics player --small-fifo --sync-surface-locks
python3 scripts/check_native_races.py --player "$m/fo2" --case stunt --case derby --audit-graphics registers
python3 scripts/check_native_races.py --player "$m/fo2" --case garage --audit-graphics player
```

The Python suite ran 284 tests with 283 passing. The capture comparison
was skipped because a matching raw and prepared pair was unavailable.

### Remaining validation

The iOS 17 result covers compilation, linking and dependency analysis.
Gameplay was exercised on macOS only. Device validation remains open.
The iPhone 6, iPad 4 and Android ports still need complete players
beyond the backend transfer probes.

### 5.1 — Metal dependencies and ARMv7 portability

The 4.4 players still pass their isolation checks. Removing FO2_METAL
from the iOS 17 guest runtime loses 34 functions imported by the game.
The first migration target is the shared producer and its game entry
points. Keep the Metal implementation working throughout the change.

#### Reproduce

Run from the root with freshly built 4.4 standalone players. The optional
legacy argument points to Xcode with the iPhoneOS 15.5 SDK. Omit it for
the modern Apple checks alone.

```sh
m=work/target-gates/44/verified
i=work/target-gates/44/ios
python3 -B scripts/check_target_build.py macos "$m"
python3 -B scripts/check_target_build.py iphone15 "$i"
python3 -B scripts/audit_renderer_portability.py "$i" --macos "$m" \
    --legacy "$LEGACY_DEVELOPER_DIR" --details
```

The audit reads compiler dependency files and pairs undefined symbols
with exports from the nine runtime/d3d9_metal implementation objects.
Each caller, provider and symbol combination counts once. These are
candidate dependencies at object level. Many are normal backend calls.
The target is to remove API knowledge from callers while retaining the
calls that implement drawing.

| Caller | macOS | iOS 17 | Responsibility |
|---|---:|---:|---|
| command_stream | 23 | 24 | Resource operations, queries, race state |
| command_consumer | 12 | 13 | Scene submission, state, pixel transfers, ray scope |
| guest_runtime | 3 | 3 | Material bindings, verification, scene preview |
| display | 3 | 3 | Profile and window view |
| session | 1 | 1 | Open presentation |
| main | 4 | 5 | Notices, debug views, race and benchmark controls |
| ios_host | 0 | 1 | App activity |
| **Total** | **46** | **50** | |

Both trees contain 53 FO2_METAL preprocessor directives across 15 runtime
files outside the Metal implementation. The count includes inactive
branches in files reached by the compiler. Environment names such as
FO2_METAL_SESSION_DIR and references in comments are excluded. This
inventory also excludes files solely included by generated C. Review
guest/arm64_guest.h separately when changing sprite and post hooks.

#### Compile results

The eight shared units are command_stream, guest_runtime, images,
session, geometry, registers, state_input and command_consumer.
Apple controls add main, ios_host and renderer. The ARMv7 run omits
renderer. These are syntax checks using the current iOS build's SDL
headers. Legacy runs require a separate SDK and do not link SDL or video.

| Profile | Shared | Apple | Observed blockers |
|---|---:|---:|---|
| ARM64 iOS 17 Metal | 8/8 | 3/3 | Control passed |
| ARM64 iOS 17 without FO2_METAL | 6/8 | — | Vulkan header and UploadMip |
| ARM64 iOS 12 Metal | 7/8 | 0/3 | Filesystem availability and MetalFX |
| ARMv7 iOS 10 without FO2_METAL or fixed base | 5/8 | 0/2 | Same issues plus crash handling |

The audit reports expected failures and exits unsuccessfully if the
iOS 17 Metal control fails. A successful audit run alone does not
certify a new platform.

- guest/command_stream.cpp includes vertex_formats.h when FO2_METAL
  is absent. This pulls in vulkan/vulkan.h even for GLES. The consumer
  in resource_registry.inc only needs a diagnostic vertex type name.
  Keep format names in shared code and VkFormat mapping in Vulkan.
- guest/images.h hides UploadMip and transfer declarations behind Metal.
  image_queue.h and images.cpp need them on every backend. Audit the
  compressed upload definition and frame readback together.
- guest/guest_runtime.cpp compiles without Metal but loses providers.
  Two temporary iOS 17 objects built with identical options except
  FO2_METAL were compared against imports from all 43 generated objects.
  The 34 missing definitions cover display queries, material and effect
  operations, mesh submission, overlays, frame saving and mip uploads.
  The script prints their names. The outer guard around display.inc
  also encloses unrelated game entry points.
- Symbol presence alone misses disabled behavior. scene_sort.inc returns
  false from nativeRace without Metal. model_resources.inc can enter
  fo2_model_failure while still exporting the expected functions. Review
  scene_capture.inc, model_*.inc and guest_modules.inc together with
  content/apple_assets.h. Split platform file and digest services from
  packed material and model selection.
- guest/scene_commands.inc and render/ray_only_scope.h call Metal by
  name. host/main.cpp and host/ios_host.mm include the Metal activity
  header. Keep app activity, presentation, optional preview and ray
  controls at the backend boundary.
- render/commands.h contains both shared data and renderer diagnostics.
  Shader source, constant layout and entry points need an explicit
  backend contract. render/trace_car_material.h embeds MSL and
  render/water_replacement.h edits shader text. Separate these from
  CPU material data before adding another shader implementation.

#### Legacy Apple findings

The legacy compiler rejects std::filesystem::path before iOS 13 in
guest_runtime.cpp, main.cpp and renderer includes. The iOS host and
renderer import MetalFX headers absent from this SDK. ios/CMakeLists.txt
links MetalFX for device builds and selects Metal sources unconditionally.
An API availability check at runtime cannot repair the missing headers.

GuestMemory already selects a 1 GiB virtual window on 32-bit hosts.
GuestHeaps places both arenas within it. Static assertions for pointer
size, window size and the upper arena bound passed on ARMv7. No device
allocation was attempted. The current Apple fixed mapping requires
64-bit Mach types and the iOS build supplies 0x7000000000. For ARMv7,
omit NFS_FIXED_GUEST_BASE consistently across host and generated code,
retain g_mem_base address translation, and check reservation, stack,
heap and image ranges on device. Keep high dispatch tokens opaque.
guest_runtime.cpp uses an ARM64 frame pointer field and the fixed base
in its crash handler. ios_host.mm also logs the fixed base.

42 of 43 generated C units passed ARMv7 syntax checks. The legacy
compiler rejected six declarations immediately after labels in the
observed recomp_0010.c. The same issue reproduced on ARM64 iOS 12.
A temporary copy with a null statement after L_004C9D3A and L_004CA343
passed both targets. Fix the camera and projector templates in
scripts/refresh_guest_hooks.py and test repeated regeneration. The
checked-in generator and game code were unchanged during this audit.

#### Plan after 5.1

| Step | Work | Acceptance |
|---|---|---|
| 5.2 | Decouple guest entry points, images, vertex names and scene selection from FO2_METAL | All eight shared units compile without GPU SDK includes, all 34 providers retained, model and scene behavior covered |
| 5.3 | Separate resource ownership and shader data from API implementations using render/backend.h and existing storage types | CPU storage and lifetime tests pass without Metal, MSL generation isolated |
| 5.4 | Move race state, ray scope, presentation and optional preview controls behind the backend interface | Shared producer and consumer link against a test backend, no Metal-specific entry points |
| 5.5 | Extend render/capabilities.h and define format, depth, instancing, shader and memory limits | Profile tests select supported paths for modern Metal, legacy Metal, GLES 2 and Vulkan |
| 5.6 | Split platform services and source lists, fix legacy C templates, dynamic base and crash handling | 43/43 generated units on legacy Clang, legacy host probes compile, foreign SDK dependencies rejected |
| 5.7 | Repeat 4.4 link audits, CPU checks, gameplay captures and lifecycle tests | Clean Apple players and matching behavior against the Metal reference |

Full legacy Apple and Android players and physical device validation
remain later milestones. No Android execution was inferred from the
Apple probes.

### 5.2 — Shared game entry points, images and scene selection

The standalone macOS player and the iOS app compile the shared units
without FO2_METAL. The macOS build keeps this define on host/main.cpp
for developer hotkeys. FO2_OFFCAMERA_SCENE separately enables the
desktop off-camera collection path. The generated mesh wrappers use
FO2_SPRITE_BATCHES on their selected translation units.

- The guest runtime exports display, material, effect, mesh and image
  operations independently of graphics API selection. The Apple asset
  service still supplies packed content, including the direct model
  builder, texture paths and material cache.
- Scene sorting, scene capture and the command producer use the existing
  threaded runtime and native player settings. The command queue, bitmap
  access, UploadMip and compressed startup uploads have no Metal guard.
- Vertex diagnostics use the local numeric type names. The producer no
  longer pulls in the Vulkan format table on builds without Metal.

The portability audit checks the transitive dependency files for all
eight shared units in both player builds and in the compile probes.
It rejects GPU SDK and implementation headers. It also rejects Metal
preprocessor guards in the shared player inputs. Both modern profiles
must compile. The legacy runs continue to report outstanding issues.

The 34 lost hooks from 5.1 are pinned independently of the Metal control.
The check requires generated callers as well as definitions. It also
checks all other generated imports supplied by the control guest runtime.

```sh
m=work/target-gates/52/verified
i=work/target-gates/52/ios
python3 scripts/check_host_ownership.py --through 4.4 "$m" "$i"
python3 scripts/check_target_build.py macos "$m"
python3 scripts/check_target_build.py iphone15 "$i"
python3 scripts/audit_renderer_portability.py "$i" --macos "$m" --legacy "$LEGACY_DEVELOPER_DIR"
```

The Python suite ran 286 tests. 285 passed and one comparison lacked a
matching raw/prepared capture pair. The model constructor, image and
command tests now compile without FO2_METAL.

The macOS game passed --check-runtime and both Derby transitions
(619 race frames on cold exit, 1062 on small-FIFO restart with
synchronous locks). Captures showed the career menu and the restarted
race. A separate Derby run with --audit-loops --audit-graphics player
passed the native scene checks over 1067 race frames. The garage
recorded 65898 singles with zero fallback. The Stunt and Derby register
runs recorded 100992 verified submissions and 1065942 group checks in
complete reporting intervals with zero mismatches, rejections or declines.

The Impact reference run compared 60 streams and 415 surface objects
across a run with 18 prepared model files. The diagnostics executable
passed Metal and 32 stress rounds at both FIFO sizes. The effects
compiler passed its memory checks. To repeat the additional runs after
building the production tools, use the following commands.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/check_native_races.py --player "$m/fo2" --case derby --audit-graphics player --audit-loops
python3 scripts/check_native_races.py --player work/production/fo2 --case impact --verify-content --audit-graphics verified
```

#### Results

The clean macOS 13 player and unsigned iOS 17 application both built
and passed the 4.4 target and ownership audits. There is one remaining
FO2_METAL directive in host/main.cpp and none in the shared inputs.
The no-Metal guest runtime retained all 75 functions imported from the
control by the generated objects, including all 34 hooks from 5.1.
The Derby scene audit recorded 103967 direct groups out of 103967.
Impact also matched 95 materials and 786 hierarchy records.

| Syntax profile | 5.1 | 5.2 |
|---|---:|---:|
| iOS 17 Metal control | 11/11 | 11/11 |
| iOS 17 shared without FO2_METAL | 6/8 | 8/8 |
| iOS 12 Metal | 7/11 | 7/11 |
| ARMv7 iOS 10 without FO2_METAL | 5/10 | 7/10 |

The ARMv7 producer and image units now compile. The legacy profiles
still need the filesystem, MetalFX, ARMv7 crash handling and generated
C fixes recorded in 5.1. Generated ARMv7 C remains at 42/43. No mobile
device was run. Gameplay evidence is from macOS.

The 46 macOS and 50 iOS object reference matches are unchanged. Both
full players still use Metal. Resource ownership and shader data are
next in 5.3. Race state, ray controls and preview entry points remain
for 5.4. Apple asset services remain platform-specific until 5.6.

### 5.3 — Resource lifetime and shader data

Shared images, buffers and shaders hold distinct typed slots in
`render/backend_storage.h`. The backend defines the allocation types
and their destruction. Copying a CPU description starts with an empty
slot, moving transfers the allocation, and retaining the resource in
a queued draw keeps the allocation alive. Image views also retain
their parent. The CPU test supplies its own types without GPU headers.

Shared shader records retain opaque immutable code and metadata.
`d3d9_metal/shader_code.h` publishes MSL, computes the source hash and
linear-position flag once, and clears cached allocations and variants
when replacing code. Live tracing reads the flag. Material, reflection,
capture, car and water shader generation now lives in the Metal tree.
CPU parameters and math remain shared. Boundary tests check the shared
headers for MSL and cover code replacement and position classification.

The Python suite passed 287 tests. One comparison lacked a real paired
raw and prepared capture and was skipped. The macOS GPU compiled all
87 captured shaders and eight fixed-function programs. Adapter, memory
stress with both FIFO sizes, ray tracing and water checks passed.

The macOS player passed Derby exit with cold surfaces and restart
with the small FIFO and synchronous surface locks. Stunt and Derby
register comparisons logged 105917 verifications and 1216956 group
checks with zero mismatches or rejections. Impact matched 18 prepared
models, 786 hierarchy records and 95 materials. Garage passed and the
Derby scene audit recorded 77320 direct groups out of 77320.

The macOS player and unsigned iOS build passed the 4.4 ownership and
backend isolation audits. Both players still use Metal. The iOS 17
syntax controls passed 11/11 with Metal and 8/8 for shared units
without Metal, retaining all 75 generated imports. The older probes
remain at 7/11 for iOS 12, 7/10 for ARMv7 iOS 10 and 42/43 for ARMv7
generated C. These failures remain tracked in 5.6. No mobile device
was run.

Next, 5.4 moves race state, ray controls, presentation and optional
preview entry points behind the backend interface.

### 5.4 — Backend controls and queued presentation

The selected backend now supplies an immutable `BackendControls` table
before a window or session exists. The host publishes race transitions.
The producer can publish visibility before the first scene packet if
the game outruns the host poll. A hidden packet cannot clear a race.
The iOS lifecycle uses the same interface to drain and gate the GPU.

Debug and water readiness, race benchmarking, diagnostic marks, water
and reflection toggles and synchronous scene preview are optional.
The host checks availability before invoking them. The backend owns
its diagnostic arguments and the fixture implementations. The clean
player still rejects unsupported diagnostic commands without linking
fixtures. The existing session and `CommandContext` interface continues
to handle presentation reset and ordered frame delivery.

The worker now applies the queued ray tag through a shared thread-local
scope with nested restoration and invalid tags mapped to zero. Metal
reads this scope without a callback from the consumer. The portability
audit rejects direct imports of the old backend controls and conditional
FO2_METAL directives outside the backend.

The CPU integration test links the production command stream and
consumer with a test backend and minimal host and guest callbacks.
The linker discards unused guest functions. The test starts the worker,
presents two frames with distinct ray tags, checks race publication,
missing preview support, suspension, reset and shutdown. It does not
link the whole game or emulate GPU execution.

The suite passed 289 tests with one skipped for a missing paired
capture. The macOS developer build passed GPU adapter checks, water
ray tracing and compilation of 87 captured and eight generated shaders.
Production diagnostics passed 32 memory stress rounds each at FIFO
sizes 65536 and 1024. The clean player rejected the fixture, shader
and ray diagnostics with exit code 2 as expected.

Impact, Derby exit with cold surfaces, restart with the small FIFO and
synchronous locks, Stunt and Garage passed on macOS. Derby and Stunt
reported 105771 verified submissions and 1216444 group checks with
zero register mismatches or rejections.
The separate Derby scene audit recorded 66659 direct groups out of
66659. Gameplay checks used macOS only.

The macOS and unsigned iOS players passed backend isolation and
`check_host_ownership.py --through 5.4`. The latter now checks that
the consumer and scene implementation share the ray tag, the renderer
exports the controls and the old setter is gone. All 12 ownership
tests passed after adding this check. Use the earlier 4.4 profile only
for historical builds that still exported the setter.

Neither player has an FO2_METAL directive outside the backend or a
direct import of the retired controls. Object reference matches fell
from 46 to 43 on macOS and from 50 to 46 on iOS. Both players still
use Metal. The iOS 17 probes passed 11/11 with Metal and 8/8 without
Metal, retaining all 75 generated imports. The older probes are
unchanged at 7/11 for iOS 12, 7/10 for ARMv7 iOS 10 and 42/43 for
generated ARMv7 C. No physical device was tested.

Next, 5.5 defines capability limits and tests profile selection for
modern Metal, legacy Metal, GLES 2 and Vulkan.

### 5.5 — Renderer profiles and resource limits

`render/capabilities.h` defines four engine policies. These values
are initial ceilings, not measured hardware limits. A backend can
intersect the policy with device reports using `constrainedBy`.
An absent depth format stays unavailable. A missing instancing budget
limits the batch to one draw. The shader selector tests the supplied
full and reduced requirements and rejects both when neither fits.
The caller must supply an actual shader for the selected path.

| Profile | Max texture side | Texture budget | Depth candidates | Attributes / samplers | Vertex / fragment constants in bytes | Instance bytes |
|---|---:|---:|---|---:|---:|---:|
| Modern Metal | 16384 | 512 MiB | D32F, D32FS8 | 16 / 16 | 65536 / 65536 | 4095 |
| Legacy Metal | 8192 | 128 MiB | D32F, D32FS8 | 16 / 16 | 16384 / 16384 | 4095 |
| GLES 2 | 2048 | 64 MiB | D16 | 8 / 8 | 2048 / 256 | 0 |
| Vulkan | 4096 | 256 MiB | D16, D24S8, D32F, D32FS8 | 16 / 16 | 16384 / 16384 | 4095 |

Depth selection never silently drops requested stencil. Vulkan depth
candidates require device confirmation. Compressed textures still
require both backend support and a cooked asset. CPU inspection retains
RGBA. The session texture budget is reported to the game and is not
a physical VRAM measurement or a residency manager. The per-buffer
allocation limit comes separately from the device.

The Metal player selects legacy policy for an iOS deployment target
below 13 and modern policy otherwise. Its logical display retains the
2048 texture limit for guest compatibility. Session and fixture budgets
come from the profile. The renderer checks dimensions, depth formats,
vertex slots, fragment samplers, constant sizes, buffer allocations and
aligned uniform pages. Scene, shadow and motion batches respect the
instance data limit. A 208-byte scene record still allows 19 instances
on Metal. The GLES 2 profile flushes each record separately.

The CPU tests cover all four profiles, narrower device limits, missing
capabilities, shader fallback and rejection, depth and stencil, buffer
sizes at the 32-bit boundary, texture variants and actual batch flushes.
The portability audit compiles profile assertions for iOS 12 and 17
and syntax-checks the portable test for ARMv7 iOS 10.

The suite passed 291 tests and skipped one comparison for a missing
raw and prepared capture pair. The macOS developer checks passed GPU
adapter and water tests and compiled 87 captured and eight generated
shaders. Memory stress passed 32 rounds each with FIFO sizes 65536
and 1024. Impact, Derby exit and restart, Stunt and Garage passed.
Derby and Stunt recorded 101326 verified submissions and 1087353
group checks with no register mismatches or rejections. The Derby
scene audit recorded 108921 direct groups out of 108921.

Both the macOS and unsigned iOS players passed ownership and backend
isolation audits. There were no FO2_METAL directives outside the
backend. Reference matches remained at 43 and 46. The iOS 17 probes
passed 11/11 with Metal and 8/8 without Metal. All 75 imports were
retained. Legacy probes remain at 7/11 for iOS 12, 7/10 for ARMv7
and 42/43 generated ARMv7 C units. Gameplay ran on macOS only.
The policies do not implement GLES 2 or Vulkan players. The mobile
budgets need validation on physical devices.

Next, 5.6 separates platform services and source lists and addresses
legacy C generation, dynamic memory base and crash handling.

### 5.6 — Platform services, source selection and legacy Apple checks

The iOS build selects renderer sources, frameworks and the guest memory
definition in `ios/Renderer.cmake`. ARM64 uses the same fixed address in
host and guest. ARMv7 selects GLES 2 and a dynamic guest base. Without a
GLES 2 implementation configuration stops before adding Metal sources.
The ARMv7 crash report keeps PC and LR and skips ARM64 frame decoding.
The audit checks the 1 GiB layout and compiles an address translation
probe that imports g_mem_base.

The platform file layer uses POSIX on legacy iOS. The asset reader uses
a digest provider with CommonCrypto on Apple. The tests cover guest path
resolution, symlinks, save migration and exact zlib stream consumption.
Legacy iOS avoids MetalFX, ray tracing and unsupported texture formats.
The iOS host has fallbacks for windows, safe areas and touch editing.

The hook generator inserts an empty statement after lifted labels before
camera and projector declarations. Regenerating recomp_0010.c twice from
a copy without these six statements reproduced the updated file byte for
byte. Both legacy compilers accepted all 43 generated C units.

| Target | Shared and host/backend units | Generated C syntax |
|---|---:|---:|
| iOS 17 Metal | 21/21 | Full unsigned build |
| iOS 17 shared without Metal | 8/8 | 75 generated imports retained |
| iOS 12 Metal | 21/21 | 43/43 |
| ARMv7 iOS 10 without Metal | 12/12 | 43/43 |

The expanded legacy checks compile object files and reject unavailable
API uses and foreign dependencies. UIKit can transitively expose Metal
declarations through CoreVideo. The ARMv7 host objects import no Metal
symbols. The shared renderer still rejects GPU headers outright.
The macOS and iOS 17 players passed isolation and ownership checks with
zero retired links. The legacy checks do not establish that a full
player links or runs on either older device. No physical device was run.

The suite passed 294 tests with one missing raw/prepared capture pair
skipped. Developer GPU checks compiled 87 captured and eight generated
shaders. Resource stress passed 32 rounds at FIFO sizes 65536 and 1024.
The initial macOS gameplay checks passed restart, Stunt, Garage and
the Derby scene audit. After the interrupted run, startup timeouts
were rechecked with separate runs. Derby exit passed on the final
standalone player and Impact passed with the production reference
player, checking 18 prepared models and 149 RGBA uploads.

Next, 5.7 repeats link, CPU, gameplay and lifecycle checks on the final
players and compares against the Metal reference.

### 5.7 — Final architecture and Metal regression audit

Repeated the 4.4 checks on the final 5.6 macOS player and unsigned
iOS 17 build. The runtime sources were unchanged. The ownership command
uses the 5.4 ledger because it also checks retirement of the ray setter.

| Check | macOS | iOS 17 |
|---|---:|---:|
| Linked source units | 66 | 69 |
| Ordinary virtual calls | 8958 | 8958 |
| Remaining edges from the original ownership ledger | 0 | 0 |
| FO2_METAL directives outside the backend | 0 | 0 |
| Caller, provider and symbol matches | 43 | 46 |

All 325 historical links remain retired. The current backend references
are unchanged from 5.6. Inventory found zero game graphics imports and
zero legacy routes in the player, diagnostics and model reference.
The separate effects compiler retains 32 routes.

Both legacy targets passed syntax checks for 43/43 generated C units.
The audit compiled all 21 iOS 12 Metal and 12 ARMv7 iOS 10 non-Metal
objects. The iOS 17 probes passed 21/21 with Metal and 8/8 without,
retaining 75 guest imports. This verifies compilation and dependencies.
Only the modern Metal players were linked. Physical iOS lifecycle and
memory behavior remain unverified.

The full suite passed 294 tests and skipped one missing raw/prepared
trace capture pair. The runtime and effects CPU checks passed. Metal
diagnostics covered partial session startup, worker failure, restart,
ordered shutdown, presentation loss and retry, reset and resource
retirement. Resource stress passed 32 rounds each with FIFO capacities
65536 and 1024. The GPU compiled all 87 captured and eight generated
shaders.

The standalone player passed cold-surface exit (627 Derby race frames)
and small-FIFO restart with synchronous surface locks (1064 frames).
Stunt and Derby recorded 105768 verified register submissions and
1211621 group checks in complete reporting intervals. Mismatches,
rejections and declines were all zero.
The garage recorded 60296 frontend singles with zero fallback.

The local report at `work/target-gates/57/compare.html` pairs 29 macOS
captures by scenario and ordinal with their archived 4.4 Metal frames.
Each pair includes the source frame numbers and full-frame mean absolute
RGB channel difference on a 0–255 scale. The first garage capture matched
exactly. The final garage, career menu and Stunt captures measured
0.0705, 0.8072 and 1.4105 respectively. Derby starts vary in opponent
selection, grid placement and camera position. Differences reached
28.7333 after restart. These runs establish matching transitions, scene
content and rendering checks, not pixel equality for a fixed simulation.

The separate Derby loop audit reported 77038 direct groups out of
77038. Impact ran with the production reference executable available.
It verified 18 prepared models and 149 RGBA uploads. All scenario
reports had empty failure lists.

Stage 5 closes the shared renderer and portability audit. The current
players use Metal. The next implementation work is a complete legacy
Metal player, an actual GLES 2 backend for ARMv7 and Vulkan for Android.

## 6.3–6.5  macOS Metal pass profiling and SSR

Build a production macOS player and use the same content packs for both runs.
Run one scenario at a time. This example enables SSR without collecting the
full graph inventory.

```sh
python3 scripts/check_native_races.py --case rocket --profile --profile-size 1920x1080 --profile-cap 120 --profile-ssr --profile-passes --texture-memory lazy
```

The Metal backend on macOS samples every tenth frame with stage-boundary
timestamps. Each command buffer owns up to 128 render encoders' samples.
Completion callbacks resolve them asynchronously. No extra commit or GPU
wait is required. Unsupported counters, failed resolves, invalid timestamps
and truncated passes fail the profiling check. The normal player leaves
sampling disabled. The iOS build excludes the counter code.

The per-scenario profile.json reports milliseconds. After the same warmup
and complete racing-frame checks as the main report, it groups repeated
encoders by label within each frame and gives the median and p95 over
frames containing that label. Vertex and fragment intervals can overlap.
Do not add them to estimate frame duration. Blits, compute and internal
MetalFX work are outside these render encoder measurements. Omit
`--profile-passes` for the overall comparison.

### SSR

The full-resolution compositor reconstructs a reflection from four
lower-resolution taps. A clamped gather reads their alpha values before
the depth, normal and receiver tests. If all four are zero, any accepted
subset has zero confidence. Returning zero then skips those tests without
changing the grid, ray count or filtering of nonempty footprints.

In Rocket at 1920×1080 with SSR and SMAA, median fragment time for
`ssr-composite` went from 1.177 ms (155 frames) to 0.562 ms (154).
HDR scene rendering was the largest group at 2.476 and 2.165 ms.
These are separate runs on one Mac. GPU clocks were not controlled. A temporary
comparison player replayed the previous compositor into a second RGBA8
target using the same inputs during inspection. Seven Rocket captures and
one Stunt capture matched byte for byte. Stunt had the water layer bound.
This checks the SSR composite only. Other reflection modes and mobile
hardware still need separate validation.

Two pairs without stage counters gave the following results. The first
pair overlapped CPU test compilation. The second ran in reverse order
without that work. The scenario also captures frames during play.

| Rocket | FPS | GPU median / p95 (ms) | peak RSS (MiB) |
| --- | ---: | ---: | ---: |
| Original 1 | 96.3 | 7.56 / 8.71 | 1091.66 |
| Optimized 1 | 96.7 | 7.84 / 8.80 | 1088.05 |
| Original 2 | 96.7 | 7.77 / 8.65 | 1090.27 |
| Optimized 2 | 89.5 | 6.78 / 9.27 | 1090.19 |

The last run recorded 1009 ms acquiring a drawable on capture frame
2351, followed by a 1012 ms game interval. Its cause is unresolved.
These runs show a cheaper SSR pass but no consistent overall FPS gain.
Peak RSS alone cannot establish long-term memory stability. Separate
capture and timing runs before investigating the HDR group and repeat
on hardware before drawing conclusions about heat or sustained FPS.

## 6.6  Separate presentation stalls from screenshot readbacks

The macOS race runner now suppresses screenshot callbacks during
`--profile`. The presentation queue consumes requests before constructing
the frame graph. This keeps reset, fade and driving inputs active and
skips both pixel readback and SSR inspection. Ordinary gameplay and
non-profiled captures keep their previous behavior. Rebuild the player
before using these options.

```sh
python3 scripts/check_native_races.py --case rocket --profile --profile-size 1920x1080 --profile-cap 120 --profile-ssr
```

Append `--profile-capture` for a separate diagnostic run with synchronous
screenshots. Layer capture during profiling also requires this flag.
The runner checks for unexpected screenshots or SSR inspection output in
a timing run. The diagnostic run must actually save screenshots.

In profile.json, capture.measured_ms includes the readback and capture
callback after warmup. The presentation section tracks every logged
layer acquisition after warmup, including transitions and frames without
complete GPU timings. It records misses, waits of at least 25 ms and the
longest wait, with the following game interval when available. Legacy
logs lack acquisition status and contribute to the unknown count.
The existing racing-only CPU/GPU summary keeps its original sample set.

The archived stall log now reports a 1009.349 ms wait on frame 2351
(racing=0) and a 1011.915 ms interval on frame 2352. Screenshot numbering
uses the previous published frame count. A file named frame-2351.ppm
therefore belongs to presentation 2352. Its name alone cannot establish
that screenshot work caused the earlier drawable wait.

Three sequential Rocket runs on the same macOS player, 1920×1080 with
SSR and a cap of 120, produced the following results after warmup.

| Run | FPS | Racing intervals over 25 ms | Drawable attempts | Longest wait (ms) |
| --- | ---: | ---: | ---: | ---: |
| Timing only | 100.0 | 0 | 1621 | 0.487 |
| Capture enabled | 96.7 | 6 | 1568 | 14.133 |
| Timing only | 100.0 | 0 | 1627 | 5.061 |

All 4816 acquisitions succeeded. Six of eleven captures occurred during
measurement. They took 134–145 ms each and all six following game
intervals lasted 135–148 ms. The two timing runs produced no screenshots.
These results isolate recurring readback stalls. The one-second drawable
stall did not recur and its cause remains open. Use timing-only profiles
for the HDR investigation and separate captures for visual comparisons.

## 6.7  Keep HDR masks attached between compatible draws

Rocket frequently alternated scene geometry writing both masks with
linear draws writing only the material or just the scene color. Closing
the encoder at every switch forced repeated stores and loads of the
full-resolution attachments.

For an open unified HDR pass, the Metal renderer now retains compatible
attachments and uses a pipeline with writes disabled for each unused
mask. Their formats participate in the pipeline cache key. Draw order,
shader outputs, depth and stencil rules stay unchanged. Sampled depth,
a different material target and active MetalFX keep their previous paths.

The profiler groups the physical layouts under hdr-color, hdr-material
and hdr-masks. The hdr row aggregates these within each sampled frame
before taking percentiles. Use the 6.3 command with --profile-passes.
The encoder counts below are for HDR geometry only.

| macOS 1920×1080 SSR | Median encoders | Vertex ms | Fragment ms |
| --- | ---: | ---: | ---: |
| Rocket before | 45 | 0.947 | 2.695 |
| Rocket after | 1 | 0.335 | 1.696 |
| Stunt before | 37 | 0.959 | 2.403 |
| Stunt after | 2 | 0.588 | 1.556 |

The four Rocket timing runs without captures or pass counters reached
100 FPS in both orders. Median render thread CPU time was 2.393 and
2.454 ms before, 2.037 and 2.009 ms after. Median whole-frame GPU time
was 6.57 and 7.00 ms before, 7.96 and 6.15 ms after. Only the HDR stage
and render thread improvements were consistent. These are desktop
measurements. Retest sustained performance on iPhone separately.

The final Rocket graph audit with Metal API Validation checked 2689 frame
plans. The standalone GPU test verifies the pipeline cache distinction,
masked writes, untouched pixels and HDR color after switching pipelines.

```sh
clang++ -fobjc-arc -std=c++17 -framework Metal -framework Foundation tests/hdr_masks_check.mm -o /tmp/fo2-hdr-masks
MTL_DEBUG_LAYER=1 /tmp/fo2-hdr-masks
```

Separate Stunt launches captured the starting scene nine frames apart
and differed by a mean 2.001 levels per 8-bit composite channel. To
reduce timing differences, a temporary player alternated the original
and merged paths on frames 1200 through 1205 of one stationary Stunt
run. The opaque depth, raw material RGB, reflection strength and water
normal/coverage dumps matched byte for byte. Adjacent composite images
differed by a mean 0.0058 to 0.0099 levels per channel. Same-mode frames
two steps apart differed by 0.0034 to 0.0092. This does not establish
bit-identical final color.

## 6.8  Physical iPhone 15 Pro, first lap

Release build 116 updated FlatOut 2 Test in place. The normal save
directory matched the backup byte for byte after the run. The isolated
default auto-race used the local bot driver, SSR, SMAA, 1920×1080, a 60 FPS
cap and three drawables. Low Power Mode was off. The phone was connected
to power. Instruments recorded Activity Monitor and thermal intervals.

The comparison uses archived build 115 SMAA and one run of 116. Use the
first return crossing from Z >= -62 to Z < -62 with X between 300 and
415 after 4500 bot updates. The test stops at that crossing, without
changing the game's race rules. Include complete 120-frame windows after
readiness with the nearest pilot sample before that crossing. Compute FPS
as total frames divided by total window duration. The windows span 79.54
and 74.28 seconds. Different grid positions and traffic preclude an
identical replay.

| First lap metric | 115 | 116 |
| --- | ---: | ---: |
| Mean FPS | 49.78 | 59.78 |
| Lowest 120-frame FPS | 27.1 | 56.5 |
| Last five windows FPS | 34.25 | 60.00 |
| Time in windows below 50 FPS | 35.5% | 0% |
| Last thermal state | Serious | Fair |
| Peak process footprint in measured windows, MiB | 1046.6 | 1058.3 |
| Final footprint, MiB | 998.6 | 1023.0 |

The separate built-in 20-second benchmark measured 14.98 vs 12.97 ms
per GPU submission. Median total passes/frame fell from 60.65 to 24.05
in 300-frame Metal reports starting at frame 2700 through the final full
window. Both runs started Nominal and reached Fair. Build 116 reached
Fair earlier, around 21 seconds into the measured windows versus 24.
It stayed there through the crossing. A single lap cannot establish
sustained thermal behavior or rule out leaks. TAA and MetalFX were
outside this comparison. Local measurements are in work/ios/device/lap116.

### Build 116 anti-aliasing comparison

One physical iPhone 15 Pro lap per mode, using the same crossing and
120-frame windows as above. The existing SMAA lap is the baseline. The
TAA and MetalFX launches selected the mode via the process environment.
The renderer counters confirm exclusive use of each requested mode.
All runs targeted 1920×1080 at 60 FPS with SSR and low power mode off.
MetalFX upscaled a 1280×720 scene. The HUD remained full resolution.

| Mode | Mean FPS | Worst 120 frames | Time below 50 FPS | Median passes/frame | Peak MiB | Thermal range |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| SMAA | 59.78 | 56.5 | 0% | 24.05 | 1058 | Nominal to Fair |
| TAA | 55.18 | 40.6 | 17.6% | 23.95 | 1117 | Fair to Serious |
| MetalFX | 46.38 | 37.2 | 73.5% | 65.85 | 1206 | Fair to Serious |

TAA reached Serious after about 56 seconds and MetalFX after 38 seconds.
The starting thermal states, traffic and lap lengths differed. Use SMAA
for the current 60 FPS target. Before attributing the MetalFX cost to
the scaler, investigate encoder breaks on the smaller material and
vehicle attachments. Stage 6.7 currently excludes active MetalFX.
Local results and the graph are in work/ios/device/lap116/aa-comparison.json
and aa-lap.svg. Both test processes stopped after the first crossing.
The original save directory still matched the pre-test backup.

## 6.9  MetalFX HDR masks

Linear material draws now map the logical full-resolution mask to the
same reduced attachment as the scene geometry. Reuse requires initialized
MetalFX masks, matching depth and both active attachments. Masked writes
preserve vehicle data and, for color-only draws, material data. The
existing full-resolution restore still runs before SSR and the HUD.

On Mac in Rocket at 1080p with SSR, enabling reuse alone left 42 median
HDR encoders. Mapping the material writes reduced that to one across
162 sampled frames. Median HDR fragment time fell from 1.152 to 0.810 ms.
The iPhone build containing both changes is 118.

## 6.10  Temporal cost

The TAA shader reuses the center color, clamps the four neighborhood
bounds once and computes speed only for accepted history. It keeps all
nine samples, the depth rejection and the half-float history. Four
synthetic 1080p comparisons on Mac found at most one 8-bit level of
display difference and 0.0004883 history difference. Timings overlapped.

The cold build 116 TAA repeat averaged 54.67 FPS. Median GPU time per
submission rose from 13.41 ms in Nominal windows to 27.09 ms in Serious
windows, while CPU draw encoding stayed below 1.7 ms at the median.
Windows use the nearest 300-frame report. Traffic, thermal state and
track position vary together. This does not isolate a shader bottleneck.

Use the same player and replace metalfx with taa or smaa for comparisons.
The profile records AA counters and rejects fallback or missing data.

```sh
python3 scripts/check_native_races.py --player "$PLAYER" --case rocket \
  --profile --profile-size 1920x1080 --profile-passes --profile-ssr \
  --profile-aa metalfx --profile-cap 120
```

On the final Mac player the three SMAA fragment stage medians summed
to 0.416 ms. TAA measured 0.313 ms plus 0.075 ms camera and 0.035 ms
object motion. These sums omit vertex work, overlap and memory traffic.
They cannot predict sustained phone performance.

## 6.11  Cold phone comparison

Build 118, iPhone 15 Pro, one autopilot lap per mode using the 6.8
crossing and 120-frame windows. All three started Nominal with Low Power
Mode off. The phone cooled to Nominal between runs. Counters confirmed
each mode. All three reached Serious and stopped at the first return.

| Mode in run order | Mean FPS | Worst window FPS | Time below 50 FPS | Median passes/frame | Seconds to Serious |
| --- | ---: | ---: | ---: | ---: | ---: |
| MetalFX | 52.94 | 40.9 | 44.8% | 23.70 | 65.2 |
| TAA | 56.61 | 39.0 | 10.9% | 24.25 | 54.3 |
| SMAA | 58.49 | 45.1 | 6.8% | 24.45 | 65.4 |

Keep SMAA as default. MetalFX dropped from 65.85 to 23.70 passes per
frame versus 116. The earlier MetalFX start was warmer and traffic
varies, so FPS changes cannot be attributed solely to the renderer.
Results are in work/ios/device/lap118/aa-comparison.json.

## 6.13  SSR and post-processing

The SSR march checks sky and negative depth deltas before fetching car
or water masks. Both a rejected sample and a sample in front of the
surface advance the ray with a negative previous delta. The 48-step
budget, refinement, reflection grid and output resolution are unchanged.
The compositor returns the original RGBA on dry misses. Water still
needs shoreline filtering and refraction on misses. Inspection shaders
still compute the overlay and water masks. Indirect lighting reuses the
rounded axial and diagonal radii across the same eight neighbors.

A temporary Mac player alternated reference and candidate shaders in
ten-frame blocks during Rocket at 1920×1080 with SMAA and SSR. After
readiness plus 120 frames, 78 adjacent sample pairs were available.
The median ratios of candidate to reference fragment time were 0.950
for SSR, 0.724 for compositing and 0.987 for HDR resolve. For the sum
of the three fragment stages the ratio was 0.890, with 63 faster pairs.
The unchanged HDR geometry control measured 1.006. Samples ten frames
apart can differ in content. These timings do not predict phone FPS.

Metal API Validation with FO2_DEBUG_VIEW=ssr and --metal-check passed
the water, reflection, HUD and empty-hit tests. Local logs and sampled
frames are under work/profile613 (ab3.run and dev.run). Device performance
and sustained heat remain unmeasured for this revision.

## 6.14  Four laps on iPhone 15 Pro

Build 119, isolated auto-race with the local bot driver, SSR, SMAA,
1920×1080 at 60 FPS. Count four start line crossings at least 4500 bot
updates apart. The test stopped at the fourth crossing. Complete 120-frame
windows covered 297.8 seconds at 52.78 FPS, with 36.7% of time in windows
below 50 FPS. Thermal state went from Nominal to Fair at 21 seconds and
Serious at 56 seconds and stayed there through the finish.

| Lap | Mean FPS | Lowest 120-frame FPS | Median footprint MiB |
| --- | ---: | ---: | ---: |
| 1 | 58.82 | 48.7 | 1014.2 |
| 2 | 53.13 | 43.7 | 1015.0 |
| 3 | 51.05 | 40.9 | 1015.2 |
| 4 | 46.71 | 34.0 | 1015.6 |

Peak footprint was 1089.4 MiB at the beginning, final 1018.3 MiB.
A 1.4 MiB rise in lap medians does not establish or exclude a slow leak.
Battery percentage was unavailable. Raw logs and Instruments data are
in work/ios/device/lap119.

## 6.15  Power Profiler on iPhone 15 Pro

Build 119 repeated 6.14 with Activity Monitor and Power Profiler after
cooling to Nominal. During 287.6 seconds of complete race windows the
game averaged 50.5 FPS. Serious began around 54 seconds and Critical
around 269 seconds. The test stopped after the fourth crossing.

Time-weighted mean process impact scores were GPU 17.25, CPU 3.45,
display 2.06, networking 0. Integrate each subsystem independently over
its sample intervals clipped to the race, skipping absent values. GPU
impact led on every lap. These scores are comparable on the same device
and are neither watts nor fractions of total heat. Charging and other
processes are outside the game's scores. See work/ios/device/power119.

Further GPU pass profiling on iPhone 15 Pro is deferred.

## 7.1  iPhone 6 full player build

The arm64 iOS 12 player and memory probe linked with Xcode 13.4.1.
The legacy player has its own output directory and VP3 build. The link
audit verified 43 generated units, Metal without MetalFX, and no legacy
graphics ABI dependencies. The prepared content pack with a 64-pixel
mip limit is about 129 MiB. See ios/README.md for reproduction.

## 7.2  iPhone 6 device validation (in progress)

On iPhone7,2 with iOS 12.5.7, all 4 GiB probe attempts failed with
KERN_NO_SPACE, including VM_FLAGS_ANYWHERE. The dynamic 768 MiB layout
passed guest memory and heap tests on the same device (805306368 bytes).
The iOS 12 player uses that layout. The iOS 17 and ARMv7 profiles retain
their existing memory models.

Installed as FO2 Metal alongside the existing app. The launcher reported
iOS 12.5.7, Apple A8 GPU and the dynamic 768 MiB layout. Both the player
and probe schemes built. The platform and backend isolation audits passed.

The first 1024×576 VP3 frame decoded and the pipeline compiled. The A8
encoder then threw APINotSupported in Renderer::draw at the indexed
baseVertex/baseInstance selector. The legacy path now uses instanceCount
alone and applies any remaining base after stream slicing to a 32-bit
index upload. tests/metal_legacy_indices_check.cpp checks signed offsets,
strip restarts and overflow. The rebuilt iOS 12 binary excludes the
unsupported selector.

The next run passed the first draw but iOS terminated the process at
166656 pages of 4096 bytes (651 MiB, Jetsam per-process-limit). With a
private compact archive (34 Vorbis tracks and 2311 DDS textures) the
player reached frame 600, with 30 FPS in both most recent 120-frame
intervals. RSS at that sample was about 352 MiB. RSS is not Jetsam footprint.
See ios/README.md for the build option.

The 256-pixel archive still hit the 651 MiB limit during the first
race frame. Returning unused whole pages of large heap blocks lowered
menu RSS but did not solve this on its own. The iPhone 6 test now uses
a 128-pixel archive (2412 reduced textures, 38.1 MiB plus 75.2 MiB music).
The 640×360 experiment faulted at guest address 4 during startup and was
reverted. The cause of that separate fault remains unverified.

The one-shot USB test uses the same scenario seed as iOS 17. With shadows
disabled at 960×540, SMAA, 30 FPS cap, SSR off, the default race reached
ready at frame 1099 and the local AI drove past frame 1800. Recent 120-frame
intervals measured 16.0–18.2 FPS. Sampled footprint reached 641 MiB.
The iOS 12 profile now disables scene shadows for manual launches too.
It defers raw CPU storage for render targets and depth until CPU access.
The updated build reached ready at frame 1091 (51.86 s) on the default
automated route. The start grid was visible, local bot coordinates changed
and the race continued through frame 1560. Three 120-frame samples gave
15.4, 15.3 and 16.6 FPS, with sampled footprint up to 627 MiB by then.
This verifies race entry and driving, not a full race or all tracks.
Next check sustained memory headroom and GPU/drawable waits.

## 7.3  A8 graphics comparison

The USB autopilot used the same scenario seed, 960×540 and a 30 FPS cap.
Each row averages frames 1201–1800 (600 divided by the sum of five
120-frame intervals). GPU and pass counts average the two 300-frame
reports ending at 1500 and 1800. The comparison covers early driving.
Grid slots, traffic, compilation and temperature can vary between runs.

| Mode | FPS | GPU ms/submission | Passes/frame |
| --- | ---: | ---: | ---: |
| Direct LDR, lighting term off | 27.9 | 24.3 | 11.8 |
| Lite, direct LDR with lighting | 25.7 | 27.1 | 11.9 |
| Unified HDR with lighting | 19.6 | 39.5 | 15.9 |
| HDR plus SMAA | 19.4 | 41.1 | 18.9 |
| Previous standard profile | 15.6 | 51.9 | 23.1 |

Turning off HDR alone restored the guest post pass (26.9 passes and
19.8 FPS without lighting, 26.8 and 19.1 FPS with it). Direct LDR uses
the existing race visibility and scene submission checks. A successful
full-size color pass confirms the output. A missed pass restores guest
postprocessing. Lite is selectable in the iOS 12 launcher. The initial
profile and stored preferences stay unchanged until the user selects it.
