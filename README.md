![FlatOut 2](images/flatout2-banner.jpg)

# FlatOut 2 for macOS, iOS and ARM64 handhelds

## Play on Mac

The macOS port runs natively on Apple Silicon using Metal. Open **FlatOut 2.app**, choose a resolution, windowed or full-screen display, FPS limit, graphics mode and game language. Selecting a language immediately updates the launcher. Click **Play** in the selected language to start the game and remember your choices. The in-game panel shows FPS and the active mode.

| Graphics mode | Reflections |
| --- | --- |
| Standard | The game's original reflections |
| SSR | Screen-space reflections from the visible frame and its depth buffer. At high resolutions the reflection grid is capped at 1280 pixels on its longest side. The scene and HUD retain the selected resolution. |

Both modes use rasterization. Ray tracing and in-game reflection switching are available in developer builds.

### Build from source

You need an Apple Silicon Mac, Xcode Command Line Tools, Homebrew and your own compatible Windows installation of FlatOut 2. A Steam installation in CrossOver can supply the files. Use the Zoom-compatible `FlatOut2.exe` (MD5 `1f8cae2b47276ca134750ba438aa35ca`) with `d3dx9_30.dll`, `filesystem`, `data.bfs` and `zoom_platform.bfs`.

```sh
git clone --branch main https://github.com/MisterRnobe/flatout2-portmaster.git
cd flatout2-portmaster
brew install llvm sdl2 cmake python
./scripts/build_release_macos.sh "/path/to/FlatOut 2"
```

Open the resulting `work/dist/<timestamp>/FlatOut 2.app` on an Apple Silicon Mac running macOS 13 or later. To play with the profiles in your source checkout, double-click `Launch.command`. The app stores its own profiles under `~/Library/Application Support/FlatOut2Metal/gamedata/Savegame`. Launch settings and session logs live under `~/Library/Application Support/FlatOut2Metal/`.

The macOS build and its archives are for local use. The packager includes files from the Windows installation you supplied. Keep the app, archives and build output outside Git.

Developer shader checks can use a local capture from your game. Run the developer engine with `FO2_SHADER_CAPTURE=work/metal/shaders` to collect shaders as they are drawn, then run `work/production/fo2 --metal-check-shaders work/metal/shaders`. GPU fixture checks also accept `FO2_SHADER_FIXTURES` as the path to this directory.

## iPhone

The device build targets iOS 17 or later. Use your Xcode signing team and an iPhone with Developer Mode enabled.

### Prepare the iOS build

Use an Apple Silicon Mac with full Xcode and CMake, and your own compatible Windows installation of FlatOut 2. The [macOS build section](#build-from-source) lists the supported executable and required game files.

```sh
brew install llvm sdl2 python cmake
python3 -m venv work/venv
work/venv/bin/python -m pip install capstone==5.0.7 pefile==2024.8.26
work/venv/bin/python scripts/setup_macos.py --metal-only --game-dir "/path/to/FlatOut 2"
work/venv/bin/python scripts/lift_macos.py
```

These steps import your files into `gamedata/` and generate the ARM64 build inputs under `work/`. The first lift can take a while. Both Apple targets use the generated C and build their own objects.

After the [source setup](#prepare-the-ios-build), build a full IPA from your
own copy of the game. Choose a bundle ID available to your signing team.

```sh
work/venv/bin/python scripts/build_ios.py --ipa full --team YOUR_TEAM_ID --sign \
    --bundle-id com.example.flatout2.ios
```

The signed package is `work/ios/dist/FlatOut2-full.ipa`. Keep it for local use.
Omit `--ipa full` to build the full app bundle directly for Xcode instead of
creating an archive.

Open **FlatOut 2** on the phone. The launcher lets you choose the render resolution, a 30 or 60 FPS cap, and SSR. In the game's **Options → Touch Layout** menu, you can resize and move the touch buttons and enable automatic hiding when a keyboard or gamepad is connected. Copy or restore saves through **Files → On My iPhone → FlatOut 2 → Savegame**. The [iOS guide](ios/README.md) covers signing, updates, backups, device checks and the Simulator.

## Validation

```sh
./work/metal/fo2-metal gamedata --check-runtime
FO2_DEBUG_VIEW=ssr FO2_SSR_MATERIALS=1 ./work/metal/fo2-metal --metal-check
work/venv/bin/python scripts/check_ios_build.py
work/venv/bin/python scripts/ios_device.py checks --device YOUR_IPHONE_UDID
```

The runtime and Metal checks exercise guest memory, lifted D3DX, GPU rendering and SSR. The iOS build audit checks the platform and architecture of the executable and objects. The iOS guide includes separate tests for the launcher, an isolated race and physical-device acceptance.

Keep game files, saves, generated source and build outputs out of Git.

## Play on a Linux handheld

FlatOut 2 (PC) statically recompiled to native ARM64 Linux, as a PortMaster-style port. You provide the game files, the port does the rest: nothing to compile.

**Transparency:** this port was developed entirely with Claude, Anthropic's AI, which wrote the code. My own part was testing it on real consoles, analysing the results and proposing improvements.

> **New in 2.3.2:** the launcher works on more systems: muOS (finds its PortMaster and the `ports/flatout2` folder) and ZyperOS on the GKD Pixel II (no Wayland there); see [Other systems](#other-systems). **New in 2.3.1:** fixes the game falling back to its highest graphics settings on muOS (races could hang while loading on 1 GB consoles). **New in 2.3.0:** [online multiplayer](#online-multiplayer) through OpenSpy, with other consoles and with PC players. **New in 2.2.0:** the port shows its version at launch and tells you when a newer release is out. **New in 2.1.0:** the port accepts other releases of the game (GOG, Steam, retail patch 1.2), see [What you need](#what-you-need). **New in 2.0.0:** [LAN multiplayer](#lan-multiplayer) between consoles and with a Windows PC, and native gamepad support with **analog steering** (progressive d-pad steering on consoles without a stick). [Download it from the Releases](https://github.com/badcats72/flatout2-portmaster/releases/latest).

<!-- SCREENSHOTS: one per console, same place in the game, FPS counter visible -->

| RG34XX-SP | RG351P | GKD Pixel II |
|---|---|---|
| <a href="images/rg34xx-sp-v1.1.0.png"><img src="images/rg34xx-sp-v1.1.0.png" height="220" alt="RG34XX-SP"></a> | <a href="images/rg351p-v1.1.0.png"><img src="images/rg351p-v1.1.0.png" height="220" alt="RG351P"></a> | <a href="images/gkd-pixel2-v1.1.0.png"><img src="images/gkd-pixel2-v1.1.0.png" height="220" alt="GKD Pixel II"></a> |

Click an image to see it at its real resolution.

## Tested consoles

| Console | Chip | CPU | GPU | OS | Render size | Average FPS | Min | 1% low |
|---|---|---|---|---|---|---|---|---|
| Anbernic RG34XX-SP (2 GB) | H700 | Cortex-A53 | Mali-G31 MP2 | Knulli Scarab | 648x432 | 52 | 40 | 20 |
| Anbernic RG34XX-SP (2 GB) | H700 | Cortex-A53 | Mali-G31 MP2 | muOS 2606.0 | 648x432 | 52 | 35 | 29 |
| Anbernic RG351P | RK3326 | Cortex-A35 | Mali-G31 MP2 | dArkOS | 480x320 | 33 | 20 | 18 |
| GKD Pixel II | RK3326S | Cortex-A35 | Mali-G31 2EE | RogueOS | 640x480 | 36 | 23 | 17 |
| GKD Pixel II | RK3326S | Cortex-A35 | Mali-G31 2EE | ZyperOS | 640x480 | 30 | 17 | 16 |

Measured with the port's own FPS counter by playing one lap on the same track with the same car, in similar driving, with busy moments and quiet ones. The Knulli, dArkOS and RogueOS figures are the ones on the screenshots above (taken with 1.1.0; 2.0.0 runs at the same speed); the muOS and ZyperOS ones were measured with 2.3.2 (see [Other systems](#other-systems)). Expect some variation between races.

### Version 1.0.0 against 1.1.0 and 2.0.0

Same track, same car, one lap each time. Version 2.0.0 adds LAN multiplayer and the gamepad on top of 1.1.0, with the same performance.

| Console | Average FPS | Min | 1% low |
|---|---|---|---|
| RG34XX-SP | 39 → 52 | 28 → 40 | 23 → 20 |
| RG351P | 26 → 33 | 15 → 20 | 15 → 18 |
| GKD Pixel II | 25 → 36 | 12 → 23 | 12 → 17 |

Version 1.0.0 was limited to 30 FPS on the RG351P and the GKD Pixel II; versions 1.1.0 and 2.0.0 are not. The two RG351P runs were made on two consoles of the same model.

| | RG34XX-SP | RG351P | GKD Pixel II |
|---|---|---|---|
| 1.0.0 | <a href="images/rg34xx-sp.png"><img src="images/rg34xx-sp.png" height="160" alt="RG34XX-SP, 1.0.0"></a> | <a href="images/rg351p.png"><img src="images/rg351p.png" height="160" alt="RG351P, 1.0.0"></a> | <a href="images/gkd-pixel2.png"><img src="images/gkd-pixel2.png" height="160" alt="GKD Pixel II, 1.0.0"></a> |
| 1.1.0 / 2.0.0 | <a href="images/rg34xx-sp-v1.1.0.png"><img src="images/rg34xx-sp-v1.1.0.png" height="160" alt="RG34XX-SP, 1.1.0"></a> | <a href="images/rg351p-v1.1.0.png"><img src="images/rg351p-v1.1.0.png" height="160" alt="RG351P, 1.1.0"></a> | <a href="images/gkd-pixel2-v1.1.0.png"><img src="images/gkd-pixel2-v1.1.0.png" height="160" alt="GKD Pixel II, 1.1.0"></a> |

### Other systems

The muOS and ZyperOS figures in [Tested consoles](#tested-consoles) were measured with the 2.3.2 launcher, on the same race:

<a href="images/rg34xx-sp-muos-v2.3.2.png"><img src="images/rg34xx-sp-muos-v2.3.2.png" height="160" alt="RG34XX-SP, muOS, 2.3.2"></a>

- **muOS:** runs like Knulli. If the game does not start at all, see [Install](#install): its files must be executable.
- **ZyperOS (GKD Pixel II):** slower than RogueOS. The game is limited by the CPU on this chip, and ZyperOS runs it at up to 1296 MHz where RogueOS goes to 1512 MHz (worth about 12% in a test on RogueOS); the kernel and graphics driver differ too.

**R36S (dArkOSen):** reported working by a user with the community fix of [Coreilabs](https://github.com/coreilabs/flatout2-fix-r36s-darkosEN), now built into the launcher (KMSDRM video, ALSA sound, 640x480, the text console released while the game runs). Not tested by me.

Other consoles are not tested. The launcher tries to adapt to the screen and video driver of an unknown console, but it may need work: please open an issue with your console, your OS and `ports/flatout2/log.txt`.

## What you need

You must own the game. This port does not contain any of its data.

The port was made and tested with the **Zoom Platform** version of the game (v2.1.0.9; the Steam version was updated to match it in 2024), whose `FlatOut2.exe` has this MD5: `1f8cae2b47276ca134750ba438aa35ca`.

**Other versions** (GOG, Steam, retail with patch 1.2) are accepted when their `FlatOut2.exe` is the same 1.2 build: the port compares it with the tested one, and shows a notice in the game for its first seconds. If you meet a bug with such a version, please [open an issue](https://github.com/badcats72/flatout2-portmaster/issues) with `ports/flatout2/log.txt`. An executable from another build, or packed / encrypted by a DRM (the retail CDs' SecuROM or StarForce), is refused with a message.

### d3dx9_30.dll

The game also needs `d3dx9_30.dll`, next to `FlatOut2.exe` (so in `ports/flatout2/gamedata/`). It is a Microsoft DirectX file: the port cannot include it. Some releases have it in their folder already. If yours does not, either:

- **From a Windows PC:** copy `C:\Windows\SysWOW64\d3dx9_30.dll` (the 32-bit one: not the one in `System32`).
- **From Microsoft:** download the [DirectX End-User Runtimes (June 2010)](https://www.microsoft.com/en-us/download/details.aspx?id=8109) (`directx_Jun2010_redist.exe`, 96 MB). Open it with [7-Zip](https://www.7-zip.org/), then open `Apr2006_d3dx9_30_x86.cab` inside it: the DLL is in there.

If the DLL is missing, the launcher says so when it starts.

## Install

1. Copy the launcher `FlatOut 2.sh` and the `flatout2` folder from the release zip into your `ports` folder.
2. Copy everything from your game's folder into `ports/flatout2/gamedata/`. About 3 GB are needed. A folder copied inside `gamedata/` (the game's folder itself, or a GOG installer's `app` folder) is found too: its content is moved up at the first launch.
3. Start `FlatOut 2` from the Ports menu.

**muOS:** if nothing happens when you start the game, the files lost their "executable" right on the way (a copy from a PC onto muOS's ext4 card can do that). Make `FlatOut 2.sh` and `flatout2/fo2.aarch64` executable over SSH: `chmod +x "/mnt/mmc/ROMS/Ports/FlatOut 2.sh" /mnt/mmc/ports/flatout2/fo2.aarch64`.

The first race after an install or an update can stutter for a moment: the port is filling its shader cache. It does not come back afterwards.

### Updating from 1.1.0

Replace `ports/flatout2/fo2.aarch64` and `FlatOut 2.sh` with the new ones, and copy the new `ports/flatout2/pad` folder. Your game files and your saves stay as they are. The launcher switches the game to its gamepad controls by itself.

### Updating from 1.0.0

Do the same, then delete the two old launchers (`FlatOut 2 [RK3326 - 30 FPS].sh` and `FlatOut 2 [H700 - FPS Unlock].sh`).

## Controls

The console is seen by the game as an Xbox gamepad: **steering is analog** on the left stick. On consoles without a stick, the d-pad steers progressively, like a stick pushed by the thumb. A small dead zone ignores a stick that drifts at rest.

| Button | In a race |
|---|---|
| Left stick / d-pad | Steer |
| South button | Accelerate, confirm |
| West button | Brake, reverse |
| East button | Handbrake, back |
| North button | Reset the car |
| R1 | Nitro |
| R2 / L2 | Shift up / down |
| Select | Change camera |
| Start | Pause |

The game's own Options > Controls menu can remap the controls and set the steering's dead zone, saturation and sensitivity. Your changes are kept.

| Combination | Action |
|---|---|
| **Select + L1** | Swaps A/B and X/Y, remembered. Use it once if your buttons are the wrong way round |
| **L2 + R2** | Shows or hides the FPS counter, which counts from that moment |
| **L1 + R2** | Screenshot, saved as `ports/flatout2/screenshot_N.ppm` |
| **Select + Start** | Quit |

## Online multiplayer

Choose **Online (PC)** or **Online (Zoom Platform)** in the multiplayer menu. OpenSpy lists the two editions separately. Choose the catalog that matches the room you want to join. A hosted room appears in the selected catalog.
