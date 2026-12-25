#!/bin/sh
# On iPad, place alongside ipad4_race.sh in a new private directory.
# Optional argument: session.log of an already launched physics-check.
set -eu
cd "$(dirname "$0")"
umask 077
audit=check baseline=base
if test "${1:-}" = --rust; then
    audit=rcheck baseline=rbase optimized=rust
    shift
fi
mkdir running
trap 'rc=$?; echo "exit=$rc" >> status; rmdir running' EXIT
test ! -e results.tsv
printf 'run\tmode\tfps\tgameCPU_ms\trenderCPU_ms\tmotion\tlog\n' > results.tsv
sha256sum /var/FO2GLES/libFlatOut2.dylib > build.sha256
alive() {
    ps -p "$pid" -o comm= | grep -qx /Applications/FO2GLES.app/FlatOut2
}
run() {
    label=$1 mode=$2 log=$3
    case "$log" in /var/mobile/Containers/Data/Application/*/Documents/logs/*/session.log) ;; *) return 1;; esac
    dir=${log%/*}
    pid=${dir##*-}
    case "$pid" in ''|*[!0-9]*) return 1;; esac
    if test "$audit" = rcheck; then
        grep -q "FO2 RUST] preset=physics-$mode$" "$log"
        grep -q 'FO2 PHYSICS] preset=physics-safe tree=1 readers=1 decode=2 contact=4 wheels=2' "$log"
    else
        grep -q "FO2 PHYSICS] preset=physics-$mode " "$log"
    fi
    grep -q 'one-shot race .*autopilot=1' "$log"
    echo "$(date) $label $mode $log" >> status
    i=0
    while ! grep -q 'CPU RACE] end=complete cap restored' "$log"; do
        if ! alive || test "$i" -ge 60 || test -e STOP; then break; fi
        sleep 6
        i=$((i+1))
    done
    sleep 2
    if alive; then kill -TERM "$pid"; fi
    sleep 4
    cp "$log" "$label.log"
    test ! -e STOP
    grep -q 'CPU RACE] end=complete cap restored' "$label.log"
    test "$(grep -c 'CPU RACE] block=' "$label.log")" = 16
    if test "$audit" = rcheck; then
        grep -q 'FO2 FOREST] isolated profile 1, level 1, videos off' "$label.log"
        grep 'FO2 RUST]' "$label.log" > "$label.rust"
        if grep -Eq 'mismatch=|errors=[1-9]' "$label.rust"; then
            echo "Rust mismatch in $label" >> status
            exit 2
        fi
        used='[1-9][0-9]*'
        if test "$mode" = rbase; then used=0; fi
        for part in query island tire suspension; do
            grep -Eq "part=$part calls=[1-9][0-9]* used=$used fallback=[0-9]+ errors=0$" "$label.rust"
        done
        if test "$mode" = rcheck; then
            echo 'Rust audit passed' >> status
            return 0
        fi
    fi
    if test "$mode" = check; then
        grep -E 'FO2 (WHEEL|DECODE|CONTACT)]' "$label.log" > audit.txt
        for part in 'DECODE]' 'CONTACT]' 'part=terrain' 'part=plane' 'part=face' 'part=edge'; do
            grep -F "$part" audit.txt | grep -Eq 'calls=[1-9].*errors=[0-9]'
        done
        if grep -Ev 'WHEEL] part=face ' audit.txt | grep -Eq 'errors=[1-9]'; then
            echo 'non-face mismatch, stopped' >> status
            exit 2
        fi
        if grep -Eq 'part=face .*errors=[1-9]' audit.txt; then
            optimized=safe
            echo 'face mismatch, using lifted 005291D0 for all timed launches' >> status
        else
            optimized=native
            echo 'audit passed' >> status
        fi
        return 0
    fi
    grep 'CPU RACE] block=' "$label.log" > "$label.blocks"
    ms=0 game=0 render=0 n=0
    while read -r line; do
        n=$((n+1))
        case "$line" in *"block=$n mode=gles race=$((120+68*n)) frames=60 "*) ;; *) exit 3;; esac
        for field in $line; do
            case "$field" in
                ms=*) ms=$((ms+$(hundredths "${field#*=}")));;
                gameCPU=*) game=$((game+$(hundredths "${field#*=}")));;
                renderCPU=*) render=$((render+$(hundredths "${field#*=}")));;
            esac
        done
    done < "$label.blocks"
    sed -n '/CPU RACE] begin race=120/,/CPU RACE] end=complete/p' "$label.log" | grep 'FO2 PILOT]' > "$label.pilot"
    travel=0 prev=
    while read -r line; do
        xyz=${line#*xyz=}; xyz=${xyz%% *}
        x=${xyz%%.*}; z=${xyz##*,}; z=${z%%.*}
        if test -n "$prev"; then
            dx=$((x-px)); dz=$((z-pz)); travel=$((travel+${dx#-}+${dz#-}))
        fi
        px=$x pz=$z prev=1
    done < "$label.pilot"
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$label" "$mode" "$(decimal $((960000000/(ms/10))))" "$(decimal $((game/16)))" "$(decimal $((render/16)))" "$travel" "$log" >> results.tsv
    echo "$(date) $label motion=$travel" >> status
}
hundredths() {
    # Two decimal places as printed by the player. Avoid octal interpretation.
    echo $(( ${1%.*}*100 + 1${1#*.} - 100 ))
}
decimal() { printf '%d.%02d' "$(($1/100))" "$(($1%100))"; }
check=${1:-}
if test -z "$check"; then check=$(sh ipad4_race.sh "--physics-$audit"); fi
run check "$audit" "$check"
for trial in A1:"$baseline" B1:"$optimized" B2:"$optimized" A2:"$baseline"; do
    phase=${trial%:*} mode=${trial#*:}
    for attempt in 1 2; do
        test ! -e STOP
        sha256sum -c build.sha256
        session=$(sh ipad4_race.sh "--physics-$mode")
        run "$phase-$attempt" "$mode" "$session"
        if test "$travel" -ge 100; then
            echo "$phase-$attempt.log" >> accepted
            break
        fi
        echo "low movement $phase-$attempt" >> status
    done
done
if test -f accepted && test "$(wc -l < accepted)" -eq 4; then
    echo 'series finished' >> status
else
    echo 'incomplete, review low movement runs' >> status
    exit 4
fi
