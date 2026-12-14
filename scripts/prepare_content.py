"""Cook selected assets into a local content-addressed, backend-independent pack."""
import argparse
import hashlib
import re
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
HEADER = struct.Struct('<4sI32s')
ENTRY = struct.Struct('<4I32s32sQI')
MATERIAL, RGBA, VERTICES, INDICES, MESH = 1, 2, 3, 4, 5


def digest(data):
    return hashlib.sha256(data).digest()


def records(path):
    size = path.stat().st_size
    with path.open('rb') as f:
        magic, _, data, count, _, table = struct.unpack('<6I', f.read(24))
        if (magic != 0x31736662 or not 24 <= table <= data <= size or
                count > 100000 or table + count*24 > data):
            raise ValueError(f'Bad BFS index in {path}')
        f.seek(table)
        entries = f.read(count*24)
        for flags, offset, raw, packed, _, _ in struct.iter_unpack('<6I', entries):
            if raw < 12 or raw > 32 << 20 or not packed or packed > 32 << 20:
                continue
            if offset < data or offset+packed > size:
                raise ValueError('Bad asset extent')
            f.seek(offset)
            prefix = f.read(min(1024, packed))
            if flags & 1:
                prefix = zlib.decompressobj().decompress(prefix, 128)
            if not (prefix.startswith((b'DDS ', b'//')) or prefix[8:12] == b'MATC'):
                continue
            f.seek(offset)
            blob = f.read(packed)
            if flags & 1:
                dec = zlib.decompressobj()
                blob = dec.decompress(blob, raw+1)
                if not dec.eof or dec.unused_data or dec.unconsumed_tail:
                    raise ValueError('Bad compressed asset')
            if len(blob) != raw:
                raise ValueError('Bad asset size')
            yield blob


def levels(blob):
    if len(blob) < 128 or blob[:4] != b'DDS ' or blob[4:8] != struct.pack('<I', 124):
        return
    mode = {b'DXT1': 1, b'DXT3': 3, b'DXT5': 5}.get(blob[84:88])
    h, w, _, _, mips = struct.unpack_from('<5I', blob, 12)
    if not mode or not w or not h or max(w, h) > 16384 or mips > max(w, h).bit_length():
        return
    pos = 128
    for _ in range(mips or 1):
        size = ((w+3)//4)*((h+3)//4)*(8 if mode == 1 else 16)
        if pos+size > len(blob):
            return
        if max(w, h) in (64, 128):
            yield mode, w, h, blob[pos:pos+size]
        pos += size
        w, h = max(1, w//2), max(1, h//2)


def model(blob):
    # FlatOut 2 v2 MATC tables precede the shared model vertex/index streams.
    version, materials = struct.unpack_from('<II', blob)
    if version != 0x20000 or not 0 < materials <= 1024:
        return []
    pos = 8
    for _ in range(materials):
        if blob[pos:pos+4] != b'MATC':
            return []
        pos = blob.index(0, pos+4)+1+116
        for _ in range(3):
            pos = blob.index(0, pos)+1
    count, = struct.unpack_from('<I', blob, pos)
    pos += 4
    if not 0 < count <= 256:
        return []
    result = []
    for _ in range(count):
        kind, flags, n = struct.unpack_from('<3I', blob, pos)
        pos += 12
        if flags or not n or kind not in (1, 2):
            return []
        if kind == 1:
            stride, layout = struct.unpack_from('<II', blob, pos)
            pos += 8
            if (stride, layout) not in ((32, 0x112), (36, 0x152)):
                return []
        else:
            stride, layout = 2, 0
        end = pos+n*stride
        if end > len(blob):
            return []
        result.append((VERTICES if kind == 1 else INDICES, stride, layout, n, blob[pos:end]))
        pos = end
    # Surface records refer to byte offsets. Store native element offsets
    # and keep the original material slot for the per-car skin/paint binding.
    surfaces, = struct.unpack_from('<I', blob, pos)
    pos += 4
    if not 0 < surfaces <= 4096:
        return []
    draws = bytearray(struct.pack('<III', count, surfaces, materials))
    keys = [(kind, stride, layout, n, digest(data)) for kind, stride, layout, n, data in result]
    for key in keys:
        draws.extend(struct.pack('<4I32s', *key))
    for _ in range(surfaces):
        flags, mat, nv, layout, tris, topology, ni, refs, vb, vo, ib, io = struct.unpack_from('<12I', blob, pos)
        pos += 48
        if (flags or mat >= materials or refs != 2 or vb >= count or ib >= count or
                topology not in (4, 5) or not tris or ni != (tris*3 if topology == 4 else tris+2)):
            return []
        v, i = result[vb], result[ib]
        if (v[0] != VERTICES or i[0] != INDICES or v[2] != layout or vo % v[1] or io % 2 or
                vo+nv*v[1] > len(v[4]) or io+ni*2 > len(i[4])):
            return []
        first = vo//v[1]
        indices = memoryview(i[4])[io:io+ni*2].cast('H')
        if min(indices) < first or max(indices) >= first+nv:
            return []
        draws.extend(struct.pack('<8I', mat, vb, first, nv, ib, io//2, ni, int(topology == 5)))
    return [(key, stream[4]) for key, stream in zip(keys, result)] + [
        ((MESH, 0, 0, 0, digest(blob)), draws)]


def material_programs():
    programs = {}
    for line in (ROOT/'config/material_programs.inc').read_text().splitlines():
        if not line or line.startswith('//'):
            continue
        row = re.fullmatch(r'FO2_MATERIAL\("([a-f0-9]{64})", (\w+), "[^"]+"\)', line)
        if not row:
            raise ValueError(f'Bad material record {line}')
        programs[bytes.fromhex(row[1])] = row[2].encode('ascii')
    return programs


def build(game, output):
    programs = material_programs()
    index = {}
    counts = [0]*6
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        helper = Path(tmp)/'decode'
        subprocess.run(['clang++', '-std=c++17', '-O2', ROOT/'scripts/asset_decode.cpp',
                        '-o', helper], check=True)
        path = Path(tmp)/'content'
        with path.open('wb') as out, subprocess.Popen([helper], stdin=subprocess.PIPE,
                                                       stdout=subprocess.PIPE) as decoder:
            out.write(bytes(HEADER.size))

            def add(key, data):
                if key in index:
                    return
                out.write(bytes((-out.tell()) % 16))
                index[key] = ENTRY.pack(*key, digest(data), out.tell(), len(data))
                out.write(data)
                counts[key[0]] += 1

            for name in ('data.bfs', 'zoom_platform.bfs'):
                if not (game/name).exists():
                    continue
                for blob in records(game/name):
                    if blob.startswith(b'//'):
                        sha = digest(blob)
                        if sha in programs:
                            add((MATERIAL, 0, 0, 0, sha), programs[sha])
                    elif blob.startswith(b'DDS '):
                        for mode, w, h, blocks in levels(blob):
                            key = (RGBA, mode, w, h, digest(blocks))
                            if key in index:
                                continue
                            decoder.stdin.write(struct.pack('<4I', mode, w, h, len(blocks))+blocks)
                            decoder.stdin.flush()
                            pixels = decoder.stdout.read(w*h*4)
                            if len(pixels) != w*h*4:
                                raise ValueError('Short RGBA output')
                            add(key, pixels)
                    else:
                        try:
                            mesh = model(blob)
                        except (ValueError, struct.error):
                            continue
                        for key, payload in mesh:
                            add(key, payload)
            decoder.stdin.close()
            if decoder.wait() or not index:
                raise ValueError('Content build failed')
            directory = b''.join(index[k] for k in sorted(index))
            out.write(directory)
            out.seek(0)
            out.write(HEADER.pack(b'FAC1', len(index), digest(directory)))
        path.replace(output)
    print(f'{counts[1]} materials, {counts[2]} RGBA levels, {counts[3]} vertex and '
          f'{counts[4]} index streams, {counts[5]} meshes, {output.stat().st_size} bytes')


def prepare_player(binary, game):
    from prepare_effects import prepare
    prepare(binary, game)
    build(game, binary.parent / 'fo2-content.bin')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('player', type=Path)
    args = parser.parse_args()
    prepare_player(args.player.resolve(), args.game.resolve())
