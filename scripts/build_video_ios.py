#!/usr/bin/env python3
"""Build only FFmpeg's VP3 decoder from source for one iOS SDK."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
REV = '894da5ca7d742e4429ffb2af534fcda0103ef593'  # FFmpeg n8.0.1


def build(sdk, jobs=6, *, iphone6=False, ipad4=False):
    if iphone6 and ipad4:
        raise ValueError('Select one legacy iOS profile')
    if (iphone6 or ipad4) and sdk != 'iphoneos':
        raise ValueError('Legacy iOS profiles require the device SDK')
    source = ROOT / 'work/ios/ffmpeg-source'
    if not source.exists():
        subprocess.run(['git', 'clone', '--depth', '1', '--branch', 'n8.0.1',
                        'https://github.com/FFmpeg/FFmpeg.git', str(source)], check=True)
    revision = subprocess.check_output(['git', '-C', str(source), 'rev-parse', 'HEAD'], text=True).strip()
    if revision != REV:
        raise SystemExit('Unexpected FFmpeg revision: expected ' + REV)
    profile = 'ipad4' if ipad4 else 'iphone6' if iphone6 else sdk
    destination = ROOT / 'work/ios' / profile / 'video'
    destination.mkdir(parents=True, exist_ok=True)
    sysroot = subprocess.check_output(['xcrun', '--sdk', sdk, '--show-sdk-path'], text=True).strip()
    clang = subprocess.check_output(['xcrun', '--sdk', sdk, '--find', 'clang'], text=True).strip()
    arch, deployment = ('armv7', '10.0') if ipad4 else ('arm64', '12.0' if iphone6 else '17.0')
    target = f'{arch}-apple-ios{deployment}' + ('-simulator' if sdk == 'iphonesimulator' else '')
    flags = f'-target {target} -isysroot {sysroot}'
    if ipad4:
        # Use ARM mode for both the configure checks and NEON assembly.
        # The legacy Mach-O linker treats FFmpeg's Thumb PIC labels as ARM.
        flags += ' -marm'
    configure = [str(source / 'configure'), '--prefix=' + str(destination / 'install'),
                 '--target-os=darwin', '--arch=' + ('arm' if ipad4 else 'aarch64'), '--enable-cross-compile',
                 '--cc=' + clang, '--sysroot=' + sysroot,
                 '--extra-cflags=' + flags, '--extra-ldflags=' + flags,
                 '--disable-everything', '--disable-autodetect', '--disable-programs',
                 '--disable-doc', '--disable-network', '--disable-avdevice',
                 '--disable-avfilter', '--disable-avformat', '--disable-swscale',
                 '--disable-swresample', '--disable-videotoolbox', '--disable-audiotoolbox',
                 '--enable-decoder=vp3', '--enable-static', '--disable-shared',
                 '--enable-pic', '--disable-debug']
    signature = json.dumps(dict(revision=REV, configure=configure), sort_keys=True)
    stamp = destination / 'build-signature.json'
    libraries = [destination / 'install/lib' / name for name in ('libavcodec.a', 'libavutil.a')]
    if stamp.exists() and stamp.read_text() == signature and all(p.exists() for p in libraries):
        return destination / 'install'
    with (destination / 'build.log').open('w') as log:
        for command in (configure, ['make', '-j' + str(jobs)], ['make', 'install']):
            print('VP3:', ' '.join(command), flush=True)
            if subprocess.run(command, cwd=destination, stdout=log, stderr=subprocess.STDOUT).returncode:
                raise SystemExit('iOS VP3 build failed: ' + str(log.name))
    shutil.copy2(source / 'COPYING.LGPLv2.1', destination / 'install/FFmpeg-license.txt')
    stamp.write_text(signature)
    return destination / 'install'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), default='iphoneos')
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--ipad4', action='store_true', help='Build armv7 VP3 for iOS 10')
    options = parser.parse_args()
    print(build(options.sdk, options.jobs, ipad4=options.ipad4))
