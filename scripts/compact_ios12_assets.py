#!/usr/bin/env python3
"""Make a private BFS copy with reduced audio and optional smaller textures for iOS 12."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


HEADER = struct.Struct('<6I')
RECORD = struct.Struct('<6I')
DDS_WORD = struct.Struct('<I')


def stereo_vorbis(prefix):
    if len(prefix) < 27 or prefix[:5] != b'OggS\0':
        return False
    packet = 27 + prefix[26]
    return (prefix[packet:packet + 7] == b'\x01vorbis' and
            prefix[packet + 11:packet + 16] == b'\x02\x44\xac\0\0')


def dds_mip_sizes(header):
    if len(header) < 128 or header[:4] != b'DDS ' or dds_word(header, 4) != 124 or dds_word(header, 112):
        return ()
    block_size = {b'DXT1': 8, b'DXT3': 16, b'DXT5': 16}.get(header[84:88])
    height, width = struct.unpack_from('<II', header, 12)
    levels = dds_word(header, 28)
    if block_size is None or min(width, height) == 0 or not 1 < levels <= 16:
        return ()
    return tuple((max(1, width >> mip), max(1, height >> mip),
                  ((max(1, width >> mip) + 3) // 4) * ((max(1, height >> mip) + 3) // 4) * block_size)
                 for mip in range(levels))


def dds_word(header, offset):
    return DDS_WORD.unpack_from(header, offset)[0]


def smaller_dds(data, limit):
    sizes = dds_mip_sizes(data)
    if not sizes or 128 + sum(size for _, _, size in sizes) != len(data):
        return None
    skipped = 0
    for level, (width, height, size) in enumerate(sizes):
        if max(width, height) > limit:
            skipped += size
            continue
        header = bytearray(data[:128])
        struct.pack_into('<III', header, 12, height, width, size)
        remaining = len(sizes) - level
        DDS_WORD.pack_into(header, 28, remaining)
        if remaining == 1:
            DDS_WORD.pack_into(header, 8, dds_word(header, 8) & ~0x20000)  # DDSD_MIPMAPCOUNT
            DDS_WORD.pack_into(header, 108, dds_word(header, 108) & ~0x400008)  # DDSCAPS_MIPMAP | COMPLEX
        return bytes(header) + data[128 + skipped:]
    return None


def selected_entries(source, texture_limit):
    length = source.stat().st_size
    with source.open('rb') as archive:
        magic, _, data_start, count, _, table = HEADER.unpack(archive.read(HEADER.size))
        if not (magic == 0x31736662 and HEADER.size <= table <= data_start <= length and
                0 < count <= 65536 and table + count * RECORD.size <= data_start):
            raise ValueError('Invalid BFS archive directory')
        archive.seek(table)
        records = list(RECORD.iter_unpack(archive.read(count * RECORD.size)))
        selected = []
        for index, record in enumerate(records):
            flags, offset, size, packed, _, _ = record
            if flags not in (0, 1) or size < (64 * 1024 if texture_limit else 2 * 1024 * 1024):
                continue
            if not (data_start <= offset < offset + packed <= length):
                raise ValueError(f'Invalid BFS record {index}')
            archive.seek(offset)
            prefix = archive.read(min(packed, 1024))
            if flags:
                prefix = zlib.decompressobj().decompress(prefix, 320)
            if size >= 2 * 1024 * 1024 and stereo_vorbis(prefix):
                selected.append((index, record, 'audio'))
            elif texture_limit:
                sizes = dds_mip_sizes(prefix)
                if sizes and max(sizes[0][:2]) > texture_limit >= max(sizes[-1][:2]):
                    selected.append((index, record, 'textures'))
    if not selected:
        raise ValueError('No matching assets found')
    edited = {index for index, _, _ in selected}
    ordered = sorted((offset, offset + packed, index)
                     for index, (_, offset, _, packed, _, _) in enumerate(records) if packed)
    end = 0
    previous = -1
    for offset, stop, index in ordered:
        if offset < end and (index in edited or previous in edited):
            raise ValueError(f'Cannot edit overlapping BFS records {previous} and {index}')
        if stop > end:
            end, previous = stop, index
    return table, selected


def compact(source, destination, ffmpeg, jobs, texture_limit):
    table, entries = selected_entries(source, texture_limit)

    def encode(entry):
        index, (flags, offset, size, packed, reserved, key), kind = entry
        with source.open('rb') as archive:
            archive.seek(offset)
            original = archive.read(packed)
        if flags:
            original = zlib.decompress(original)
        if len(original) != size:
            raise ValueError(f'Invalid BFS entry length at record {index}')
        if kind == 'audio':
            smaller = subprocess.run(
                [ffmpeg, '-hide_banner', '-loglevel', 'error', '-i', 'pipe:0',
                 '-map', '0:a:0', '-c:a', 'libvorbis', '-q:a', '2', '-f', 'ogg', 'pipe:1'],
                input=original, stdout=subprocess.PIPE, check=True).stdout
            if not stereo_vorbis(smaller) or len(smaller) >= size:
                raise ValueError(f'Vorbis encoding did not produce a smaller compatible track at record {index}')
        else:
            smaller = smaller_dds(original, texture_limit)
            if smaller is None:
                return None
        payload = zlib.compress(smaller, 1) if flags else smaller
        if len(payload) >= packed and flags:
            payload = zlib.compress(smaller, 9)
        if len(payload) >= packed:
            return None
        return index, (flags, offset, len(smaller), len(payload), reserved, key), payload, kind, size

    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        staged = Path(temp) / destination.name
        subprocess.run(['/bin/cp', '-c', str(source), str(staged)], check=True)
        counts = {'audio': 0, 'textures': 0}
        original_bytes = {'audio': 0, 'textures': 0}
        compact_bytes = {'audio': 0, 'textures': 0}
        with staged.open('r+b') as out, ThreadPoolExecutor(max_workers=jobs) as pool:
            for result in pool.map(encode, entries):
                if result is None:
                    continue
                index, record, payload, kind, size = result
                # Preserve archive offsets and metadata for every other asset.
                out.seek(record[1])
                out.write(payload)
                out.seek(table + index * RECORD.size)
                out.write(RECORD.pack(*record))
                counts[kind] += 1
                original_bytes[kind] += size
                compact_bytes[kind] += record[2]
        if not any(counts.values()):
            raise ValueError('No assets fit in a smaller archive entry')
        os.link(staged, destination)  # Publish only a complete copy and never overwrite an existing archive.

    for kind, count in counts.items():
        if count:
            print(f'{kind}: {count} entries, {original_bytes[kind] / 2**20:.1f} -> {compact_bytes[kind] / 2**20:.1f} MiB')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--ffmpeg', default='ffmpeg', help='macOS FFmpeg with libvorbis')
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--max-texture-size', type=int, choices=(128, 256, 512, 1024),
                        help='Keep existing DDS mip levels at or below this size when possible')
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    if args.destination.exists() or args.destination.is_symlink():
        parser.error('Destination already exists')
    try:
        compact(args.source.resolve(), args.destination.absolute(), args.ffmpeg, args.jobs, args.max_texture_size)
    except (OSError, ValueError, struct.error, subprocess.CalledProcessError, zlib.error) as error:
        parser.exit(1, f'{error}\n')
