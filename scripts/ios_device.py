#!/usr/bin/env python3
"""Install/import/check on a physical iPhone, retaining private acceptance logs."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
import time
import uuid
from ios_graphics_options import add_graphics_options, graphics_arguments
from prepare_test_scenario import copy_asset

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'work/ios/device'
ASSETS = ('FlatOut2.exe', 'd3dx9_30.dll', 'filesystem', 'data.bfs', 'zoom_platform.bfs')


def command(args, name, timeout=60, allow_failure=False):
    OUT.mkdir(parents=True, exist_ok=True)
    arguments = list(map(str, args))
    option_at = arguments.index('--') if '--' in arguments else len(arguments)
    arguments[option_at:option_at] = ['--timeout', str(timeout)]
    invocation = ['xcrun', 'devicectl', *arguments]
    with (OUT / f'{name}.log').open('a') as log:
        log.write('\n' + ' '.join(invocation) + '\n')
        log.flush()
        result = subprocess.run(invocation, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode and not allow_failure:
        raise SystemExit(f'CoreDevice failed: {OUT / (name + ".log")}')
    return result.returncode


def copy_to(args, source, destination, name, timeout=60):
    command(['device', 'copy', 'to', '--device', args.device, '--domain-type', 'appDataContainer',
             '--domain-identifier', args.bundle_id, '--source', source,
             '--destination', destination, '--remove-existing-content', 'false'], name, timeout)


def copy_from(args, source, destination, name, allow_failure=False):
    return command(['device', 'copy', 'from', '--device', args.device, '--domain-type', 'appDataContainer',
                    '--domain-identifier', args.bundle_id, '--source', source,
                    '--destination', destination], name, allow_failure=allow_failure)


def check(args, mode):
    token = str(uuid.uuid4())
    print(f'Launching {mode}, run {token}', flush=True)
    command(['device', 'process', 'launch', '--device', args.device, '--terminate-existing',
             args.bundle_id, '--', f'--ios-mode={mode}', f'--ios-run-id={token}'], f'launch-{mode}')
    deadline = time.monotonic() + args.wait
    result_file = OUT / f'{mode}-{token}.json'
    while time.monotonic() < deadline:
        time.sleep(2)
        if copy_from(args, 'Documents/ios-last-result.json', result_file, f'poll-{mode}', True):
            continue
        try:
            report = json.loads(result_file.read_text())
        except (OSError, ValueError):
            continue
        if report.get('run_id') != token or report.get('state') == 'running':
            continue
        copy_from(args, 'Documents/logs', OUT / 'logs', 'collect-logs')
        print(json.dumps(report, indent=2), flush=True)
        if not report.get('physical'):
            raise SystemExit('Simulator results cannot pass physical-device acceptance')
        if report.get('mode') != mode or report.get('exit_code') != 0:
            raise SystemExit(f'{mode} failed/unavailable; inspect {OUT / "logs"}')
        return
    copy_from(args, 'Documents/logs', OUT / 'logs', 'collect-timeout-logs', True)
    raise SystemExit(f'No successful {mode} completion before timeout; inspect {OUT}')


def race(args):
    token = str(uuid.uuid4())
    command(['device', 'process', 'launch', '--device', args.device, '--terminate-existing',
             args.bundle_id, '--', '--ios-mode=race', f'--ios-run-id={token}', *args.graphics], 'launch-race')
    deadline = time.monotonic() + args.wait
    report_path = OUT / f'race-{token}.json'
    scenario_path = OUT / f'race-{token}-scenario.json'
    while time.monotonic() < deadline:
        time.sleep(2)
        if copy_from(args, 'Documents/ios-last-result.json', report_path, 'poll-race', True):
            continue
        report = json.loads(report_path.read_text())
        if report.get('run_id') != token:
            continue
        if not report.get('physical') or report.get('state') == 'failed':
            raise SystemExit(f'Physical race startup failed: {report}')
        session = Path(report['session']).name
        if copy_from(args, f'Documents/logs/{session}/scenario.json', scenario_path, 'poll-race-scenario', True):
            continue
        try:
            scenario = json.loads(scenario_path.read_text())
        except ValueError:
            continue
        if scenario.get('state') not in ('ready', 'failed', 'cancelled'):
            continue
        if args.benchmark and scenario['state'] == 'ready':
            destination = OUT / 'benchmarks' / token
            destination.mkdir(parents=True, exist_ok=True)
            metrics = destination / 'benchmark.json'
            if copy_from(args, f'Documents/logs/{session}/benchmark.json', metrics, 'poll-benchmark', True):
                continue
            scenario['benchmark'] = json.loads(metrics.read_text())
            for artifact in ('session.log', 'scenario.json', 'captures'):
                copy_from(args, f'Documents/logs/{session}/{artifact}', destination / artifact, 'collect-benchmark')
            print(f'Benchmark artifacts: {destination}', flush=True)
        else:
            copy_from(args, 'Documents/logs', OUT / 'logs', 'collect-race-logs')
        print(json.dumps(dict(physical=True, run_id=token, session=session, scenario=scenario), indent=2), flush=True)
        if scenario['state'] != 'ready':
            raise SystemExit(f'Physical race scenario {scenario["state"]}')
        return
    copy_from(args, 'Documents/logs', OUT / 'logs', 'collect-race-timeout-logs', True)
    raise SystemExit(f'No physics/presentation-confirmed race before timeout; inspect {OUT}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('devices', 'probe', 'install', 'import', 'seed-race', 'runtime',
                                         'resources', 'metal', 'checks', 'play', 'race', 'logs'))
    parser.add_argument('--device')
    parser.add_argument('--bundle-id', default='com.misterrnobe.flatout2.ios')
    parser.add_argument('--app', type=Path, default=ROOT / 'work/ios/iphoneos/Release-iphoneos/FlatOut2.app')
    parser.add_argument('--game', type=Path, default=ROOT / 'gamedata')
    parser.add_argument('--wait', type=int, default=180)
    parser.add_argument('--runtime-only', action='store_true', help='Import only EXE/DLL/filesystem for headless tests')
    add_graphics_options(parser)
    args = parser.parse_args()
    args.graphics = graphics_arguments(parser, args, args.action)
    if args.action == 'devices':
        command(['list', 'devices', '--json-output', OUT / 'devices.json'], 'devices')
        print((OUT / 'devices.log').read_text())
        return
    if not args.device:
        parser.error('--device is required; use devices to list physical phones')
    if args.action == 'probe':
        probe = args.app.parent / 'FlatOut2MemoryProbe.app'
        command(['device', 'install', 'app', '--device', args.device, probe], 'memory-probe-install', 120)
        command(['device', 'process', 'launch', '--device', args.device, '--terminate-existing',
                 args.bundle_id], 'memory-probe-launch')
        destination = OUT / 'memory-probe.json'
        for _ in range(20):
            time.sleep(1)
            if copy_from(args, 'Documents/memory-probe.json', destination, 'memory-probe-copy', True):
                continue
            report = json.loads(destination.read_text())
            fixed = [a for a in report.get('attempts', []) if a.get('base') == '0x7000000000' and not a.get('anywhere')]
            if not fixed:
                continue
            print(json.dumps(report, indent=2), flush=True)
            if not report.get('physical') or not fixed[0].get('passed'):
                raise SystemExit('Fixed 4 GiB window did not pass on the physical device')
            return
        raise SystemExit('No fresh fixed-base memory-probe result')
    elif args.action == 'install':
        command(['device', 'install', 'app', '--device', args.device, args.app], 'install', 180)
    elif args.action == 'import':
        # Merge only immutable inputs; never copy/delete an existing device save.
        assets = ASSETS[:3] if args.runtime_only else ASSETS
        for name in assets:
            if not (args.game / name).is_file():
                raise SystemExit(f'Missing local game asset: {args.game / name}')
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='asset-import-', dir=OUT) as temporary:
            for name in assets:
                print(f'Staging {name}', flush=True)
                copy_asset(args.game / name, Path(temporary) / name)
            copy_to(args, temporary, 'Documents/gamedata', 'import-assets', 1800)
    elif args.action == 'seed-race':
        # Only the isolated automation seed; never Documents/gamedata/Savegame.
        if not (args.game / 'Savegame').is_dir():
            raise SystemExit('Local Savegame is required for an isolated auto-race seed')
        copy_to(args, args.game / 'Savegame', 'Documents/scenario-seed', 'import-race-seed')
    elif args.action == 'checks':
        for mode in ('runtime', 'resources', 'metal'):
            check(args, mode)
    elif args.action in ('runtime', 'resources', 'metal'):
        check(args, args.action)
    elif args.action == 'race':
        race(args)
    elif args.action == 'play':
        command(['device', 'process', 'launch', '--device', args.device, '--terminate-existing',
                 args.bundle_id, '--', f'--ios-mode={args.action}', *args.graphics], f'launch-{args.action}')
        print('Launched; this is not menu/race acceptance. Inspect the phone and collect logs.')
    elif args.action == 'logs':
        copy_from(args, 'Documents/logs', OUT / 'logs', 'collect-logs')


if __name__ == '__main__':
    main()
