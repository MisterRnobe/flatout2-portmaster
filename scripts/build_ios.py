#!/usr/bin/env python3
"""Generate/build a real iOS Xcode project without reusing desktop objects."""
import argparse
import os
from datetime import datetime, timezone
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile
from build_ios_app_icon import build_app_icon
from build_video_ios import build as build_video
from ios_game_files import game_files
from refresh_guest_hooks import refresh as refresh_guest_hooks

ROOT = Path(__file__).resolve().parents[1]
SDL_COMMIT = '5d249570393f7a37e037abf22cd6012a4cc56a71'  # SDL release-2.32.10


def run(command, log):
    print(' '.join(map(str, command)), flush=True)
    result = subprocess.run(list(map(str, command)), cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'Command failed ({result.returncode}); see {log.name}')


def package_ipa(app: Path, destination: Path, assets: tuple[str, ...]):
    files = {file.relative_to(app).as_posix(): file for file in app.rglob('*') if file.is_file()}
    required = {'FlatOut2', 'Info.plist', 'PkgInfo', 'licenses/Port-license.txt', 'licenses/THIRD_PARTY_NOTICES.md',
                'licenses/SDL2-license.txt', 'licenses/FFmpeg-license.txt',
                '_CodeSignature/CodeResources', 'embedded.mobileprovision', 'gamedata/fo2-materials.bin',
                'gamedata/fo2-content.bin'}
    required.update(path.relative_to(ROOT / 'ios/Resources').as_posix()
                    for path in (ROOT / 'ios/Resources').glob('*.lproj/Localizable.strings'))
    game_entries = {f'gamedata/{name}' for name in assets}
    required.update(game_entries)
    optional = {'Assets.car', 'AppIcon60x60@2x.png', 'AppIcon76x76@2x~ipad.png'}
    if unexpected := files.keys() - required - optional:
        raise SystemExit(f'Unexpected files in {app}: {sorted(unexpected)}')
    if missing := required - files.keys():
        raise SystemExit(f'Missing files in {app}: {sorted(missing)}')
    if any(path.is_symlink() for path in app.rglob('*')):
        raise SystemExit(f'Unexpected symlink in {app}')
    with (app / 'Info.plist').open('rb') as source:
        if plistlib.load(source).get('CFBundleSupportedPlatforms') != ['iPhoneOS']:
            raise SystemExit(f'Expected a device build: {app}')

    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        staged = Path(temp) / destination.name
        with ZipFile(staged, 'w', compression=ZIP_DEFLATED, compresslevel=3) as ipa:
            for name, source in sorted(files.items()):
                ipa.write(source, f'Payload/{app.name}/{name}',
                          compress_type=ZIP_STORED if name in game_entries else ZIP_DEFLATED)
        staged.replace(destination)
    print(f'IPA: {destination} ({destination.stat().st_size:,} bytes)')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), default='iphoneos')
    parser.add_argument('--developer-dir', type=Path, help='Xcode Contents/Developer for target builds only')
    parser.add_argument('--iphone6', action='store_true', help='Build the separate arm64 iOS 12 Metal player')
    parser.add_argument('--iphone6-data', type=Path, help='Bundle a compact data.bfs for the iOS 12 player')
    parser.add_argument('--configure-only', action='store_true')
    parser.add_argument('--team', default='')
    parser.add_argument('--bundle-id', default='com.misterrnobe.flatout2.ios')
    parser.add_argument('--sign', action='store_true')
    parser.add_argument('--astc', action='store_true', help='Cook ASTC 4x4 texture variants')
    parser.add_argument('--content-max-side', type=int, default=128, help='Largest prepared RGBA mip side, 0 to omit pixels')
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--target', choices=('FlatOut2', 'FlatOut2MemoryProbe'), default='FlatOut2')
    parser.add_argument('--guest-base', default='0x7000000000')
    parser.add_argument('--extended-memory', action='store_true')
    parser.add_argument('--ipa', choices=('full',), help='Package a signed iPhone IPA with bundled game files')
    args = parser.parse_args()
    if args.iphone6 and args.sdk != 'iphoneos':
        parser.error('--iphone6 requires --sdk iphoneos')
    deployment = '12.0' if args.iphone6 else '17.0'
    if args.sign and not args.team:
        parser.error('--sign requires --team')
    if args.ipa and (args.sdk != 'iphoneos' or args.target != 'FlatOut2' or args.configure_only or not args.sign):
        parser.error('--ipa full requires a signed FlatOut2 device build (--team YOUR_TEAM_ID --sign)')
    assets = ()
    game = ROOT / 'gamedata'
    if args.target == 'FlatOut2':
        try:
            assets = game_files(game)
        except ValueError as error:
            parser.error(str(error))
        if any(';' in name for name in assets):
            parser.error('Bundled game filenames cannot contain a semicolon')
    guest_base = int(args.guest_base, 0)
    if args.iphone6 and guest_base != 0x7000000000:
        parser.error('--iphone6 uses a dynamic guest base')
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
    build = ios / ('iphone6' if args.iphone6 else args.sdk)
    build.mkdir(exist_ok=True)
    ipa_build = build / 'ipa-full' if args.ipa else None
    bundled = [game / name for name in assets]
    if args.iphone6_data:
        archive = args.iphone6_data.absolute()
        if not args.iphone6 or args.target != 'FlatOut2':
            parser.error('--iphone6-data requires the --iphone6 player')
        if (archive.name != 'data.bfs' or not archive.is_file() or ';' in str(archive)
                or 'data.bfs' not in assets):
            parser.error('--iphone6-data must point to a prepared data.bfs')
        bundled[assets.index('data.bfs')] = archive
    icon_catalog = None
    if args.target == 'FlatOut2':
        from prepare_effects import prepare
        player = ROOT / 'work/production/fo2'
        if not player.with_name('fo2-effects').is_file():
            import sys
            subprocess.run([sys.executable, ROOT / 'scripts/build_macos.py', '--production'], check=True)
        prepare(player, game, output_dir=build)
        from prepare_content import build as build_content
        build_content(game, build / 'fo2-content.bin', args.content_max_side, astc=args.astc)
        bundled.extend([build / 'fo2-materials.bin', build / 'fo2-content.bin'])
        refresh_guest_hooks(ROOT / 'work/gen')
        icon_catalog = build_app_icon(game / 'FlatOut2.exe', build)
    # Host asset tools need the host SDK. Select the target Xcode only
    # after they have finished, including for the static video decoder.
    if args.developer_dir:
        os.environ['DEVELOPER_DIR'] = str(args.developer_dir.resolve(strict=True))
    if args.target == 'FlatOut2':
        build_video(args.sdk, args.jobs, iphone6=args.iphone6)
    with (build / 'configure.log').open('w') as log:
        run(['cmake', '-S', 'ios', '-B', build, '-G', 'Xcode', '-DCMAKE_SYSTEM_NAME=iOS',
             f'-DCMAKE_OSX_SYSROOT={args.sdk}', '-DCMAKE_OSX_ARCHITECTURES=arm64',
             f'-DCMAKE_OSX_DEPLOYMENT_TARGET={deployment}', f'-DFO2_TEAM={args.team}',
             f'-DFO2_BUNDLE_ID={args.bundle_id}', f'-DFO2_APP_ICON_CATALOG={icon_catalog or ""}',
             f'-DFO2_IPA_BUILD_DIR={ipa_build or ""}',
             f'-DFO2_BUNDLED_GAME_FILES={";".join(map(str, bundled))}',
             f'-DFO2_GUEST_BASE={hex(guest_base)}',
             f'-DFO2_EXTENDED_MEMORY={"ON" if args.extended_memory else "OFF"}'], log)
    if not args.configure_only:
        if args.target == 'FlatOut2':
            # Xcode leaves stale resources in custom product directories.
            # Clean obsolete resources from incremental Xcode products before signing.
            product = (ipa_build or build / f'Release-{args.sdk}') / 'FlatOut2.app'
            (product / 'gamedata/d3dx9_30.dll').unlink(missing_ok=True)
            (product / 'licenses/MojoShader-license.txt').unlink(missing_ok=True)
        with (build / 'build.log').open('w') as log:
            command = ['xcodebuild', '-project', build / 'FlatOut2IOS.xcodeproj',
                       '-scheme', args.target, '-configuration', 'Release',
                       '-sdk', args.sdk, '-jobs', str(args.jobs),
                       f'CODE_SIGNING_ALLOWED={"YES" if args.sign else "NO"}']
            if args.sign:
                command += ['-allowProvisioningUpdates', f'DEVELOPMENT_TEAM={args.team}']
            try:
                run(command + ['build'], log)
            finally:
                log.flush()
                stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
                shutil.copy2(build / 'build.log', build / f'build-{stamp}.log')
    if ipa_build:
        app = ipa_build / 'FlatOut2.app'
        with (ipa_build / 'signature.log').open('w') as log:
            run(['codesign', '--verify', '--strict', '--verbose=2', app], log)
        package_ipa(app, ios / 'dist' / ('FlatOut2-iphone6.ipa' if args.iphone6 else 'FlatOut2-full.ipa'), assets)
    print(f'Project: {build}/FlatOut2IOS.xcodeproj\nLogs: {build}')


if __name__ == '__main__':
    main()
