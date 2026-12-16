"""Validate the full FAC1 directory, payloads and native mesh references."""
import argparse
import track_geometry
from pathlib import Path
import struct
from prepare_content import TRACK_SPATIAL, HOT_DDS, FONT_ATLAS, is_font, ASTC_4X4, read_directory, MATERIAL, RGBA, VERTICES, INDICES, MESH, MODEL_FILE, MODEL_MATERIALS, MODEL_OBJECTS, MODEL_PATH, MODEL_TABLES, TEXTURE_PATH, BLOCK_PATH, TRACK, model, object_table, digest, material_programs


def require(condition, label):
    if not condition:
        raise ValueError(f'Invalid content pack {label}')


def check(path):
    programs = material_programs()
    surfaces = 0
    prefixes = {}
    tails = {}
    native = set()
    variants = {}
    compressed = {}
    with path.open('rb') as f:
        entries = read_directory(f)

        def read(key):
            require(key in entries, 'stream reference')
            offset, length, sha = entries[key]
            f.seek(offset)
            data = f.read(length)
            require(digest(data) == sha, 'payload checksum')
            return data

        for key in sorted(entries):
            kind, a, b, c, source = key
            data = read(key)
            if kind == TRACK:
                track_geometry.validate(data, key[1:])
            elif kind == TRACK_SPATIAL:
                require(data == track_geometry.spatial(read((TRACK, *key[1:]))), 'track spatial order')
            elif kind == MESH:
                n, draws, materials = struct.unpack_from('<3I', data)
                require(0 < n <= 256 and 0 < draws <= 4096 and 0 < materials <= 1024 and
                        len(data) == 12+48*n+32*draws, 'mesh size')
                refs = list(struct.iter_unpack('<4I32s', data[12:12+48*n]))
                require(all(ref in entries and ref[0] in (VERTICES, INDICES) for ref in refs),
                        'mesh references')
                require(sum(entries[ref][1] for ref in refs) <= 32 << 20, 'mesh stream budget')
                indices = {i: memoryview(read(ref)).cast('H') for i, ref in enumerate(refs)
                           if ref[0] == INDICES}
                for mat, vb, first, nv, ib, start, ni, strip in struct.iter_unpack('<8I', data[12+48*n:]):
                    require(mat < materials and vb < n and refs[vb][0] == VERTICES and
                            nv and first+nv <= refs[vb][3] and ib in indices and ni >= 3 and
                            (strip or ni % 3 == 0) and
                            start+ni <= len(indices[ib]) and strip in (0, 1), 'draw')
                    selected = indices[ib][start:start+ni]
                    require(first <= min(selected) and max(selected) < first+nv, 'vertex range')
                    surfaces += 1
            elif kind == MODEL_FILE:
                require(0 < a <= 32 << 20 and 0 < b <= 32 << 20 and c == 0 and
                        len(data) >= 44, 'model file')
                model_id, split = struct.unpack_from('<32sI', data)
                require(8 <= split <= len(data)-36, 'model prefix')
                # Verify the original byte view independently of the C++ loader.
                mesh = read((MESH, 0, 0, 0, model_id))
                n, draws, _ = struct.unpack_from('<3I', mesh)
                out = bytearray(data[36:36+split])
                prefix_key = (MODEL_MATERIALS, struct.unpack_from('<I', mesh, 8)[0], split, 0, digest(out))
                if prefix_key in entries:
                    prefixes[prefix_key] = key
                out.extend(struct.pack('<I', n))
                refs = list(struct.iter_unpack('<4I32s', mesh[12:12+48*n]))
                for ref in refs:
                    kind_id, stride, layout, count_items, _ = ref
                    out.extend(struct.pack('<3I', 1 if kind_id == VERTICES else 2, 0, count_items))
                    if kind_id == VERTICES:
                        out.extend(struct.pack('<2I', stride, layout))
                    out.extend(read(ref))
                out.extend(struct.pack('<I', draws))
                for mat, vb, first, nv, ib, start, ni, strip in struct.iter_unpack('<8I', mesh[12+48*n:]):
                    out.extend(struct.pack('<12I', 0, mat, nv, refs[vb][2], ni-2 if strip else ni//3,
                                           5 if strip else 4, ni, 2, vb, first*refs[vb][1], ib, start*2))
                tail = data[36+split:]
                tails[(MODEL_OBJECTS, draws, len(tail), 0, digest(tail))] = key
                out.extend(tail)
                require(len(out) == a and digest(out) == model_id, 'model reconstruction')
                # Re-cook the verified logical file. Its stored form contributes
                # only the lookup key, which the directory already supplies.
                tables = [payload for row, payload in model(out, packed=out) if row[0] == MODEL_TABLES]
                if tables:
                    target = (MODEL_TABLES, a, b, 0, source)
                    require(target in entries and read(target) == tables[0], 'native model tables')
                    native.add(target)
            elif kind == MODEL_TABLES:
                require(key in native, 'orphan native model tables')
            elif kind == MODEL_PATH:
                require(a == b == c == 0 and 40 < len(data) <= 1063, 'model path')
                raw, packed, sha = struct.unpack_from('<II32s', data)
                name = data[40:]
                require(name == name.lower() and b'\\' not in name and b'\0' not in name and
                        digest(name) == source and (MODEL_FILE, raw, packed, 0, sha) in entries,
                        'model path target')
            elif kind == MODEL_OBJECTS:
                require(key in tails and data == object_table(read(tails[key])[-b:], a), 'object table')
            elif kind == MODEL_MATERIALS:
                require(key in prefixes and len(data) == 108*a, 'material table')
                prefix = read(prefixes[key])[36:36+b]
                require(struct.unpack_from('<2I', prefix) == (0x20000, a), 'material header')
                pos = 8
                for row in range(0, len(data), 108):
                    require(prefix[pos:pos+4] == b'MATC', 'material tag')
                    pos += 4
                    for slot, length in enumerate(struct.unpack_from('<4I', data, row)):
                        require(prefix.find(b'\0', pos) == pos+length, 'material string')
                        pos += length+1
                        if slot == 0:
                            require(pos+116 <= b, 'material parameters')
                            values = struct.unpack_from('<6I', data, row+16)
                            require(struct.unpack_from('<6I', prefix, pos) ==
                                    (values[1], values[0], values[3], values[2], values[4], values[5])
                                    and data[row+40:row+108] == prefix[pos+48:pos+116], 'material values')
                            pos += 116
                require(pos == b, 'material extent')
            elif kind in (VERTICES, INDICES):
                layouts = ((2, 0),) if kind == INDICES else ((12, 2), (32, 0x112), (36, 0x152))
                require((a, b) in layouts and len(data) == a*c and digest(data) == source, 'stream')
            elif kind == FONT_ATLAS:
                require(a == b == c == 0 and len(data) >= 8, 'atlas key')
                tag, length = struct.unpack_from('<4sI', data)
                name = data[8:8+length]
                require(tag == b'FAT1' and 0 < length <= 1023 and len(data) == 8+length+2048**2
                        and is_font(name) and name == name.lower() and b'\\' not in name
                        and b'\0' not in name and digest(name) == source, 'BC3 font atlas')
            elif kind == BLOCK_PATH:
                require(a == b == c == 0 and len(data) >= 76, 'BC path')
                tag, mode, w, h, n, length, size, flags, offset, stored, raw, _ = struct.unpack_from(
                    '<4s10I32s', data)
                require(tag == b'FTX2' and mode in (1, 3, 5) and 128 < max(w, h) <= 4096
                        and min(w, h) >= 4 and not (w & (w-1) or h & (h-1)) and
                        n in (1, max(w, h).bit_length()), 'BC layout')
                path_bytes, archive = data[76:76+length], data[76+length:]
                require(0 < length <= 1023 and len(path_bytes) == length and
                        digest(path_bytes) == source and path_bytes == path_bytes.lower() and
                        not any(c in path_bytes for c in (0, 92)) and len(archive) == size and
                        0 < size <= 255 and archive.lower().endswith(b'.bfs') and
                        not any(c in archive for c in (0, 47, 58, 92)), 'BC names')
                expected = 128 + sum(max(1, w >> (i+2))*max(1, h >> (i+2))*
                                     (8 if mode == 1 else 16) for i in range(n))
                require(flags in (0, 1) and offset >= 24 and 0 < stored <= 32 << 20 and
                        (flags or stored == raw) and raw == expected <= 32 << 20, 'BC extent')
                if flags:
                    compressed[data[44:76]] = raw
                variants[(ASTC_4X4, mode, w, h, data[44:76])] = (expected-128)*(2 if mode == 1 else 1)
            elif kind == HOT_DDS:
                require(a == b == c == 0 and compressed.get(source) == len(data)
                        and entries[key][2] == source, 'hot DDS source')
            elif kind == ASTC_4X4:
                require(variants.get(key) == len(data), 'ASTC source or mip extent')
            elif kind == TEXTURE_PATH:
                require(a == b == c == 0 and len(data) >= 24, 'texture path')
                tag, mode, w, h, levels, length = struct.unpack_from('<4s5I', data)
                require(tag == b'FTX1' and mode in (1, 3, 5) and
                        0 < w <= 2048 and 0 < h <= 2048 and not (w & (w-1) or h & (h-1)) and
                        levels in (1, max(w, h).bit_length()), 'texture layout')
                pos = 24 + length
                name = data[24:pos]
                require(0 < length <= 1023 and len(name) == length and name == name.lower()
                        and b'\\' not in name and b'\0' not in name and digest(name) == source,
                        'texture name')
                for _ in range(levels):
                    size = ((w+3)//4)*((h+3)//4)*(8 if mode == 1 else 16)
                    sha = data[pos:pos+32]
                    pos += 32
                    require(pos+size <= len(data) and digest(data[pos:pos+size]) == sha and
                            (RGBA, mode, w, h, sha) in entries, 'texture level')
                    pos += size
                    w, h = max(1, w//2), max(1, h//2)
                require(pos == len(data), 'texture extent')
            elif kind == RGBA:
                require(a in (1, 3, 5) and 0 < b <= 2048 and 0 < c <= 2048 and len(data) == b*c*4, 'pixels')
            else:
                require(kind == MATERIAL and programs.get(source) == data, 'program')
    return len(entries), surfaces


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pack', type=Path)
    count, draws = check(parser.parse_args().pack)
    print(f'Validated {count} payloads and {draws} surface ranges')
