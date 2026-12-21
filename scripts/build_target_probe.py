"""Cross-build Apple transfer probes or run a desktop Vulkan probe on Apple Silicon."""
import argparse
import os
from pathlib import Path
import subprocess
from check_target_build import TARGETS, audit

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=[t for t, spec in TARGETS.items() if not spec[-1]])
    parser.add_argument('directory', type=Path)
    parser.add_argument('--developer', type=Path, help='Legacy Xcode Contents/Developer')
    parser.add_argument('--vulkan-prefix', type=Path, default=Path('/opt/homebrew'))
    args = parser.parse_args()
    directory = args.directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    os.chdir(ROOT)
    backend, arch, _, minimum, _ = TARGETS[args.target]
    if backend == 'vulkan':
        exe = directory / 'vulkan'
        command = ['c++', '-arch', arch, '-I'+str(args.vulkan_prefix / 'include'),
                   '-L'+str(args.vulkan_prefix / 'lib'), '-lvulkan', 'tests/vulkan_transfer_check.cpp']
    else:
        if not args.developer:
            parser.error('Apple cross builds require --developer')
        dev = args.developer.resolve()
        sdk = dev / 'Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
        exe = directory / args.target
        api, framework = ('ES2', 'OpenGLES') if backend == 'gles' else ('METAL', 'Metal')
        command = [dev / 'Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++',
                   '-fobjc-arc', '-isysroot', sdk, '-arch', arch, '-miphoneos-version-min='+minimum,
                   '-DFO2_PROBE_'+api, '-framework', framework, '-framework', 'Foundation',
                   'tests/apple_transfer_check.mm']
    subprocess.run([*command, '-std=c++17', '-MD', '-MF', exe.with_suffix('.d'),
                    '-Wl,-map,'+str(exe.with_suffix('.map')), '-o', exe], check=True)
    report = audit(args.target, directory)
    if report['compatibility']:
        raise SystemExit(report['compatibility'])
    if backend == 'vulkan':
        subprocess.run([exe], check=True)
    else:
        print(f'{args.target} {arch} {backend} compiled and linked. Device execution pending.')


if __name__ == '__main__':
    main()
