"""Build and audit an unsigned iPad 4 device bundle with the legacy Apple toolchain."""
import argparse
import filecmp
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys

from build_ios import ROOT, SDL_COMMIT, run
from build_ios_app_icon import build_app_icon
from build_video_ios import build as build_video
from ios_game_files import game_files
from prepare_content import build as build_content
from prepare_effects import prepare
from refresh_guest_hooks import refresh


def finish_bundle(app, bundle_id, icon):
    # Ninja does not run Xcode's ProcessInfoPlistFile or generate PkgInfo.
    path = app / 'Info.plist'
    info = plistlib.loads(path.read_bytes())
    info.update(CFBundleIdentifier=bundle_id, CFBundleSupportedPlatforms=['iPhoneOS'],
                MinimumOSVersion='10.0', UIDeviceFamily=[2],
                UIRequiredDeviceCapabilities=['armv7', 'opengles-2'])
    info.pop('UIApplicationSceneManifest', None)
    if icon:
        source = icon / 'AppIcon.appiconset/AppIcon.png'
        for scale in (1, 2):
            side = str(76 * scale)
            name = 'AppIcon76x76' + ('@2x' if scale == 2 else '') + '~ipad.png'
            subprocess.run(['sips', '--resampleHeightWidth', side, side, source,
                            '--out', app / name], stdout=subprocess.DEVNULL, check=True)
        info['CFBundleIcons~ipad'] = {'CFBundlePrimaryIcon': {'CFBundleIconFiles': ['AppIcon76x76']}}
    path.write_bytes(plistlib.dumps(info))
    (app / 'PkgInfo').write_bytes(b'APPL????')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--developer-dir', type=Path, required=True)
    parser.add_argument('--game', type=Path, default=ROOT / 'gamedata')
    parser.add_argument('--effects-compiler', type=Path, default=ROOT / 'work/production/fo2-effects')
    parser.add_argument('--bundle-id', default='com.misterrnobe.flatout2.ipad4')
    parser.add_argument('--jobs', type=int, default=5)
    parser.add_argument('--swift', action='store_true', help='Tune game code for A6X, requires armv7s hardware')
    args = parser.parse_args()
    dev = args.developer_dir.resolve(strict=True)
    sdk = dev / 'Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
    tools = dev / 'Toolchains/XcodeDefault.xctoolchain/usr/bin'
    game = args.game.resolve(strict=True)
    assets = [game / name for name in game_files(game)]
    ios = ROOT / 'work/ios'
    out = ios / 'ipad4'
    if args.swift:
        out = out / 'swift'
    build = out / 'player'
    build.mkdir(parents=True, exist_ok=True)
    revision = subprocess.check_output(['git', '-C', ios / 'SDL', 'rev-parse', 'HEAD'], text=True).strip()
    if revision != SDL_COMMIT:
        parser.error('Expected the pinned iOS SDL checkout in work/ios/SDL')
    if args.jobs < 1 or any(';' in str(asset) for asset in assets):
        parser.error('Invalid job count or game path')
    include = ios / 'include'
    include.mkdir(exist_ok=True)
    for header in (ROOT / 'work/macos/include').glob('*.h'):
        target = include / header.name
        if not target.exists() or target.read_bytes() != header.read_bytes():
            shutil.copy2(header, target)
    refresh(ROOT / 'work/gen')
    compiler = args.effects_compiler.resolve(strict=True)
    if compiler.name != 'fo2-effects':
        parser.error('Expected the offline fo2-effects executable')
    prepare(compiler.with_name('fo2'), game, output_dir=out)
    build_content(game, out / 'fo2-content.bin', 128)
    assets.extend([out / 'fo2-content.bin', out / 'fo2-materials.bin'])
    icon = build_app_icon(game / 'FlatOut2.exe', out)

    os.environ['DEVELOPER_DIR'] = str(dev)
    video = build_video('iphoneos', args.jobs, ipad4=True)
    with (out / 'player-config.log').open('w') as log:
        run(['cmake', '-S', 'ios', '-B', build, '-G', 'Ninja', '-DCMAKE_SYSTEM_NAME=iOS',
             '-DFO2_IPAD4_SWIFT=' + ('ON' if args.swift else 'OFF'),
             '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_OSX_ARCHITECTURES=armv7',
             '-DCMAKE_OSX_DEPLOYMENT_TARGET=10.0', f'-DCMAKE_OSX_SYSROOT={sdk}',
             *(f'-DCMAKE_{lang}_COMPILER={tools / compiler}' for lang, compiler in
               [('C','clang'), ('CXX','clang++'), ('OBJC','clang'), ('OBJCXX','clang++')]),
             f'-DCMAKE_EXE_LINKER_FLAGS=-Wl,-map,{build}/FlatOut2.map',
             f'-DVIDEO={video}', f'-DFO2_BUNDLED_GAME_FILES={";".join(map(str, assets))}'], log)
    with (out / 'player-build.log').open('w') as log:
        run(['ninja', '-C', build, '-d', 'keepdepfile', '-j', args.jobs, 'FlatOut2'], log)
    app = build / 'FlatOut2.app'
    finish_bundle(app, args.bundle_id, icon)
    for asset in assets:
        if not filecmp.cmp(asset, app / 'gamedata' / asset.name, shallow=False):
            raise ValueError(f'Stale bundled asset {asset.name}')
    subprocess.run([sys.executable, '-B', ROOT / 'scripts/check_target_build.py',
                    'ipad4-player', build], cwd=ROOT, check=True)
    print(f'Unsigned iPad 4 bundle: {app}')


if __name__ == '__main__':
    main()
