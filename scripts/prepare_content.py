"""Cook selected assets into a local content-addressed, backend-independent pack."""
import argparse
import hashlib
import json
import math
import re
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

from bfs_names import archive_paths
import track_geometry

ROOT = Path(__file__).resolve().parents[1]
HEADER = struct.Struct('<4sI32s')
ENTRY = struct.Struct('<4I32s32sQI')
MATERIAL, RGBA, VERTICES, INDICES, MESH, MODEL_FILE, MODEL_MATERIALS, MODEL_OBJECTS, MODEL_PATH, MODEL_TABLES, TEXTURE_PATH, BLOCK_PATH, TRACK, ASTC_4X4, FONT_ATLAS, HOT_DDS, TRACK_SPATIAL = range(1, 18)


def digest(data):
    return hashlib.sha256(data).digest()


def read_directory(f):
    def require(condition, label):
        if not condition:
            raise ValueError(f'Invalid content pack {label}')

    entries = {}
    header = f.read(HEADER.size)
    require(len(header) == HEADER.size, 'header')
    magic, count, checksum = HEADER.unpack(header)
    end = f.seek(0, 2)-count*ENTRY.size
    require(magic == b'FAC1' and 0 < count <= 100000 and end >= HEADER.size, 'header')
    f.seek(end)
    directory = f.read()
    require(digest(directory) == checksum, 'directory checksum')
    for *fields, sha, offset, length in ENTRY.iter_unpack(directory):
        key = tuple(fields)
        require(key not in entries and HEADER.size <= offset <= end-length and
                offset % 16 == 0 and 0 < length <= 32 << 20, 'entry')
        entries[key] = (offset, length, sha)
    return entries


def is_font(path):
    return path.startswith(b'data/global/fonts/') and path.endswith(b'.dds')


def font_atlas(blob, path, decoder):
    if not is_font(path) or len(blob) < 128 or blob[:8] != struct.pack('<4sI', b'DDS ', 124):
        return None
    h, w, _, depth, mips = struct.unpack_from('<5I', blob, 12)
    if (w != h or not 4096 < w <= 8192 or w % 4 or not (w & (w-1)) or
            depth > 1 or mips > w.bit_length() or blob[84:88] != b'DXT5' or
            any(blob[112:116]) or len(blob) < 128+w*w):
        return None
    # Match the guest: start from the smallest available mip still >= 2048.
    # TradeGothic 16 uses 2944, while the other atlases have a single level.
    offset = 128
    for _ in range(mips-1):
        if w//2 < 2048:
            break
        offset += w*w
        w //= 2
        if w % 4 or len(blob) < offset+w*w:
            return None
    decoder.stdin.write(struct.pack('<4I', 0, w, 2048, w*w))
    decoder.stdin.write(memoryview(blob)[offset:offset+w*w])
    decoder.stdin.flush()
    blocks = decoder.stdout.read(2048*2048)
    if len(blocks) != 2048*2048:
        raise ValueError('Short BC3 atlas output')
    return struct.pack('<4sI', b'FAT1', len(path)) + path + blocks


def archive_entries(path, *, stored=False, names=None):
    size = path.stat().st_size
    with path.open('rb') as f:
        magic, _, data, count, _, table = struct.unpack('<6I', f.read(24))
        if (magic != 0x31736662 or not 24 <= table <= data <= size or
                count > 100000 or table + count*24 > data):
            raise ValueError(f'Bad BFS index in {path}')
        f.seek(table)
        entries = f.read(count*24)
        for flags, offset, raw, packed, _, key in struct.iter_unpack('<6I', entries):
            limit = (86 if names and is_font(names.get(key, b'')) else 32) << 20
            if raw < 12 or raw > limit or not packed or packed > limit:
                continue
            if offset < data or offset+packed > size:
                raise ValueError('Bad asset extent')
            f.seek(offset)
            prefix = f.read(min(1024, packed))
            if flags & 1:
                prefix = zlib.decompressobj().decompress(prefix, 128)
            if not (prefix.startswith((b'DDS ', b'//')) or prefix[8:12] == b'MATC' or
                    (prefix[:4] == b'\x01\0\x02\0' and prefix[12:16] == b'MATC')):
                continue
            f.seek(offset)
            blob = f.read(packed)
            # The lookup key covers the exact bytes stored in the archive.
            # For uncompressed entries the source and storage digests coincide.
            stored_model = blob if stored and flags in (0, 1) and prefix[8:12] == b'MATC' else None
            if flags & 1:
                dec = zlib.decompressobj()
                blob = dec.decompress(blob, raw+1)
                if not dec.eof or dec.unused_data or dec.unconsumed_tail:
                    raise ValueError('Bad compressed asset')
            if len(blob) != raw:
                raise ValueError('Bad asset size')
            yield (key, blob, stored_model, (flags, offset, packed)) if stored else (key, blob)


def records(path):
    for _, blob in archive_entries(path):
        yield blob


def levels(blob, max_side=128):
    if len(blob) < 128 or blob[:4] != b'DDS ' or blob[4:8] != struct.pack('<I', 124):
        return
    mode = {b'DXT1': 1, b'DXT3': 3, b'DXT5': 5}.get(blob[84:88])
    h, w, _, _, mips = struct.unpack_from('<5I', blob, 12)
    if not mode or not w or not h or max(w, h) > 16384 or mips > max(w, h).bit_length():
        return
    # DDS cubemaps store one complete mip chain per declared face.
    caps, = struct.unpack_from('<I', blob, 112)
    if caps & 0x200000:  # volume
        return
    faces = bin(caps & 0xfc00).count('1') if caps & 0x200 else 1
    pos = 128
    selected = []
    for _ in range(faces):
        width, height = w, h
        for _ in range(mips or 1):
            size = ((width+3)//4)*((height+3)//4)*(8 if mode == 1 else 16)
            if pos+size > len(blob):
                return
            if max(width, height) <= max_side:
                selected.append((mode, width, height, pos, size))
            pos += size
            width, height = max(1, width//2), max(1, height//2)
    for mode, width, height, offset, size in selected:
        yield mode, width, height, blob[offset:offset+size]


def texture_path(blob, path, chain):
    """Index complete 2D chains. Retain DXT blocks for readback and partial locks."""
    mode, w, h, _ = chain[0]
    height, width, _, _, count = struct.unpack_from('<5I', blob, 12)
    caps, = struct.unpack_from('<I', blob, 112)
    if (caps & 0x20fe00 or (width, height) != (w, h) or not path or
            w & (w-1) or h & (h-1) or len(chain) != (count or 1) or
            len(chain) not in (1, max(w, h).bit_length())):
        return None
    data = bytearray(struct.pack('<4s5I', b'FTX1', mode, w, h, len(chain), len(path)) + path)
    for _, _, _, blocks in chain:
        data.extend(digest(blocks))
        data.extend(blocks)
    return data


def block_path(blob, path, archive, extent):
    """Reuse the verified archive payload instead of duplicating large BC chains."""
    flags, offset, stored = extent
    if not path or flags not in (0, 1) or len(blob) < 128:
        return None
    h, w, _, _, count = struct.unpack_from('<5I', blob, 12)
    count = count or 1
    caps, = struct.unpack_from('<I', blob, 112)
    if (caps & 0x20fe00 or not 128 < max(w, h) <= 4096 or min(w, h) < 4 or
            w & (w-1) or h & (h-1) or count not in (1, max(w, h).bit_length())):
        return None
    chain = list(levels(blob, 4096))
    if len(chain) != count or 128 + sum(len(row[3]) for row in chain) != len(blob):
        return None
    name = archive.encode('utf8')
    if not 0 < len(name) <= 255:
        return None
    return (struct.pack('<4s10I32s', b'FTX2', chain[0][0], w, h, count, len(path), len(name),
                        flags, offset, stored, len(blob), digest(blob)) + path + name)


def block_source(game, descriptor):
    length, _, flags, offset, stored, raw = struct.unpack_from('<6I', descriptor, 20)
    with (game/descriptor[76+length:].decode('utf8')).open('rb') as f:
        f.seek(offset)
        blob = f.read(stored)
    if flags:
        dec = zlib.decompressobj()
        blob = dec.decompress(blob, raw+1)
        if not dec.eof or dec.unused_data or dec.unconsumed_tail:
            raise ValueError('Bad compressed texture')
    if len(blob) != raw or digest(blob) != descriptor[44:76]:
        raise ValueError('BFS changed during texture build')
    return blob


def hot_textures(game, textures, paths, budget=20 << 20):
    # Only final mounted descriptors. Keep the DDS header so the source
    # fingerprint doubles as the payload checksum, including for aliases.
    seen = set()
    for path in paths:
        kind, data = textures.get(path, (None, None))
        if kind != BLOCK_PATH:
            continue
        flags, _, _, raw = struct.unpack_from('<4I', data, 28)
        sha = data[44:76]
        if not flags or raw > budget or sha in seen:
            continue
        yield (HOT_DDS, 0, 0, 0, sha), block_source(game, data)
        seen.add(sha)
        budget -= raw


def object_table(tail, surfaces, native=None):
    """Index the Zoom BMOD, MESH and OBJC sections. Unknown tails stay opaque."""
    pos = 0
    rows = bytearray()
    groups = 0

    def word():
        nonlocal pos
        value, = struct.unpack_from('<I', tail, pos)
        pos += 4
        return value

    def string_length():
        nonlocal pos
        end = tail.index(0, pos)
        size = end-pos
        pos = end+1
        return size

    try:
        for kind, tag in enumerate((b'BMOD', b'MESH', b'OBJC')):
            count = word()
            if count > 4096:
                return None
            if kind == 0:
                groups = count
            rows.extend(struct.pack('<I', count))
            if native is not None:
                native.extend(struct.pack('<I', count))
            for _ in range(count):
                begin = pos
                if tail[pos:pos+4] != tag:
                    return None
                pos += 8 if kind == 0 else 4
                name = pos
                length = string_length()
                secondary = string_length() if kind else 0
                data = pos
                pos += (28, 72, 68)[kind]
                refs = word() if kind != 2 else 0
                if refs > (surfaces, 3, 0)[kind]:
                    return None
                for _ in range(refs):
                    if word() >= (surfaces if kind == 0 else groups):
                        return None
                rows.extend(struct.pack('<4I', begin, length, secondary, refs))
                if kind == 0:
                    x, y, z, a, b, c = struct.unpack_from('<6f', tail, data)
                    bounds = (x-a, y-b, z-c, x+a, y+b, z+c, x, y, z, math.sqrt(a*a+b*b+c*c))
                    if not all(map(math.isfinite, bounds)):
                        return None
                    rows.extend(struct.pack('<10f', *bounds))
                if native is not None:
                    if kind:
                        if length >= 0x4000:
                            return None
                        native.extend(struct.pack('<I', length))
                        native.extend(tail[name:name+length])
                        matrix = data + (8 if kind == 1 else 4)
                        native.extend(tail[matrix:matrix+64])
                    else:
                        native.extend(rows[-40:])
                    if kind != 2:
                        native.extend(struct.pack('<I', refs))
                        native.extend(tail[pos-4*refs:pos])
    except (ValueError, struct.error, OverflowError):
        return None
    return rows if pos == len(tail) else None


def model(blob, slots=None, packed=None):
    # FlatOut 2 v2 MATC tables precede the shared model vertex/index streams.
    version, materials = struct.unpack_from('<II', blob)
    if version != 0x20000 or not 0 < materials <= 1024:
        return []
    pos = 8
    rows = bytearray()
    native = bytearray(struct.pack('<I', materials))
    for _ in range(materials):
        if blob[pos:pos+4] != b'MATC':
            return []
        end = blob.index(0, pos+4)
        name = blob[pos+4:end]
        params = blob[end+1:end+117]
        pos = end+1+116
        textures = []
        for _ in range(3):
            end = blob.index(0, pos)
            textures.append(blob[pos:end].decode('latin1'))
            pos = end+1
        if packed:
            # Zoom uses six scalar fields in a different order, skips 24
            # bytes, then consumes four vectors and a final scalar verbatim.
            fields = struct.unpack_from('<6I', params)
            rows.extend(struct.pack('<10I', len(name), *map(len, textures),
                                    *(fields[i] for i in (1, 0, 3, 2, 4, 5))))
            rows.extend(params[48:])
            if max(len(name), *map(len, textures)) >= 0x4000:
                raise ValueError('Model string exceeds guest scratch buffer')
            native.extend(rows[-108:])
            native.extend(name)
            for texture in textures:
                native.extend(texture.encode('latin1'))
        if slots is not None:
            slots.append(dict(name=name.decode('latin1'), textures=textures))
    prefix_end = pos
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
            if (stride, layout) not in ((12, 2), (32, 0x112), (36, 0x152)):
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
    records = [(key, stream[4]) for key, stream in zip(keys, result)] + [
        ((MESH, 0, 0, 0, digest(blob)), draws)]
    if packed:
        # Keep only material and object metadata. Geometry is already in FAC1.
        residual = struct.pack('<32sI', records[-1][0][-1], prefix_end) + blob[:prefix_end] + blob[pos:]
        if len(residual) <= 32 << 20:
            storage = (len(blob), len(packed), 0, digest(packed))
            records.append(((MODEL_FILE, *storage), residual))
            records.append(((MODEL_MATERIALS, materials, prefix_end, 0, digest(blob[:prefix_end])), rows))
            tail = blob[pos:]
            objects = object_table(tail, surfaces, native)
            if objects:
                records.append(((MODEL_OBJECTS, surfaces, len(tail), 0, digest(tail)), objects))
                if materials <= 512 and struct.unpack_from('<I', objects)[0]:
                    payload = b'FMD1' + residual[:32] + native
                    if len(payload) > 32 << 20:
                        raise ValueError('Native model tables too large')
                    records.append(((MODEL_TABLES, *storage), payload))
    return records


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


def mounted_archives(game):
    manifest = game/'filesystem'
    archives = ('data.bfs', 'zoom_platform.bfs')
    if manifest.is_file():
        archives = [line.strip() for line in manifest.read_text(encoding='utf-8-sig').splitlines()
                    if line.strip()]
        for name in archives:
            if Path(name).name != name or '\\' in name or ':' in name or not name.lower().endswith('.bfs'):
                raise ValueError(f'Bad archive name: {name!r}')
            if not (game/name).is_file():
                raise FileNotFoundError(game/name)
    return [name for name in archives if (game/name).exists()]


def build(game, output, max_side=128, catalog=None, *, astc=False, hot_list=None):
    if not 0 <= max_side <= 2048:
        raise ValueError('Texture bound must be in 0..2048')
    if not (game/'data.bfs').is_file():
        raise FileNotFoundError(game/'data.bfs')
    output.parent.mkdir(parents=True, exist_ok=True)
    if catalog and catalog.resolve() == output.resolve():
        raise ValueError('Catalog and pack need different paths')
    models = []
    programs = material_programs()
    index = {}
    counts = [0]*(TRACK_SPATIAL+1)
    tracks = {}
    textures = {}
    paths = {}
    archives = mounted_archives(game)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        helper = Path(tmp)/'decode'
        subprocess.run(['clang++', '-std=c++17', '-O2', '-ffp-contract=off', ROOT/'scripts/asset_decode.cpp',
                        '-o', helper], check=True)
        temp_pack = Path(tmp)/'content'
        with temp_pack.open('wb') as out, subprocess.Popen([helper], stdin=subprocess.PIPE,
                                                       stdout=subprocess.PIPE) as decoder:
            out.write(bytes(HEADER.size))

            def add(key, data):
                if key in index:
                    return
                out.write(bytes((-out.tell()) % 16))
                index[key] = ENTRY.pack(*key, digest(data), out.tell(), len(data))
                out.write(data)
                counts[key[0]] += 1

            for name in archives:
                names = archive_paths(game/name)
                # Zoom searches the last mounted archive first, even when
                # an overriding entry cannot be cooked as a model.
                for path in names.values():
                    paths.pop(path, None)
                    textures.pop(path, None)
                    tracks.pop(path, None)
                for archive_key, blob, packed, extent in archive_entries(game/name, stored=True, names=names if max_side else None):
                    if blob.startswith(b'//'):
                        sha = digest(blob)
                        if sha in programs:
                            add((MATERIAL, 0, 0, 0, sha), programs[sha])
                    elif names.get(archive_key, b'').endswith(b'/track_geom.w32'):
                        try:
                            key, table = track_geometry.cook(blob)
                        except (ValueError, struct.error) as error:
                            raise ValueError(f'Bad track {names[archive_key]!r}') from error
                        tracks.setdefault(names[archive_key], (key, table))
                    elif blob.startswith(b'DDS '):
                        chain = list(levels(blob, max_side))
                        if archive_key in names and max_side:
                            path = names[archive_key]
                            atlas = font_atlas(blob, path, decoder)
                            if atlas:
                                textures.setdefault(path, (FONT_ATLAS, atlas))
                                continue
                            texture = texture_path(blob, path, chain) if chain else None
                            if texture:
                                textures.setdefault(path, (TEXTURE_PATH, texture))
                            else:
                                blocks = block_path(blob, path, name, extent)
                                if blocks:
                                    textures.setdefault(path, (BLOCK_PATH, blocks))
                        for mode, w, h, blocks in chain:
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
                            slots = []
                            mesh = model(blob, slots, packed)
                        except (ValueError, struct.error):
                            continue
                        if mesh and catalog:
                            models.append(dict(archive=name, key=f'{archive_key:08x}',
                                               source=next(k[-1].hex() for k, _ in mesh if k[0] == MESH), slots=slots))
                        for key, payload in mesh:
                            add(key, payload)
                            if key[0] == MODEL_FILE and archive_key in names:
                                path = names[archive_key]
                                paths.setdefault(path, struct.pack('<II32s', key[1], key[2], key[4]))
            for path, target in sorted(paths.items()):
                add((MODEL_PATH, 0, 0, 0, digest(path)), target + path)
            for path, (kind, target) in sorted(textures.items()):
                add((kind, 0, 0, 0, digest(path)), target)
            hot_paths = (hot_list or ROOT/'config/hot_textures.txt').read_bytes().splitlines()
            for key, payload in hot_textures(game, textures, hot_paths):
                add(key, payload)
            if astc:
                from astc_cook import cook
                descriptors = (data for kind, data in textures.values() if kind == BLOCK_PATH)
                for key, encoded in cook(game, descriptors, Path(tmp), output):
                    add((ASTC_4X4, *key), encoded)
            for key, table in tracks.values():
                if (TRACK, *key) in index:
                    if ENTRY.unpack(index[(TRACK, *key)])[-3] != digest(table):
                        raise ValueError('Ambiguous track geometry')
                add((TRACK, *key), table)
                add((TRACK_SPATIAL, *key), track_geometry.spatial(table))
            decoder.stdin.close()
            if decoder.wait() or not 0 < len(index) <= 100000:
                raise ValueError('Content build failed')
            directory = b''.join(index[k] for k in sorted(index))
            out.write(directory)
            out.seek(0)
            out.write(HEADER.pack(b'FAC1', len(index), digest(directory)))
        temp_pack.replace(output)
        if catalog:
            catalog.parent.mkdir(parents=True, exist_ok=True)
            catalog.write_text(json.dumps(dict(directory_sha256=digest(directory).hex(),
                                               models=models), indent=2)+'\n')
    print(f'{counts[1]} materials, {counts[2]} RGBA levels, {counts[3]} vertex and '
          f'{counts[4]} index streams, {counts[5]} meshes, {counts[6]} model files, '
          f'{counts[7]} material tables, {counts[8]} object tables, {counts[9]} model paths, {counts[10]} native tables, {counts[11]} texture paths, {counts[12]} BC paths, {counts[13]} tracks, {counts[14]} ASTC chains, {counts[FONT_ATLAS]} font atlases, {counts[HOT_DDS]} hot DDS, {counts[TRACK_SPATIAL]} spatial tables, {output.stat().st_size} bytes')


def prepare_player(binary, game, max_side=128, *, astc=False):
    from prepare_effects import prepare
    prepare(binary, game)
    build(game, binary.parent / 'fo2-content.bin', max_side, astc=astc)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('player', type=Path, nargs='?')
    parser.add_argument('--output', type=Path, help='Build only FAC1 without the game or effect compiler')
    parser.add_argument('--hot-list', type=Path, help='Override common DDS paths with --output. Use an empty file for profiling')
    parser.add_argument('--catalog', type=Path, help='Write model keys and texture slots to JSON with --output')
    parser.add_argument('--max-side', type=int, default=128, help='Largest decoded mip side, 0 to omit pixels')
    parser.add_argument('--astc', action='store_true', help='Cook ASTC 4x4 variants of FTX2 textures')
    args = parser.parse_args()
    if bool(args.output) == bool(args.player):
        parser.error('Choose either a player path or --output')
    if args.output:
        build(args.game.resolve(), args.output.resolve(), args.max_side, args.catalog, astc=args.astc, hot_list=args.hot_list)
    else:
        if args.catalog or args.hot_list:
            parser.error('--catalog and --hot-list require --output')
        prepare_player(args.player.resolve(), args.game.resolve(), args.max_side, astc=args.astc)
