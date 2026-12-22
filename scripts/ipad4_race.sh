#!/bin/sh
# Run over USB with: ssh airmonitor-ipad 'sh -s' < scripts/ipad4_race.sh
# The iOS 10 test bundle registers fo2glesipad4:// and uses an isolated seed.
set -eu
# Pass --no-overlays only for a one-shot autopilot performance run.
case "${1:-}" in
    "") preset=default ;;
    --no-overlays) preset=no-overlays ;;
    --contact-check) preset=contact-check ;;
    --contact-native) preset=contact-native ;;
    --clip-check) preset=clip-check ;;
    --clip-native) preset=clip-native ;;
    --scene-cpu) preset=scene-cpu ;;
    --cache-ab) preset=cache-ab ;;
    --replay) preset=replay ;;
    *) echo "Expected --contact-check, --contact-native, --clip-check, --clip-native, --scene-cpu, --cache-ab, --replay, --no-overlays or no option" >&2; exit 2 ;;
esac
test -x /Applications/FO2GLES.app/FlatOut2
if ps -A -o comm | grep -q '^/Applications/FO2GLES.app/FlatOut2$'; then
    echo "Close the GLES player before a new cold run." >&2
    exit 1
fi
set -- $(grep -al 'com[.]misterrnobe[.]flatout2[.]ipad4' \
    /var/mobile/Containers/Data/Application/*/.com.apple.mobile_container_manager.metadata.plist)
test "$#" -eq 1 || { echo "Expected one iPad 4 player container." >&2; exit 1; }
cd "${1%/*}/Documents"
test -f scenario-seed/player001.sav || { echo "Missing isolated test profile." >&2; exit 1; }
test ! -e fo2-auto-play.once
test ! -e fo2-auto-race.once
previous=$(ls -t logs/*/session.log 2>/dev/null | head -1)
su mobile -c "cd '$PWD' && echo '$preset' > fo2-auto-race.once"
uiopen fo2glesipad4://race
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
    sleep 1
    latest=$(ls -t logs/*/session.log 2>/dev/null | head -1)
    if test ! -e fo2-auto-race.once && test -n "$latest" && test "$latest" != "$previous" &&
       grep -q 'one-shot race .*autopilot=1' "$latest"; then
        echo "$PWD/$latest"
        exit 0
    fi
done
# Do not leave an unconsumed launch request behind for the next manual game.
if test -f fo2-auto-race.once; then unlink fo2-auto-race.once; fi
echo "No new autopilot session. Check the iPad screen and player log." >&2
exit 1
