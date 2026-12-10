![FlatOut 2](images/flatout2-banner.jpg)

# FlatOut 2 for Apple Silicon

## Play on Mac

The macOS port runs natively on Apple Silicon using Metal. Open **FlatOut 2.app**, choose a resolution, windowed or full-screen display, FPS limit, graphics mode and game language, then click **Играть**. The launcher remembers your choices. The in-game panel shows FPS and the active mode.

| Graphics mode | Reflections |
| --- | --- |
| Standard | The game's original reflections |
| SSR | Screen-space reflections from the visible frame and its depth buffer |

Both modes use rasterization. Ray tracing and in-game reflection switching are available through the developer launcher.

### Build from source

You need an Apple Silicon Mac, Xcode Command Line Tools, Homebrew and your own compatible Windows installation of FlatOut 2. A Steam installation in CrossOver can supply the files. The supported macOS executable and required archives are listed in the [macOS build guide](MACOS.md#build-and-play-on-macos). From the source checkout:

```sh
brew install llvm sdl2 cmake python
./scripts/build_release_macos.sh "/path/to/FlatOut 2"
```

Open the resulting `work/dist/<timestamp>/FlatOut 2.app` on an Apple Silicon Mac running macOS 13 or later. To play with the profiles in your source checkout, double-click `Launch.command`. The app stores its own profiles under `~/Library/Application Support/FlatOut2Metal/gamedata/Savegame`. Instructions for packaging a ZIP and running RT experiments are in the [macOS guide](MACOS.md).

## PortMaster upstream

The original Linux handheld port is available from the [upstream repository](https://github.com/badcats72/flatout2-portmaster).

## Credits

Bugbear Entertainment and Empire Interactive made the game. The recompilation runtime comes from the [NFSU2 recompiled port](https://github.com/manuelpllull/nfsu2-recompiled-r36s), built with [pcrecomp](https://github.com/sp00nznet/pcrecomp). See [third-party notices](THIRD_PARTY_NOTICES.md) and the [MIT license](LICENSE).

This project is not affiliated with or endorsed by the game's rights holders. FlatOut is a trademark of its respective owner.
