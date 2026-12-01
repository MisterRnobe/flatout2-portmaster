#!/bin/bash
# Build the portable dependencies and release app from an owned Zoom-compatible installation.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# != 1 ]]; then echo "Usage: $0 '/path/to/FlatOut 2'" >&2; exit 2; fi
export MACOSX_DEPLOYMENT_TARGET=13.0
mkdir -p work
python3 -m venv work/venv
py="$PWD/work/venv/bin/python"
"$py" -m pip install capstone==5.0.7 pefile==2024.8.26
"$py" scripts/setup_macos.py --metal-only --game-dir "$1"
prefix="$PWD/work/portable-sdk"
build_sdl() {
    local name="$1" repo="$2" rev="$3" source="work/portable-$1-src" build="work/portable-$1-build"
    shift 3
    if [[ ! -d "$source" ]]; then git clone "https://github.com/libsdl-org/$repo.git" "$source"; git -C "$source" checkout --detach "$rev"; fi
    [[ "$(git -C "$source" rev-parse HEAD)" == "$rev" ]] || { echo "Unexpected $name revision in $source" >&2; exit 1; }
    cmake -S "$source" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" "$@"
    cmake --build "$build" --parallel "${JOBS:-6}"
    cmake --install "$build"
}
build_sdl sdl3 SDL 829a65d769d935c4852f8159e964312c0957260a -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF
build_sdl sdl2 sdl2-compat e4df8a55f20da762290a78c2bbe8f8d89d01486a -DSDL2COMPAT_STATIC=OFF
"$py" scripts/build_video_macos.py
"$py" scripts/lift_macos.py
"$py" scripts/build_macos.py --renderer metal --production
"$py" scripts/research_water_physics.py --output work/production/catalog
output="work/dist/$(date -u +%Y%m%dT%H%M%SZ)/FlatOut 2.app"
"$py" scripts/package_macos_app.py --output "$output"
