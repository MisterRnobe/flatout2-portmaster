#!/usr/bin/env python3
"""Exercise real UIKit buttons using XCTest on one explicitly selected Simulator."""
import argparse
from datetime import datetime, timezone
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', help='Simulator UDID; defaults to the owned FlatOut2 Simulator')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--interactive', action='store_true', help='Consume JSON UI commands for bounded exploratory checks')
    modes.add_argument('--launcher', action='store_true', help='Check the graphics choices and their persistence')
    args = parser.parse_args()
    device = args.device or (ROOT / 'work/ios/simulator-udid.txt').read_text().strip()
    subprocess.run([sys.executable, str(ROOT / 'scripts/ios_simulator.py'), '--device', device,
                    '--mode', 'race', '--prepare-only'], check=True)
    stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    out = ROOT / 'work/ios/ui-tests' / stamp
    shutil.copytree(ROOT / 'tests/ios_ui', out)
    (out / 'commands').mkdir()
    method = 'testLauncherGraphics' if args.launcher else (
        'testInteractiveControls' if args.interactive else 'testRacePauseResume')
    command = ['xcodebuild', '-project', str(out / 'Controls.xcodeproj'), '-scheme', 'Controls',
               '-destination', 'id=' + device, '-derivedDataPath', str(out / 'build'),
               '-resultBundlePath', str(out / 'result.xcresult'),
               '-only-testing:Controls/Controls/' + method, 'CODE_SIGNING_ALLOWED=NO', 'test']
    print(f'UI test: {method}\nLogs/results: {out}\nCommands: {out / "commands"}', flush=True)
    with (out / 'test.log').open('w') as log:
        result = subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'UI test failed; inspect {out / "test.log"}')
    subprocess.run(['xcrun', 'xcresulttool', 'export', 'attachments', '--path', str(out / 'result.xcresult'),
                    '--output-path', str(out / 'attachments')], check=True)
    print('PASS: Simulator UI test; physical iPhone acceptance is separate.')


if __name__ == '__main__':
    main()
