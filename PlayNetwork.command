#!/bin/bash
set -uo pipefail
cd "$(dirname "$0")"
export FO2_NET_TRACE=1
export FO2_LAUNCH_PROFILE=network
export FO2_METAL_SESSION_DIR="${FO2_METAL_SESSION_DIR:-$PWD/work/metal/runs/$(date -u +%Y%m%dT%H%M%SZ)-network-$$}"
./Play.command "$@"
status=$?
printf '\nReplaying the captured OpenSpy master-list request...\n'
python3 scripts/replay_openspy.py --session "$FO2_METAL_SESSION_DIR/network-trace"
printf '\nGame exit code: %s\n' "$status"
read -r -p "Press Enter to close..." _answer
exit "$status"
