"""Offline Forest 1 static submission benchmark. No device or GPU required."""
import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from prepare_content import ROOT, archive_entries, archive_paths, mounted_archives


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('pack', type=Path)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    target = b'data/tracks/forest/forest1/a/geometry/track_geom.w32'
    for name in reversed(mounted_archives(args.game)):
        path = args.game/name
        names = archive_paths(path)
        if target in names.values():
            blob = next(data for key, data in archive_entries(path) if names.get(key) == target)
            break
    else:
        parser.error('Forest 1 geometry missing')
    points = re.findall(r'\[FO2 PILOT\] local=1 calls=\d+ xyz=([-0-9.,]+)', args.log.read_text())
    payload = struct.pack('<I', len(blob))+blob+b''.join(
        struct.pack('<3f', *map(float, p.split(','))) for p in points)
    with tempfile.TemporaryDirectory(dir=ROOT/'work') as folder:
        exe = Path(folder)/'static_ab'
        subprocess.run(['clang++', '-O3', '-std=c++17', '-DFO2_GLES2',
                        ROOT/'tests/ipad4_static_ab.cpp', '-o', exe], check=True)
        subprocess.run([exe, args.pack], input=payload, check=True)


if __name__ == '__main__':
    main()
