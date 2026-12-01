#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
source scripts/reflection_mode.sh
mode="${FO2_REFLECTION_MODE:-}"
if [[ "${1:-}" == --mode ]]; then
    [[ $# -ge 2 ]] || { echo 'Usage: Launch.command [--mode standard|ssr|rt]'; exit 2; }
    mode="$2"; shift 2
fi
if [[ -z "$mode" ]]; then
    mkdir -p work/metal
    picker=work/metal/reflection-picker
    if [[ ! -x "$picker" || runtime/host/reflection_picker.mm -nt "$picker" ]]; then
        xcrun clang++ -std=c++17 -mmacosx-version-min=13.0 -fobjc-arc runtime/host/reflection_picker.mm -framework AppKit -o "$picker"
    fi
    choice="$("$picker")"
    [[ "$choice" != cancel ]] || exit 0
    mode="$choice"
fi
fo2_apply_reflection_mode "$mode"
[[ -x work/metal/fo2-metal ]] || { echo 'Metal executable is missing. Build it first.' >&2; exit 1; }
if [[ "$mode" != standard ]]; then
    catalog=work/metal/water-physics-research/catalog
    if [[ ! -s "$catalog/signatures.tsv" ]]; then
        python3 scripts/research_water_physics.py --output "$catalog"
    fi
    export FO2_WATER_PHYSICS_SIGNATURES="$PWD/$catalog/signatures.tsv"
    export FO2_DEBUG_STATUS="$PWD/work/metal/debug-view.json"
else
    unset FO2_WATER_PHYSICS_SIGNATURES
fi
if [[ "$mode" == rt ]]; then
    echo 'Checking experimental RT support; SSR fallback is disabled.'
    ./work/metal/fo2-metal --metal-check-raytracing-water
fi
echo "Reflection mode: $mode (native Metal renderer)"
exec ./PlayMetal.command "$@"
