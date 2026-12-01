#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
scene="${FO2_TEST_SCENE-derby-puddle}"
case "${1:-}" in
    --derby) scene=derby-puddle; shift ;;
    --stone-skipping) scene=stone-skipping; shift ;;
esac
if [[ "${1:-}" == --mode || "$scene" == stone-skipping ]]; then
    mode=rt
    if [[ "${1:-}" == --mode ]]; then
        [[ $# -ge 2 ]] || { echo 'Expected standard, ssr or rt' >&2; exit 2; }
        mode="$2"; shift 2
    fi
    source scripts/reflection_mode.sh
    fo2_apply_reflection_mode "$mode"
    export FO2_TEST_SCENE="$scene" FO2_VIDEOS=0
    if [[ "$scene" == stone-skipping ]]; then
        export FO2_DERBY_BENCHMARK=0 FO2_RT_DIVISOR="${FO2_RT_DIVISOR:-2}"
    else
        export FO2_DERBY_BENCHMARK=1
    fi
    exec ./TestMetalWater.command --auto-race "$@"
fi
# Reuse the same RT preflight and isolated data. The scene bootstrap loads
# the profile directly; no frontend menu-key navigator is used.
export FO2_REFLECTION_MODE=rt
export FO2_TEST_SCENE="$scene"
if [[ "$scene" == derby-puddle ]]; then
    export FO2_DERBY_BENCHMARK=1
    export FO2_RT_WATER_CAPTURE="${FO2_RT_WATER_CAPTURE:-0}" FO2_SSR_CAPTURE="${FO2_SSR_CAPTURE:-0}"
fi
if [[ -n "$FO2_TEST_SCENE" ]]; then export FO2_VIDEOS=0; fi
export FO2_WATER_LEGACY_CUBE="${FO2_WATER_LEGACY_CUBE:-0}"
export FO2_WATER_REPLACE_REFLECTION="${FO2_WATER_REPLACE_REFLECTION:-1}"
export FO2_WATER_REFLECTION_GAIN="${FO2_WATER_REFLECTION_GAIN:-1}"
echo "Scene: ${FO2_TEST_SCENE:-legacy menu route}; loading first, then the prepared scene."
echo "Legacy puddle cubemap: $FO2_WATER_LEGACY_CUBE (0 = removed before lighting)"
echo "Puddle environment replacement: $FO2_WATER_REPLACE_REFLECTION (1 = enabled; bypassed with legacy cubemap off)"
echo "Puddle reflection visibility gain: $FO2_WATER_REFLECTION_GAIN (1 = original strength)"
exec ./TestMetalWater.command --rt-water --auto-race "$@"
