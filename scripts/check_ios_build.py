#!/usr/bin/env python3
"""Audit the platform of the app and every locally compiled object."""
import argparse
import json
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def platform(path):
    with path.open('rb') as stream:
        header = stream.read(32)
        magic, cpu, _, _, count, size, _, _ = struct.unpack('<8I', header)
        if magic != 0xFEEDFACF or cpu != 0x0100000C:
            raise ValueError(f'Expected ARM64 Mach-O: {path}')
        commands = stream.read(size)
    offset = 0
    for _ in range(count):
        kind, length = struct.unpack_from('<2I', commands, offset)
        if kind == 0x32:  # LC_BUILD_VERSION
            return struct.unpack_from('<I', commands, offset + 8)[0]
        offset += length
    raise ValueError(f'Missing platform load command: {path}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), default='iphoneos')
    args = parser.parse_args()
    build = ROOT / 'work/ios' / args.sdk
    expected = 2 if args.sdk == 'iphoneos' else 7
    binary = build / f'Release-{args.sdk}/FlatOut2.app/FlatOut2'
    paths = [binary, *sorted((build / 'build').rglob('*.o')),
             *sorted((build / 'video').rglob('*.o'))]
    if len(paths) < 90:
        raise SystemExit('Missing guest/host/SDL object files')
    for path in paths:
        if platform(path) != expected:
            raise SystemExit(f'Wrong Mach-O platform: {path}')
    libraries = subprocess.check_output(['otool', '-L', str(binary)], text=True)
    dependencies = [line.strip().split(' (')[0] for line in libraries.splitlines()[1:]]
    for dependency in dependencies:
        if not dependency.startswith(('/System/Library/', '/usr/lib/')) or 'AppKit' in dependency:
            raise SystemExit(f'Unexpected non-iOS dependency: {dependency}')
    report = dict(sdk=args.sdk, platform=expected, arm64_files_checked=len(paths),
                  dependencies=dependencies, physical_runtime_verified=False)
    (build / 'platform-audit.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'PASS: {len(paths)} ARM64 files have platform {expected}; system-only dependencies. '
          'This does not establish on-device execution.')


if __name__ == '__main__':
    main()
