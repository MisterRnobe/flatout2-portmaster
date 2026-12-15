"""Build the local Metal player's prepared material pack from the user's BFS files."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def sources(archive):
    size = archive.stat().st_size
    with archive.open('rb') as stream:
        magic, _, data, count, _, table = struct.unpack('<6I', stream.read(24))
        if (magic != 0x31736662 or not 24 <= table <= data <= size or
                count > 100000 or table + count * 24 > data):
            raise ValueError(f'Invalid BFS index in {archive}')
        stream.seek(table)
        entries = stream.read(count * 24)
        for flags, offset, raw, packed, _, _ in struct.iter_unpack('<6I', entries):
            if not 100 < raw <= 65536 or not 0 < packed <= 131072:
                continue
            if offset < data or offset + packed > size:
                raise ValueError(f'Invalid BFS extent in {archive}')
            stream.seek(offset)
            blob = stream.read(packed)
            if flags & 1:
                decoder = zlib.decompressobj()
                blob = decoder.decompress(blob, raw + 1)
                if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
                    raise ValueError(f'Invalid compressed record in {archive}')
            if len(blob) != raw:
                raise ValueError(f'Incorrect BFS record length in {archive}')
            if blob.startswith(b'//') and b'technique' in blob.lower():
                yield blob


def digest(blob):
    return hashlib.sha256(blob).digest()


def prepare(binary, game, *, output_dir=None):
    compiler = binary.with_name(binary.name + '-effects')
    if not compiler.is_file():
        raise FileNotFoundError(f'Missing {compiler}. Run scripts/build_macos.py first.')
    output = (output_dir or binary.parent) / 'fo2-materials.bin'
    effects = {}
    for name in ('data.bfs', 'zoom_platform.bfs'):
        archive = game / name
        if archive.is_file():
            for source in sources(archive):
                effects[digest(source)] = source
    if not 0 < len(effects) <= 256:
        raise ValueError('Unexpected effect count')
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        folder = Path(temp)
        for key, source in effects.items():
            (folder / (key.hex()+'.fx')).write_bytes(source)
        subprocess.run([compiler, game, '--check-runtime'], check=True,
                       env={**os.environ, 'FO2_BUILD_EFFECTS': temp})
        materials = [key for key in sorted(effects) if (folder / (key.hex()+'.fx.mat')).is_file()]
        if not materials:
            raise ValueError('No prepared materials. Rebuild the Mac player before preparing assets.')
        native = folder / 'materials'
        with native.open('wb') as stream:
            stream.write(struct.pack('<4sI32s', b'FMT1', len(materials), bytes(32)))
            for key in materials:
                record = (folder / (key.hex()+'.fx.mat')).read_bytes()
                if not 12 <= len(record) <= 1 << 20:
                    raise ValueError('Invalid material record')
                stream.write(struct.pack('<32s32sI', key, digest(record), len(record)))
                stream.write(record)
            if stream.tell() > 16 << 20:
                raise ValueError('Material pack too large')
        native.replace(output)
    print(f'Prepared {len(materials)} materials from {len(effects)} source candidates in {output}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('game', type=Path)
    args = parser.parse_args()
    prepare(args.binary.resolve(), args.game.resolve())
