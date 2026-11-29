#!/usr/bin/env python3
"""Generate/build a real iOS Xcode project without reusing desktop objects."""
import argparse
from datetime import datetime, timezone
import os
from pathlib import Path
import shutil
import subprocess
from build_ios_app_icon import build_app_icon
from build_video_ios import build as build_video

ROOT = Path(__file__).resolve().parents[1]
SDL_COMMIT = '5d249570393f7a37e037abf22cd6012a4cc56a71'  # SDL release-2.32.10


def run(command, log):
    print(' '.join(map(str, command)), flush=True)
    result = subprocess.run(list(map(str, command)), cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'Command failed ({result.returncode}); see {log.name}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), default='iphoneos')
    parser.add_argument('--configure-only', action='store_true')
    parser.add_argument('--team', default='')
    parser.add_argument('--bundle-id', default='com.misterrnobe.flatout2.ios')
    parser.add_argument('--sign', action='store_true')
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--target', choices=('FlatOut2', 'FlatOut2MemoryProbe'), default='FlatOut2')
    parser.add_argument('--guest-base', default='0x7000000000')
    parser.add_argument('--extended-memory', action='store_true')
    args = parser.parse_args()
    guest_base = int(args.guest_base, 0)
    if guest_base < 0x100000000 or guest_base & 0xffff or guest_base + 0x100000000 > 2**64:
        parser.error('--guest-base must be a valid aligned 64-bit guest window')
    ios = ROOT / 'work/ios'
    ios.mkdir(parents=True, exist_ok=True)
    sdl = ios / 'SDL'
    if not sdl.exists():
        with (ios / 'dependency.log').open('w') as log:
            run(['git', 'clone', '--depth', '1', '--branch', 'release-2.32.10',
                 'https://github.com/libsdl-org/SDL.git', sdl], log)
    if subprocess.check_output(['git', '-C', str(sdl), 'rev-parse', 'HEAD'], text=True).strip() != SDL_COMMIT:
        raise SystemExit('Unexpected SDL revision; use the pinned iOS dependency')
    include = ios / 'include'
    include.mkdir(exist_ok=True)
    # These are platform-neutral generated headers, never desktop .o/.a/.dylib files.
    for source in (ROOT / 'work/macos/include').glob('*.h'):
        target = include / source.name
        if not target.exists() or source.read_bytes() != target.read_bytes():
            shutil.copy2(source, target)
    with (ios / 'interfaces.log').open('w') as log:
        run(['python3', 'scripts/generate_metal_interfaces.py'], log)
    build = ios / args.sdk
    build.mkdir(exist_ok=True)
    icon_catalog = None
    if args.target == 'FlatOut2':
        icon_catalog = build_app_icon(ROOT / 'gamedata/FlatOut2.exe', build)
        build_video(args.sdk, args.jobs)
    with (build / 'configure.log').open('w') as log:
        run(['cmake', '-S', 'ios', '-B', build, '-G', 'Xcode', '-DCMAKE_SYSTEM_NAME=iOS',
             f'-DCMAKE_OSX_SYSROOT={args.sdk}', '-DCMAKE_OSX_ARCHITECTURES=arm64',
             '-DCMAKE_OSX_DEPLOYMENT_TARGET=17.0', f'-DFO2_TEAM={args.team}',
             f'-DFO2_BUNDLE_ID={args.bundle_id}', f'-DFO2_APP_ICON_CATALOG={icon_catalog or ""}',
             f'-DFO2_GUEST_BASE={hex(guest_base)}',
             f'-DFO2_EXTENDED_MEMORY={"ON" if args.extended_memory else "OFF"}'], log)
    if not args.configure_only:
        with (build / 'build.log').open('w') as log:
            command = ['xcodebuild', '-project', build / 'FlatOut2IOS.xcodeproj',
                       '-scheme', args.target, '-configuration', 'Release',
                       '-sdk', args.sdk, '-jobs', str(args.jobs),
                       f'CODE_SIGNING_ALLOWED={"YES" if args.sign else "NO"}']
            if args.sign:
                if not args.team:
                    raise SystemExit('--sign requires --team')
                command += ['-allowProvisioningUpdates', f'DEVELOPMENT_TEAM={args.team}']
            try:
                run(command + ['build'], log)
            finally:
                log.flush()
                stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
                shutil.copy2(build / 'build.log', build / f'build-{stamp}.log')
    print(f'Project: {build}/FlatOut2IOS.xcodeproj\nLogs: {build}')


if __name__ == '__main__':
    main()
