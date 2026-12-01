#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
if [[ ! -x work/production/fo2 ]]; then
    echo "Сначала собери игру по инструкции в README.md." >&2
    exit 1
fi
launcher=work/production/FlatOut2
if [[ ! -x "$launcher" || runtime/host/macos_app_launcher.mm -nt "$launcher" ]]; then
    xcrun clang++ -std=c++17 -arch arm64 -mmacosx-version-min=13.0 -O2 -fobjc-arc runtime/host/macos_app_launcher.mm -framework AppKit -o "$launcher"
fi
exec "$launcher" --project "$PWD" "$@"
