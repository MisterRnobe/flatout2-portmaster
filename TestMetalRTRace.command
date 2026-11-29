#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
# Reuse the same RT preflight and isolated data. The scene bootstrap loads
# the profile directly; no frontend menu-key navigator is used.
export FO2_TEST_SCENE="${FO2_TEST_SCENE-derby-puddle}"
if [[ -n "$FO2_TEST_SCENE" ]]; then export FO2_VIDEOS=0; fi
export FO2_WATER_LEGACY_CUBE="${FO2_WATER_LEGACY_CUBE:-0}"
export FO2_WATER_REPLACE_REFLECTION="${FO2_WATER_REPLACE_REFLECTION:-1}"
export FO2_WATER_REFLECTION_GAIN="${FO2_WATER_REFLECTION_GAIN:-1}"
echo "Scene: ${FO2_TEST_SCENE:-legacy menu route}; loading first, then the prepared scene."
echo "Legacy puddle cubemap: $FO2_WATER_LEGACY_CUBE (0 = removed before lighting)"
echo "Puddle environment replacement: $FO2_WATER_REPLACE_REFLECTION (1 = enabled; bypassed with legacy cubemap off)"
echo "Puddle reflection visibility gain: $FO2_WATER_REFLECTION_GAIN (1 = original strength)"
exec ./TestMetalWater.command --rt-water --auto-race "$@"
