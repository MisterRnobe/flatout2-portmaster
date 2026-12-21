#!/usr/bin/env python3
"""Audit the platform of the app and every locally compiled object."""
import argparse
import json
from pathlib import Path
import struct
from check_renderer_dependencies import check_player

ROOT = Path(__file__).resolve().parents[1]


def platform(path, *, max_ios=None, armv7=False):
    with path.open('rb') as stream:
        magic, cpu, subtype, _, count, size, _ = struct.unpack('<7I', stream.read(28))
        if armv7:
            if (magic, cpu, subtype & 0xffffff) != (0xFEEDFACE, 12, 9):
                raise ValueError(f'Expected armv7 Mach-O: {path}')
        elif magic != 0xFEEDFACF or cpu != 0x0100000C:
            raise ValueError(f'Expected ARM64 Mach-O: {path}')
        if not armv7:
            stream.read(4)  # reserved field in mach_header_64
        commands = stream.read(size)
    offset = 0
    for _ in range(count):
        kind, length = struct.unpack_from('<2I', commands, offset)
        if kind == 0x32 or (armv7 and kind == 0x25):
            if kind == 0x25:  # LC_VERSION_MIN_IPHONEOS
                device, minimum = 2, struct.unpack_from('<I', commands, offset + 8)[0]
            else:  # LC_BUILD_VERSION
                device, minimum = struct.unpack_from('<II', commands, offset + 8)
            if max_ios is not None and minimum > max_ios << 16:
                raise ValueError(f'Object requires newer than iOS {max_ios}.0: {path}')
            return device
        offset += length
    raise ValueError(f'Missing platform load command: {path}')


def check_materials(app: Path, generated: Path):
    data = app / 'gamedata'
    if any(path.name.lower() == 'd3dx9_30.dll' for path in data.iterdir()):
        raise ValueError(f'Legacy D3DX DLL in {data}')
    pack = (data / 'fo2-materials.bin').read_bytes()
    if len(pack) < 40 or pack[:4] != b'FMT1' or pack != generated.read_bytes():
        raise ValueError('Missing, invalid or stale material pack')
    count, = struct.unpack_from('<I', pack, 4)
    if not 0 < count <= 256:
        raise ValueError('Unexpected material count')
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', choices=('iphoneos', 'iphonesimulator'), default='iphoneos')
    parser.add_argument('--iphone6', action='store_true')
    args = parser.parse_args()
    if args.iphone6 and args.sdk != 'iphoneos':
        parser.error('--iphone6 requires --sdk iphoneos')
    build = ROOT / 'work/ios' / ('iphone6' if args.iphone6 else args.sdk)
    expected = 2 if args.sdk == 'iphoneos' else 7
    binary = build / f'Release-{args.sdk}/FlatOut2.app/FlatOut2'
    materials = check_materials(binary.parent, build / 'fo2-materials.bin')
    from check_content import check
    import filecmp
    content = binary.parent / 'gamedata/fo2-content.bin'
    if not filecmp.cmp(content, build / 'fo2-content.bin', shallow=False):
        raise ValueError('Stale iOS content pack')
    entries, draws = check(content)
    print(f'FAC1: {entries} records, {draws} surface ranges')
    # Release iOS binaries can be stripped.
    dependencies = check_player(binary, require_symbols=False)
    paths = [binary, *sorted((build / 'build').rglob('*.o')),
             *sorted((build / 'video').rglob('*.o'))]
    if len(paths) < 90:
        raise SystemExit('Missing guest/host/SDL object files')
    for path in paths:
        if platform(path, max_ios=12 if args.iphone6 else None) != expected:
            raise SystemExit(f'Wrong Mach-O platform: {path}')
    for dependency in dependencies:
        if not dependency.startswith(('/System/Library/', '/usr/lib/')) or 'AppKit' in dependency:
            raise SystemExit(f'Unexpected non-iOS dependency: {dependency}')
    report = dict(sdk=args.sdk, materials=materials, platform=expected, arm64_files_checked=len(paths),
                  dependencies=dependencies, physical_runtime_verified=False)
    (build / 'platform-audit.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'PASS: {materials} prepared materials, {len(paths)} ARM64 files have platform {expected}; system-only dependencies. '
          'This does not establish on-device execution.')


if __name__ == '__main__':
    main()
