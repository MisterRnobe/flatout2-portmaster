"""Measure FAC1 coverage and summarize opt-in content traces from the native player."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import struct

from bfs_names import archive_paths
from prepare_content import (FONT_ATLAS, BLOCK_PATH, MODEL_PATH, MODEL_TABLES, TEXTURE_PATH,
                             digest, mounted_archives, read_directory)


def inventory(game, pack):
    names = {path for name in mounted_archives(game) for path in archive_paths(game/name).values()}
    covered = set()
    native_models, reference_only = set(), set()
    compressed = {}
    counts, sizes = Counter(), Counter()
    compressed_paths = 0
    with pack.open('rb') as f:
        entries = read_directory(f)
        for (kind, _, _, _, key), (offset, size, checksum) in entries.items():
            counts[kind] += 1
            sizes[kind] += size
            if kind not in (FONT_ATLAS, BLOCK_PATH, MODEL_PATH, TEXTURE_PATH):
                continue
            f.seek(offset)
            data = f.read(size)
            if len(data) != size or digest(data) != checksum:
                raise ValueError('Bad path record checksum')
            if kind == BLOCK_PATH:
                tag, _, _, _, _, length, _, flags, _, _, raw, sha = struct.unpack_from('<4s10I32s', data)
                if tag != b'FTX2' or raw < 128 or flags not in (0, 1):
                    raise ValueError('Bad block path')
                path = data[76:76+length]
                if flags:
                    compressed_paths += 1
                    compressed[sha] = raw-128
            elif kind == FONT_ATLAS:
                tag, length = struct.unpack_from('<4sI', data)
                if tag != b'FAT1' or len(data) != 8+length+2048**2:
                    raise ValueError('Bad font atlas')
                path = data[8:8+length]
            elif kind == TEXTURE_PATH:
                length, = struct.unpack_from('<I', data, 20)
                path = data[24:24+length]
            else:
                if len(data) <= 40:
                    raise ValueError('Bad model path')
                raw, packed, sha = struct.unpack_from('<II32s', data)
                path = data[40:]
                # A path lookup can serve the comparison reader even when
                # no FMD1 table exists for the production constructor.
                target = (MODEL_TABLES, raw, packed, 0, sha)
                if target not in entries:
                    reference_only.add(path)
                else:
                    start, length, checksum = entries[target]
                    f.seek(start)
                    table = f.read(length)
                    if len(table) != length or not table.startswith(b'FMD1') or digest(table) != checksum:
                        raise ValueError(f'Bad native model table for {path!r}')
                    native_models.add(path)
            if digest(path) != key or path not in names:
                raise ValueError(f'Bad or unmounted content path {path!r}')
            covered.add(path)
    gaps = {}
    for ext in (b'.dds', b'.bgm'):
        paths = {p for p in names if p.endswith(ext)}
        gaps[ext.decode()] = dict(total=len(paths), indexed=len(paths & covered),
                                  missing=sorted(p.decode(errors='replace') for p in paths-covered))
    return dict(pack_bytes=pack.stat().st_size, records=counts, payload_bytes=sizes,
                native_model_paths=len(native_models),
                reference_only_models=sorted(p.decode(errors='replace') for p in reference_only),
                named_paths=gaps, tga_paths=sum(p.endswith(b'.tga') for p in names),
                compressed_paths=compressed_paths, unique_compressed_chains=len(compressed),
                unique_compressed_block_bytes=sum(compressed.values()))


def trace(text):
    totals = Counter()
    groups = {}
    paths = Counter()
    for match in re.finditer(r'\[FO2 BFS TEXTURE\] (.*?) path=([^\r\n]+)', text):
        fields, path = match.groups()
        row = Counter({k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', fields)})
        if not row.keys() >= {'stored', 'raw', 'compressed', 'read_us', 'inflate_us', 'sha_us', 'split_us'}:
            raise ValueError('Incomplete texture timing')
        if row['compressed'] not in (0, 1):
            raise ValueError('Bad compression flag')
        row['requests'] = 1
        totals.update(row)
        paths[path] += 1
        group = path.removeprefix('data/').split('/')[0]
        groups.setdefault(group, Counter()).update(row)
    hot = Counter()
    for raw, read, split, path in re.findall(
            r'\[FO2 HOT DDS\] raw=(\d+) read_sha_us=(\d+) split_us=(\d+) path=([^\r\n]+)', text):
        hot.update(requests=1, raw=int(raw), read_sha_us=int(read), split_us=int(split))
        paths[path] += 1
    elapsed = sum(totals[key] for key in ('read_us', 'inflate_us', 'sha_us', 'split_us'))
    elapsed += hot['read_sha_us'] + hot['split_us']
    if not hot and not totals and '[FO2 TEXTURE MISS]' not in text and '[FO2 TEXTURE PATH]' not in text:
        raise ValueError('No texture trace. Use --trace-content')
    misses = Counter(re.findall(r'\[FO2 TEXTURE MISS\] ([^\r\n]+)', text))
    tracks = re.findall(r'\[FO2 TRACK\] format=FTG1 found=(\d+) surfaces=(\d+) eligible=(\d+) native=(\d+)', text)
    decoded = re.findall(r'\[FO2 DXT DECODE\] width=(\d+) height=(\d+)', text)
    return dict(bfs=totals, hot=hot, ftx2_us=elapsed, groups=groups, unique_paths=len(paths), misses=misses,
                atlas_uploads=text.count(' path=FAT1'),
                direct=text.count('[FO2 TEXTURE PATH] '),
                decoded_mips=len(decoded),
                decoded_sizes=Counter(f'{w}x{h}' for w, h in decoded),
                decoded_rgba_bytes=sum(int(w)*int(h)*4 for w, h in decoded),
                model_files=text.count('[FO2 MODEL FILE] '),
                compatibility_reads=text.count('[FO2 MODEL FALLBACK] '),
                tracks=[dict(zip(('found','surfaces','eligible','native'), map(int, row))) for row in tracks])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('pack', type=Path)
    parser.add_argument('logs', nargs='*', type=Path, help='session.log files from --trace-content')
    parser.add_argument('--write-common', type=Path, help='Write compressed BFS paths present in every baseline session')
    args = parser.parse_args()
    report = inventory(args.game, args.pack)
    report['sessions'] = {str(log): trace(log.read_text(errors='replace')) for log in args.logs}
    if args.write_common:
        if any(session['hot'] for session in report['sessions'].values()):
            parser.error('--write-common needs logs recorded without packed hot textures')
        if not args.logs:
            parser.error('--write-common needs baseline logs')
        groups = [set(re.findall(r'\[FO2 BFS TEXTURE\] .*?compressed=1 .*?path=([^\r\n]+)',
                                 log.read_text(errors='replace'))) for log in args.logs]
        common = set.intersection(*groups)
        if not common:
            parser.error('No shared compressed texture paths')
        args.write_common.write_text(''.join(path+'\n' for path in sorted(common)), encoding='utf8')
    print(json.dumps(report, indent=2))
