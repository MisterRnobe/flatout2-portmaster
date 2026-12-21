# Native iOS port

Use the [source setup](../README.md#prepare-the-ios-build) to import
your game files and generate the lifted C. The [macOS build section](../README.md#play-on-mac) covers the desktop Metal build.

## Build

The build requires full Xcode, CMake, the locally prepared `work/gen/`, portable
generated headers in `work/macos/include/`, and user-owned `gamedata/`. That
header directory contains platform-neutral C declarations; none of its desktop
objects or libraries are linked. SDL2 release-2.32.10 is built from pinned commit
`5d249570393f7a37e037abf22cd6012a4cc56a71` separately for each SDK. The script
fetches public dependencies only and never uploads game files.
The build generates the Home Screen icon catalog in `work/ios/` from the
largest icon in the local Steam `gamedata/FlatOut2.exe`. The artwork stays in
the generated catalog and signed app.

```sh
python3 scripts/build_ios.py --team YOUR_TEAM_ID --sign
python3 scripts/check_ios_build.py
```

The generated Xcode project is `work/ios/iphoneos/FlatOut2IOS.xcodeproj`, scheme
`FlatOut2`. The device app is
`work/ios/iphoneos/Release-iphoneos/FlatOut2.app`. Open the generated project to
select your team and physical phone in Xcode. The minimum OS is iOS 17; the
current build uses the installed iPhoneOS 27.2 SDK and ARM64 throughout.

An unsigned build is available by omitting `--sign`. **Compilation, signing and
installation are not runtime acceptance.** The audit checks the platform of
the executable and every compiled object, plus its linked dependencies.

The simulator has a completely separate object/library tree:

```sh
python3 scripts/build_ios.py --sdk iphonesimulator
python3 scripts/check_ios_build.py --sdk iphonesimulator
```

The renderer is native Metal. SDL's OpenGL/OpenGL ES backends are disabled. The
host and renderer must compile with Objective-C ARC; the renderer rejects a
non-ARC build. `UIScene` owns application activation and window association,
including with SDK 27's required scene lifecycle. The gameplay host uses SDL's
UIKit integration and its `CAMetalLayer` window.

## iPhone 6 device build

Use a target Xcode that supports the iOS 12 deployment floor. The
validated combination uses Xcode 13.4.1 (iPhoneOS 15.5 SDK) for target
code and the default Mac toolchain for asset preparation. The host
actool compiles the icon catalog for iOS 12 because the older actool
cannot load the installed CoreSimulator. Keep the system Xcode selected.

```sh
# Once per original archive, using FFmpeg with libvorbis.
python3 scripts/compact_ios12_assets.py gamedata/data.bfs work/ios/iphone6/compact/data.bfs --max-texture-size 128 --ffmpeg /opt/homebrew/opt/ffmpeg-full/bin/ffmpeg
python3 scripts/build_ios.py --iphone6 --iphone6-data work/ios/iphone6/compact/data.bfs --content-max-side 64 --developer-dir "$HOME/Downloads/Xcode.app/Contents/Developer"
python3 scripts/check_ios_build.py --iphone6
python3 scripts/check_target_build.py iphone6-player work/ios/iphone6
```

The device product is in `work/ios/iphone6/Release-iphoneos`. The 64
limit applies to prepared mip levels. The iPhone 6 needs a separate
data.bfs for the menu soundtrack and in-game textures. The tool preserves
offsets and file size while reducing decoded resource sizes. The original
archives remain untouched. Only the iOS 12 bundle uses the alternate file.
Without it the tested phone hit its 651 MiB process limit at menu load. On iOS 12 the player reserves a dynamic 768 MiB guest address
space. This is a virtual reservation, not the physical memory budget.
The two heap arenas end before the final 128 MiB reserved for VirtualAlloc.
Modern arm64 builds retain their fixed 4 GiB mapping.

Build FlatOut2MemoryProbe with the same target settings. Check
`compact_runtime.passed` in Documents/memory-probe.json on iOS 12.
The separate 4 GiB attempts can all fail and available_memory can be
null on this OS. Use a distinct bundle identifier for the probe when
installing alongside the game, since the schemes share one by default.

### One-shot iOS 12 race

For the USB test installation at `/Applications/FO2Metal.app`, launch the app
once and close it. Import the same test profile as on iOS 17 into
Documents/scenario-seed (including both player saves and options,
readable by mobile). The 14 menu inputs assume this specific profile. With the phone unlocked, pass the
data container UUID from its Documents log path to the device script.

```sh
ssh -o ProxyJump=none -p 13224 iphone6-nikita "sh -s -- $CONTAINER_UUID base" < scripts/ios12_race.sh
```

The iOS 12 player consumes `Documents/fo2-auto-race.once` at startup,
copies scenario-seed into a fresh scenario directory and starts the menu
sequence with autopilot, 960×540, 30 FPS cap and SSR off.
Choose the second script argument for each cold launch.

| Profile | Native scene |
| --- | --- |
| base | Direct LDR color, shader lighting term off, no scene post pass |
| lit | Direct LDR plus lighting |
| hdr | Lighting plus unified HDR resolve without optional effects |
| smaa | HDR plus SMAA |
| full (default) | Standard iPhone 6 preset with SMAA and atmospheric effects |

The first four leave bloom, AO, bounce, metering, atmosphere, environment
finish, extra trees, puddles and motion off. For comparison, legacy-base
and legacy-lit retain the guest post pass instead of direct LDR.
On iPhone 6 the launcher offers Lite in the anti-aliasing row in place
of unavailable MetalFX. It selects the lit preset without AA, HDR or SSR.
The other one-shot presets do not change the saved launcher selection.
Cars, drivers, baked lighting,
HUD and required presentation remain in the baseline.
Scene shadows are disabled on iOS 12. Automated runs also record
physical footprint and texture statistics in session.log.
Check the new session's scenario.json for readiness. This is the default
automated route and can differ from a manually selected event.
The next ordinary launch opens the launcher.

## Full IPA

After preparing your own game files and generating the lifted C as described in
the [source setup](../README.md#prepare-the-ios-build), run:

```sh
python3 scripts/build_ios.py --ipa full --team YOUR_TEAM_ID --sign \
    --bundle-id com.example.flatout2.ios
```

Choose a bundle ID available to your team. Reuse the installed app's bundle ID
and signing team to keep its saves when updating.

`work/ios/dist/FlatOut2-full.ipa` is a development-signed package for registered
devices. It contains the EXE, prepared material and content packs, manifest, listed BFS archives and game icon.
The build runs the local Mac compiler in `work/production/fo2-effects`,
building it first if missing. The original DLL stays on the Mac. Each SDK
gets its own `fo2-materials.bin` and `fo2-content.bin` under `work/ios/<sdk>`.
See [portable content](../docs/scene-preview.md#portable-content-pack-121)
for texture profiles and the renderer interface. Rebuild the compiler
with `python3 scripts/build_macos.py --production` after changing the offline
material format or converter.
The game reads those files directly from the signed app bundle. The normal
Xcode and Simulator app builds also include the local game files.

Packaging checks the bundle contents and verifies its development signature
before archiving. Keep the IPA with your own copy of the game.

## Guest memory and signing

The complete 32-bit guest address space remains **4 GiB**, initially inaccessible
and committed on demand. iOS uses public 64-bit `vm_map`, without
`VM_FLAGS_OVERWRITE` or native executable permissions for x86 memory.
`NFS_FIXED_GUEST_BASE` is identical in all host and lifted translation units.
Changing `--guest-base` rebuilds those units in the SDK-specific tree.

The current iOS base is `0x7000000000`. A small native device probe found this
range with `VM_FLAGS_ANYWHERE` after low fixed addresses failed; it checks
low/high/final-page access and rejection of a second overlapping reservation.
The probe also tests the selected address explicitly as a fixed window. This
is device/OS evidence, not a guarantee for other iPhones or OS versions. A
failed reservation produces an explicit runtime error, never a smaller guest
space or replacement of an existing mapping.

```sh
python3 scripts/build_ios.py --target FlatOut2MemoryProbe --team YOUR_TEAM_ID --sign
python3 scripts/ios_device.py probe --device YOUR_PHONE_UDID
```

The probe and game share the same bundle ID and occupy one free-signing slot;
installing the game replaces the diagnostic executable while preserving its
sandbox. The default bundle ID is `com.misterrnobe.flatout2.ios`; override it
consistently with `--bundle-id` in build and device commands.

Standard signing requests no special memory capability. Optional
`--extended-memory` selects `FlatOut2.entitlements` for a team/profile that
supports [Extended Virtual Addressing](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.developer.kernel.extended-virtual-addressing)
and Increased Memory Limit. The available Personal Team was actually rejected
when requesting Extended Virtual Addressing; its error is retained in
`work/ios/iphoneos/signing-personal-extended.log`. Do not infer that this optional
profile is necessary merely from that signing error.

## Device checks and launch

Enable Developer Mode, unlock/trust the iPhone, and connect it over USB or trusted
Wi-Fi. A Personal Team may require freeing an installed development-app slot.
Updating an app with the same bundle ID preserves its data; uninstalling it
removes that sandbox, so preserve saves before removing an older app.

Use the same `--device` value for these commands:

```sh
python3 scripts/ios_device.py devices
python3 scripts/ios_device.py install --device YOUR_PHONE_UDID
python3 scripts/ios_device.py runtime --device YOUR_PHONE_UDID
python3 scripts/ios_device.py resources --device YOUR_PHONE_UDID
python3 scripts/ios_device.py metal --device YOUR_PHONE_UDID
python3 scripts/ios_device.py play --device YOUR_PHONE_UDID
```

`checks` runs runtime, resource and GPU checks sequentially and stops on failure
or unavailability. Launch these diagnostics through the device or Simulator helper.
Test results include a fresh run ID, physical/simulator distinction, mode and
exit status. Exit 77 is unavailable, **not a pass**. Relaunch between modes;
the helper replaces a previously running test process. Do not use that helper
to restart an ongoing manual game during a save.

## Copy or restore saves

Open the app once to create **Files → On My iPhone → FlatOut 2 → Savegame**.
In Finder, select the connected iPhone and open **Files → FlatOut 2** to
access the same folder. Close the game before copying or replacing saves.
For a backup, copy the entire `Savegame` folder. To restore a backup, place
its contents directly inside `Savegame` and then reopen the game.

On first launch after an update, existing saves move from
`Documents/gamedata/Savegame` to `Documents/Savegame`. If a save with the
same name already exists at the new location, it takes precedence and the
older copy stays in the legacy folder.

For OpenSpy connection problems, copy `openspy.log` from the newest session
folder in **Files → On My iPhone → FlatOut 2 → logs**, or through Finder file
sharing. Start a new app session, reproduce the issue, then copy the file. It
records IP addresses, ports, network events and errors. Packet bodies and chat
are excluded.

In the multiplayer menu, **Online (PC)** uses the `flatout2pc` OpenSpy
catalog and **Online (Zoom Platform)** uses `flatout2zp`. Choose the catalog
your friends use when searching for or hosting a room.

For the existing automated menu-navigation scenario:

```sh
python3 scripts/ios_device.py seed-race --device YOUR_PHONE_UDID
python3 scripts/ios_device.py race --device YOUR_PHONE_UDID
python3 scripts/ios_device.py logs --device YOUR_PHONE_UDID
```

The local profile is copied to `Documents/scenario-seed`, then each automated
race receives a separate save copy in `Documents/scenarios/<session>/Savegame`.
It reads the bundled game assets and uses only the scenario profile. `scenario.json` records
whether race physics and advancing presentations were observed; a successful
launch command alone does not establish a rendered menu or race.

## Baseline controls and lifecycle

On iPhone, choose the game language in **Settings → Apps → FlatOut 2 →
Language**. On older iOS versions, open the FlatOut 2 settings directly from
the main Settings list. Without an app-specific choice, iOS selects a language
from the phone's preferences. Reopen FlatOut 2 after changing the language.
The launcher, touch layout editor and touch button accessibility labels use
the same app language.
The game uses translations from the bundled archives. The current Steam/Zoom
language table includes English, French, German, Italian, Spanish, Czech,
Hungarian, Polish, Russian, and Simplified and Traditional Chinese. Game
distributions with fewer entries use their own default for unavailable languages.

Before **Play**, select 960×540, 1280×720 or 1920×1080, a 30 or 60 FPS cap,
and whether to enable screen-space reflections (SSR). Play remembers these
choices. The first launch defaults to 960×540 at 30 FPS with SSR off.
The graphics mode is fixed when you tap **Play**. The in-game overlay shows
the frame rate and `STANDARD` or `SSR`.
All three render sizes keep the 16:9 Metal presentation.

The app and simulator always use native Metal shaders. Unsupported draws
are logged and skipped. The launcher also saves a choice of SMAA (default), TAA or MetalFX. MetalFX is available on devices
that support temporal scaling. The Simulator builds without MetalFX.
At 1920×1080 it renders the unified scene
at 1280×720 and reconstructs it before the HUD. SSR is independent of this
choice. It uses visible scene color and depth for reflections on supported
surfaces and cannot recover objects outside the frame.

Automated play and race use the default unless passed `--ios-render=1280x720`
and/or `--ios-fps=60`; these overrides leave the saved launcher choices intact.
The iOS build uses rasterization and the launcher’s optional SSR. The lifted
off-camera car observers and the parked-scene fixture are macOS-only. VP3 menu/video
decoding uses a static FFmpeg n8.0.1 build from pinned source revision
`894da5ca7d742e4429ffb2af534fcda0103ef593`. Only the VP3 decoder and required
avcodec/avutil dependencies are enabled; desktop dylib discovery is excluded.
`scripts/build_video_ios.py` maintains separate device/Simulator objects and
SDK signatures. The app includes the FFmpeg LGPLv2.1 notice; matching source
and relinkable build objects remain locally under `work/ios/`. All codec objects
are included in the Mach-O platform audit.

Touch layouts follow the existing pause flags as well as recent race physics,
so an online race continuing behind the pause menu still gets menu controls.
Menus/pause expose four arrows, OK and Back. Race/derby layouts expose steering,
throttle/brake, nitro, reset and pause. Before stunt launch, touch shows two
steering arrows, throttle/brake and Launch. After release it shows four
aerobatics arrows and Nudge. Launch and Nudge use the same saved binding.
A separate Skip button
sends Enter when the stunt HUD draws its skip/end prompt. It sits next to Pause
and disappears when the prompt does. Detection samples the
GameFlow rule on the guest thread (root `0x8E8410`, rule `+0x4AC`, GR_STUNT=2)
and publishes it atomically. This offset is for the prepared compatible EXE.
The flight layout follows the same local player phase as the guest HUD's
Launch/Aerobatics selection (player +0x4F0, observed at 0x004BF19B).
The UIKit test on iPhone 15 Pro Simulator ran High Jump and Bowling, checked
both layouts, used Nudge and a vertical aerobatics arrow, and tapped Skip to
return to results. Logs and screenshots are under `work/ios/stunt-flight/`.
The build was installed on the physical iPhone. Stunt flight behavior on the
updated phone remains unverified.
Saved keyboard action maps are decoded as virtual keys and converted to scans;
the verified local WASD profile therefore drives correctly. Separate touch
identities sharing a key are ORed, and layout replacement releases old touches.
Touch cancellation and inactive transitions clear held keys. SDL gamepads route
through the same saved-binding mapping; physical controller acceptance is pending.

Open **Options → Touch Layout** in the main menu to edit the touch controls.
Select Menu, Pause, Race, Stunt, or Flight, then drag a button in the preview.
Select a button and use the slider to change its size. The button picker also
lets you select a button that another button covers. Reset restores the
selected profile. Save applies the draft and stores it in the iOS sandbox.
The editor also has a global switch to hide touch buttons whenever a hardware
keyboard or a gamepad recognized by SDL is attached. The switch defaults to
off. With it enabled, disconnecting the last device restores the buttons for
the current game mode. The editor preview stays available.
The Race profile also applies to derby. Skip can be positioned in the Stunt
and Flight previews and appears in play when the game draws its prompt.
The touch overlay and editor preview use the original icons read from the
bundled `data.bfs`. If an atlas is unavailable, its buttons display text.
The editor's button picker and VoiceOver expose the action names.

On iPhone 15 Pro Simulator, the Options entry opened the editor, drag and resize
worked in Race, Stunt and Flight, and Reset restored Menu independently. After
saving and relaunching into a race, the adjusted throttle and pause confirmation
buttons appeared with their saved frames. The test used throttle and resumed
from the pause menu. The local captures and XCTest result
are under `work/ios/touch-layout/`.

SDL owns the iOS playback session. On suspension the host closes the native
audio output and keeps the DirectSound voices and play cursors. Once the app is
active again, the main thread opens a new CoreAudio queue and retries if iOS
temporarily denies activation. The session log records each close and open.
The iOS 18.2 Simulator produced nonzero PCM through CoreAudio after each of
three background/foreground cycles in a race. The iOS 27.1 Simulator also
reopened CoreAudio and produced nonzero PCM after one switch to Settings and back.
Physical listening and system audio interruptions still need separate checks.
Logs are under
`work/ios/audio-resume/`.

Before backgrounding, the guest cooperatively pauses and the Metal activity gate
waits for encoded GPU work to complete, then blocks further GPU entry. Open
writable guest files are fsynced without a global sync. Foregrounding reopens
the GPU gate and resumes the guest.

## Graphics benchmark

Use the existing isolated race seed and pass `--benchmark`:

```sh
SIMCTL_CHILD_SDL_AUDIODRIVER=dummy python3 scripts/ios_simulator.py --device SIMULATOR_UDID --mode race --render 1280x720 --fps 60 --benchmark --wait 210
python3 scripts/ios_device.py race --device IPHONE_UDID --render 1280x720 --fps 60 --benchmark --wait 210
```

By default the benchmark applies the same throttle and brake timing after the
automatic race starts. Add `--autopilot` to let the game's AI drive the local
car instead. This option is restricted to isolated `race` runs on iOS and
the Simulator. It does not change Play or the saved launcher settings.

```sh
python3 scripts/ios_device.py race --device IPHONE_UDID --bundle-id com.misterrnobe.flatout2.metaltest --autopilot --benchmark --render 1920x1080 --fps 60 --ssr --wait 210
```

The runner waits for local bot input samples after race readiness, positive
throttle, changing steering and at least 50 metres of displacement. The car
keeps racing after the sample window. Compare like-for-like driving modes
because traffic and collisions change the workload.

The benchmark skips five seconds from race-ready, then samples 20 seconds
of Metal presentation intervals. It writes FPS, p95 frame interval, mean
GPU time per completed timed submission and end thermal state. Each run
also collects a capture from the starting grid and the session log. Results
are under `work/ios/simulator/benchmarks/` or `work/ios/device/benchmarks/`.
The 60 FPS setting uses three Metal drawables. The 30 FPS setting uses two.
For an A/B run, pass `--drawables 2` or `--drawables 3` with `--benchmark`.
To test screen-space reflections, repeat the same command with `--ssr`.
The flag also works in `play` mode. Automated launches use the flag independently
of the remembered launcher setting.
On iOS, SSR can use an experimental 192×96 environment map for the verified
car-body shader. It reprojects a short history of opaque scenery around the
visible car using the recorded game-camera pose. Current-screen hits take
priority. Directions with no captured scenery retain the game's reflection.
Use `SIMCTL_CHILD_FO2_CAR_PROBE=0` or `DEVICECTL_CHILD_FO2_CAR_PROBE=0`
for the SSR-only baseline. For an extra diagnostic capture while driving, set
`FO2_CAR_PROBE_MOTION_CAPTURE=1` with the applicable launch environment prefix.
Run timing comparisons without that capture, which performs GPU readbacks.
An SSR race capture includes `captures/ssr-inspect/slot-0/inspection.json`,
with the same frame before and after compositing in `base.ppm` and `composite.ppm`.
On an iPhone 15 Pro at 1280×720 and a 60 FPS cap, two drawables averaged
30 FPS with a 22.2 ms drawable wait. Three averaged 60 FPS with an 8.0 ms
drawable wait. GPU time stayed near 6.6 ms per submission in both runs.
All six combinations reached the race in Simulator. Timings there reflect
the host Mac. Physical comparisons and power measurements require the iPhone.
For the physical comparison, use two runs per selected mode under similar
thermal conditions and fixed brightness. Record power separately with
Instruments Power Profiler while repeating the same scenario and use identical
start and stop points for the compared traces.

## Simulator UI regression

After building the simulator app, boot the owned Simulator and run:

```sh
python3 scripts/check_ios_ui.py --device SIMULATOR_UDID
python3 scripts/check_ios_ui.py --device SIMULATOR_UDID --launcher
```

This installs/prepares private inputs, builds a separate XCTest runner and taps
actual UIKit buttons through the guest: race controls, pause/Back and home/resume.
Results, logs and attachment screenshots stay under `work/ios/ui-tests/<stamp>`.
Assertions about available buttons do not establish image correctness or audible
sound. Inspect the saved screenshots too, especially after orientation changes.

`--interactive` exposes a bounded exploratory XCTest loop. Write JSON atomically
to `commands/command-<sequence>.json` in the printed run directory, for example
`{"id":"01-pause","button":"Пауза","wait":2}`. Optional `duration` holds a
button; `action` supports `home`, `activate`, `stop`; an omitted action captures
only. Each response records visible button labels/app state and a PNG using its
`id`. It uses the real app and never patches guest event state. The loop times
out after 800 seconds and starts from an isolated automatic race; cold-loading
navigation failures must be diagnosed rather than treated as a pass.

## Logs and acceptance

All game-relative diagnostic paths run beneath a sandbox session directory.
`Documents/logs/<session>/session.log`, `result.json` and `scenario.json` are
retrievable via the helper. A stable `Documents/ios-last-result.json` supports
automated checks without confusing a previous run with the current one.

Local evidence remains ignored under `work/ios/`:

- `iphoneos/` and `iphonesimulator/`: configure/build logs, timestamped build
  histories, Xcode projects, apps, symbols and `platform-audit.json`.
- `device/`: installation and launch logs, probe results and downloaded logs.
- `simulator/`: launch history, copied logs and screenshots for the isolated sim.
- `tests/`: native memory and activity-gate checks, including ASan/UBSan logs.

The native CPU memory/activity, saved-binding and aspect-fit checks passed on
the Mac, including ASan/UBSan. Simulator runtime, resource and Metal GPU/readback
fixtures passed. Background/foreground retained the same Simulator process and
continued presenting; physical lifecycle and audio interruptions need separate
acceptance.

The latest Simulator checks (sessions `1795631473-29742`, `1795631475-29795`,
`1795631477-29829`) passed runtime/resources/GPU with static VP3 linked. A real
XCTest UI run, `work/ios/ui-tests/race-pause.xcresult`, passed gas/steering taps,
pause layout/Back and home/activate button assertions. Visual acceptance after
resume is separate: Duo changed screen geometry under the UI runner and
subsequent screenshots clipped the view. An isolated iPhone 15 Pro / iOS 18.2
Simulator was prepared for further UI exploration; its cold automatic navigation
exhausted menu retries at START RACE, so that attempt is not a passing race test.

Physical iPhone 15 Pro / Apple A17 Pro / iOS 27.2.1 evidence:

- Full 4 GiB reservation at fixed base `0x7000000000`, low/high/final-page
  roundtrips and overlapping-reservation rejection passed without extended
  addressing entitlements (Personal Team).
- Full lifted runtime, Metal resource and GPU/readback/stress fixtures passed.
  The last complete pre-layout checks are sessions `1795547228-4979`,
  `1795547274-4982`, `1795547347-4983` respectively.
- The initial race reached actual physics and advancing Metal presentation.
  After saved-WASD mapping, Back and aspect-fit fixes, the user played a race
  and confirmed control and picture correctness on 2026-11-25. The user also
  reported successfully playing online; the agent did not observe the peer.
- The contextual-layout update passed physical runtime in `1795600374-5985`
  and race startup in `1795600427-5988` (frame 1141, 65.55 s, 10 menu steps).
  The user confirmed the new buttons work. Stunt completion exposed a missing
  Enter/Skip action, which the user confirmed after the USB update. A later
  update limits the button to the game's skip/end prompt. Both SDK builds and
  Simulator runtime, resources and Metal checks passed for that update. It
  was installed on the phone on 2026-11-28. The user reproduced a missing button
  in High Jump. The iOS 18.2 Simulator reproduced the same mismatch with
  `PRESS Enter TO END` visible. Publishing the HUD signal directly resolved it
  in Simulator session `1795942414-52300`: the button was absent at startup,
  showed alongside the hint, and a real tap sent Enter and opened round
  results. Evidence is in `work/ios/skip-ui/`. The follow-up build was installed
  on the phone on 2026-11-29. High Jump on the updated physical phone is pending.
- Audible audio, ordinary-save relaunch persistence, physical background/resume,
  external controller and stunt airborne/nudge behavior are not independently
  accepted. Mixer PCM activity alone does not establish audible output.
- The user reported missing menu background video. The initial iOS build
  deliberately disabled the desktop VP3 decoder; an iOS-native codec build is
  now implemented using the SDK-specific static decoder. Simulator session
  `1795630116-24682` opened and decoded 1024×576 and 320×240 VP3 streams,
  then reached race physics/presentation at frame 1148. The same decoder was
  subsequently installed over USB and accepted on the physical phone in session
  `1795633690-6943`: both VP3 streams decoded; frame 310 visibly contains the
  menu video background; race reached physics and presentation at frame 1146,
  65.79 s / 11 navigation steps. Wi-Fi tunnel attempts had timed out; USB
  installation and launch succeeded without changing signing or entitlements.

Private logs, saves and captures stay under ignored `work/ios/`. A successful
compile is never substituted for these device results.

Keep iOS host/build commits separate from shared runtime/renderer fixes when
rebasing onto `origin/main`. Never commit `work/`, game assets, generated
C, saves, backups, captures or build caches.
