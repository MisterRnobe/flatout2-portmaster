#!/usr/bin/env python3
"""Exercise the iOS host in an isolated Simulator; never device acceptance."""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import subprocess
import time
import uuid
from ios_graphics_options import add_graphics_options, graphics_arguments, pilot_motion

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'work/ios/simulator'


def sim(*args):
    result = subprocess.run(['xcrun', 'simctl', *map(str, args)], capture_output=True, text=True)
    OUT.mkdir(parents=True, exist_ok=True)
    with (OUT / 'commands.log').open('a') as log:
        log.write('simctl ' + ' '.join(map(str, args)) + '\n' + result.stdout + result.stderr + '\n')
    if result.returncode:
        raise SystemExit(result.stderr)
    return result.stdout.strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', default=None)
    parser.add_argument('--mode', choices=('runtime', 'resources', 'metal', 'checks', 'play', 'race'), default='checks')
    parser.add_argument('--wait', type=int, default=180)
    parser.add_argument('--prepare-only', action='store_true', help='Install/copy private inputs without launching (for XCTest)')
    add_graphics_options(parser)
    args = parser.parse_args()
    args.graphics = graphics_arguments(parser, args, args.mode)
    device = args.device or (ROOT / 'work/ios/simulator-udid.txt').read_text().strip()
    app = ROOT / 'work/ios/iphonesimulator/Release-iphonesimulator/FlatOut2.app'
    bundle = plistlib.loads((app / 'Info.plist').read_bytes())['CFBundleIdentifier']
    sim('install', device, app)
    container = Path(sim('get_app_container', device, bundle, 'data'))
    documents = container / 'Documents'
    documents.mkdir(parents=True, exist_ok=True)
    if args.mode == 'race' and not (documents / 'scenario-seed').exists():
        shutil.copytree(ROOT / 'gamedata/Savegame', documents / 'scenario-seed')
    if args.prepare_only:
        print(f'Prepared private Simulator inputs: {documents}')
        return
    modes = ('runtime', 'resources', 'metal') if args.mode == 'checks' else (args.mode,)
    for mode in modes:
        token = str(uuid.uuid4())
        print(f'Simulator: launching {mode} ({token})', flush=True)
        sim('launch', '--terminate-running-process', device, bundle,
            f'--ios-mode={mode}', f'--ios-run-id={token}', *args.graphics)
        if mode == 'play':
            print('Launched. Inspect screenshot/logs; this is not physical iPhone acceptance.')
            return
        deadline = time.monotonic() + args.wait
        while time.monotonic() < deadline:
            time.sleep(1)
            try:
                report = json.loads((documents / 'ios-last-result.json').read_text())
            except (OSError, ValueError):
                continue
            if report.get('run_id') != token:
                continue
            if mode == 'race':
                scenario = Path(report['session']) / 'scenario.json'
                if scenario.exists():
                    try:
                        status = json.loads(scenario.read_text())
                    except ValueError:
                        continue
                    if args.autopilot and status.get('state') == 'ready':
                        log = Path(report['session']) / 'session.log'
                        motion = pilot_motion(log.read_text(errors='replace')) if log.exists() else None
                        if not motion:
                            continue
                        status['autopilot'] = motion
                    if args.benchmark and status.get('state') == 'ready':
                        benchmark = Path(report['session']) / 'benchmark.json'
                        if not benchmark.exists():
                            continue
                        status['benchmark'] = json.loads(benchmark.read_text())
                    if status.get('state') in ('ready', 'failed', 'cancelled'):
                        print(json.dumps(status, indent=2), flush=True)
                        break
            elif report.get('state') != 'running':
                print(json.dumps(report, indent=2), flush=True)
                break
        else:
            raise SystemExit(f'Simulator {mode} did not complete; inspect {documents / "logs"}')
        if args.benchmark:
            destination = OUT / 'benchmarks' / token
            shutil.copytree(Path(report['session']), destination)
            print(f'Benchmark artifacts: {destination}', flush=True)
        else:
            shutil.copytree(documents / 'logs', OUT / 'logs', dirs_exist_ok=True)
            sim('io', device, 'screenshot', '--display=1', OUT / f'{mode}.png')
        if mode == 'race' and status.get('state') != 'ready':
            raise SystemExit(f'Simulator race scenario {status.get("state")}')
        if mode != 'race' and report.get('exit_code') != 0:
            raise SystemExit(f'Simulator {mode} failed/unavailable ({report.get("exit_code")})')
    print('Simulator checks finished; physical iPhone acceptance is separate.')


if __name__ == '__main__':
    main()
