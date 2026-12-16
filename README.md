![FlatOut 2](images/flatout2-banner.jpg)

# FlatOut 2 for macOS and iOS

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

The macOS release and all iOS builds use native Metal scene and menu shaders. Unsupported draws are logged and skipped. The game still uses 32-bit D3D9 method tokens and data layouts. Host objects and render commands compile without the Direct3D SDK or generated COM interfaces. See the [rendering guide](docs/scene-preview.md) for profiling and compatibility builds.

Developer shader checks can use a local capture from your game. Run the developer engine with `FO2_SHADER_CAPTURE=work/metal/shaders` to collect shaders as they are drawn, then run `work/metal/fo2-metal --metal-check-shaders work/metal/shaders`. GPU fixture checks also accept `FO2_SHADER_FIXTURES` as the path to this directory.

## iPhone

The device build targets iOS 17 or later. Use your Xcode signing team and an iPhone with Developer Mode enabled.

### Prepare the iOS build

Use an Apple Silicon Mac with full Xcode and CMake, and your own compatible Windows installation of FlatOut 2. The [macOS build section](#build-from-source) lists the supported executable and required game files.

```sh
brew install llvm sdl2 python cmake
python3 -m venv work/venv
work/venv/bin/python -m pip install capstone==5.0.7 pefile==2024.8.26
work/venv/bin/python scripts/setup_macos.py --game-dir "/path/to/FlatOut 2"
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
python3 scripts/build_macos.py
./work/metal/fo2-metal gamedata --check-runtime
FO2_DEBUG_VIEW=ssr FO2_SSR_MATERIALS=1 ./work/metal/fo2-metal --metal-check
work/venv/bin/python scripts/check_ios_build.py
work/venv/bin/python scripts/ios_device.py checks --device YOUR_IPHONE_UDID
```

Both Apple builds generate `fo2-content.bin` from local archives. The
[portable FAC1 reader and model catalog](docs/scene-preview.md#portable-content-pack-121)
are also usable from a separate C++17 renderer. Use `--content-max-side 0`
to omit predecoded texture levels on storage-constrained targets.

Pass `--astc` to `scripts/build_ios.py` or `scripts/build_macos.py` to
include [ASTC 4×4 variants](docs/renderer-dependencies.md#cooked-astc-textures-134)
for GPUs without BC support. The first such build downloads and compiles
Arm astcenc locally. This option increases the size of the game bundle.

The macOS and iOS players omit the lifted D3DX code and run without a DLL file, including `--check-runtime`. Keep the original `d3dx9_30.dll` for lifting and material preparation on the Mac. The build creates a separate local compiler beside the player. Run `./work/metal/fo2-metal-effects gamedata --check-runtime` for the additional D3DX compiler tests.

The runtime and Metal checks exercise guest memory, GPU rendering and SSR. The iOS build audit checks the platform and architecture of the executable and objects. The iOS guide includes separate tests for the launcher, an isolated race and physical-device acceptance.

Keep game files, saves, generated source and build outputs out of Git.

## PortMaster upstream

The original Linux handheld port is available from the [upstream repository](https://github.com/badcats72/flatout2-portmaster).

## Credits

Bugbear Entertainment and Empire Interactive made the game. The recompilation runtime comes from the [NFSU2 recompiled port](https://github.com/manuelpllull/nfsu2-recompiled-r36s), built with [pcrecomp](https://github.com/sp00nznet/pcrecomp). See [third-party notices](THIRD_PARTY_NOTICES.md) and the [MIT license](LICENSE).
