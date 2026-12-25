#!/bin/sh
# Run from the checkout root with ANGLE_LIB pointing to the ANGLE libraries.
set -eu
: "${ANGLE_LIB:?Point ANGLE_LIB at the directory containing libEGL and libGLESv2}"
out=work/ios/ipad4/terrain-check
mkdir -p "$out/OpenGLES/ES2"
cat > "$out/OpenGLES/ES2/gl.h" <<'HEADER'
#pragma once
#include "SDL_opengles2_khrplatform.h"
#include "SDL_opengles2_gl2platform.h"
#include "SDL_opengles2_gl2.h"
HEADER
c++ -DFO2_GLES2 -std=c++17 -I"$out" -Iwork/ios/SDL/include -I. -Iruntime/gles2 \
    tests/gles_terrain_check.cpp runtime/gles2/frontend.cpp runtime/gles2/storage.cpp \
    -L"$ANGLE_LIB" -lEGL -lGLESv2 -o "$out/check"
DYLD_LIBRARY_PATH="$ANGLE_LIB" "$out/check"
