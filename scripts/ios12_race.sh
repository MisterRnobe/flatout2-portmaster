#!/bin/sh
# Run on the device via ssh ... 'sh -s -- CONTAINER_UUID' < scripts/ios12_race.sh
# uiopen supports bundle IDs but does not pass player arguments.
set -eu
app=/Applications/FO2Metal.app
test -x "$app/FlatOut2"
if ps ax | grep -q ' /Applications/FO2[M]etal.app/FlatOut2'; then
    echo "Close FO2 Metal before starting a test race." >&2
    exit 1
fi
case "${1:-}" in
    ????????-????-????-????-????????????) ;;
    *) echo "Pass the FO2 Metal data container UUID" >&2; exit 1 ;;
esac
case "$1" in *[!0-9A-Fa-f-]*) exit 1 ;; esac
docs=/var/mobile/Containers/Data/Application/$1/Documents
cd "$docs"
test -f scenario-seed/player001.sav
previous=$(ls -t logs/*/session.log | head -1)
head -1 "$previous" | grep -q 'GPU=Apple A8 GPU guest-base=dynamic size=768MiB'
profile=${2:-full}
case "$profile" in base|lit|legacy-base|legacy-lit|hdr|smaa|full) ;; *) echo "Invalid race profile" >&2; exit 1 ;; esac
printf '%s' "$profile" > fo2-auto-race.once
uiopen com.misterrnobe.flatout2.ios
for i in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1
    if test ! -f fo2-auto-race.once; then
        latest=$(ls -t logs/*/session.log | head -1)
        echo "$docs/$latest"
        head -3 "$latest"
        exit 0
    fi
done
echo "Launch pending. Check device lock state." >&2
exit 1
