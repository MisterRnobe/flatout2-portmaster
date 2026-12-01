#!/bin/bash
# Developer reflection settings. Explicit values replace inherited diagnostic flags.
fo2_apply_reflection_mode() {
    case "$1" in standard|ssr|rt) ;; *) echo "Unknown reflection mode: $1" >&2; return 2 ;; esac
    export FO2_REFLECTION_MODE="$1" FO2_LAUNCH_PROFILE="$1"
    export FO2_TEST_SCENARIO=manual FO2_TEST_SCENE= FO2_TEST_LEVEL=
    export FO2_RT_GEOMETRY_CAPTURE=0 FO2_RT_LIVE_DIAGNOSTIC=0 FO2_RT_PREFLIGHT=0
    export FO2_SSR_MATERIALS=1 FO2_WATER_REPLACE_REFLECTION=0 FO2_WATER_REFLECTION_GAIN=1
    export FO2_MEMORY_CHECK=0 FO2_METAL_VALIDATE_GAME=0 FO2_SSR_CAPTURE=0 FO2_RT_WATER_CAPTURE=0
    unset FO2_GAME_DIR FO2_METAL_SESSION_DIR FO2_METAL_BINARY FO2_AUTOPRESS FO2_AUTORESET NFSU2_KEY_SCRIPT NFSU2_AUTODRIVE FO2_PARTICLE_CAPTURE FO2_HUD_TRACE
    case "$1" in
        standard) export FO2_DEBUG_VIEW=off FO2_RT_WATER=0 FO2_WATER_LEGACY_CUBE=1 ;;
        ssr) export FO2_DEBUG_VIEW=ssr FO2_RT_WATER=0 FO2_WATER_LEGACY_CUBE=0 ;;
        rt) export FO2_DEBUG_VIEW=ssr FO2_RT_WATER=1 FO2_WATER_LEGACY_CUBE=0 ;;
    esac
}
