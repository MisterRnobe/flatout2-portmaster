"""Cook W32 track draw ranges and local bounds. Streams stay in the game's live registry."""
import hashlib
import math
import struct

HEADER = struct.Struct('<4s4I')
STREAM = struct.Struct('<4I32s')
DRAW = struct.Struct('<8I6f')
LAYOUTS = {0x102: 20, 0x142: 24, 0x112: 32, 0x152: 36, 0x202: 28, 0x212: 40}


def require(ok):
    if not ok:
        raise ValueError('Invalid track geometry')


def cook(blob):
    pos = 0

    def words(n):
        nonlocal pos
        values = struct.unpack_from(f'<{n}I', blob, pos)
        pos += 4*n
        return values

    version, variant, materials = words(3)
    require(version == 0x20001 and variant in (0, 1) and 0 < materials <= 1024)
    for _ in range(materials):
        require(blob[pos:pos+4] == b'MATC')
        pos = blob.index(0, pos+4)+117
        for _ in range(3):
            pos = blob.index(0, pos)+1

    count, = words(1)
    require(0 < count <= 256)
    streams = []
    packed = bytearray()
    for _ in range(count):
        kind, flags, n = words(3)
        require(not flags and kind in (1, 2, 3) and 0 < n <= 65535)
        stride, layout = words(2) if kind == 1 else (2, 0) if kind == 2 else (words(1)[0], 0)
        require((kind != 1 or LAYOUTS.get(layout) == stride) and (kind != 3 or stride == 28))
        end = pos+stride*n
        require(end <= len(blob))
        data = memoryview(blob)[pos:end]
        pos = end
        # The lighting file can change vertex colours. Only XYZ determines bounds.
        if kind == 1:
            xyz = struct.Struct(f'<3f{stride-12}x')
            positions = list(xyz.iter_unpack(data))
            require(all(math.isfinite(x) for v in positions for x in v))
            fingerprint = hashlib.sha256(b''.join(data[i:i+12] for i in range(0, len(data), stride)))
        else:
            positions = None
            fingerprint = hashlib.sha256(data)
        packed.extend(STREAM.pack(kind, n, stride, layout, fingerprint.digest()))
        streams.append((kind, n, stride, layout, data, positions))

    surfaces, = words(1)
    require(0 < surfaces <= 65536)
    draws = bytearray()
    anchor = None
    budget = 1 << 24
    for i in range(surfaces):
        flags, mat, nv, layout, tris, topology, ni, refs, vb, vo = words(10)
        require(mat < materials and vb < count and 0 < nv <= 65535)
        kind, vertices, stride, fvf, _, positions = streams[vb]
        if flags == 1:  # packed billboard points, expanded at runtime
            require(i and refs == 1 and kind == 3 and not topology and not ni and nv == 4*tris
                    and vo % stride == 0 and vo//stride+tris <= vertices)
            draws.extend(bytes(DRAW.size))
            continue
        ib, io = words(2)
        require(not flags and refs == 2 and kind == 1 and ib < count and layout == fvf
                and topology in (4, 5) and tris and ni == (3*tris if topology == 4 else tris+2)
                and ni <= 65535 and not vo % stride and not io % 2)
        first, start = vo//stride, io//2
        index = streams[ib]
        budget -= nv+ni
        require(budget >= 0 and index[0] == 2 and first+nv <= vertices and start+ni <= index[1])
        selected = index[4][io:io+ni*2].cast('H')
        require(first <= min(selected) and max(selected) < first+nv)
        if not i:
            anchor = hashlib.sha256(index[4]).digest()
        axes = tuple(zip(*positions[first:first+nv]))
        draws.extend(DRAW.pack(mat, vb, first, nv, ib, start, ni, int(topology == 5),
                               *map(min, axes), *map(max, axes)))
    fixed, = words(1)
    require(0 < fixed <= surfaces and pos+36*fixed <= len(blob))
    for i in range(fixed):
        require(words(2) == (i, i))
        pos += 28
    return (surfaces, fixed, 0, anchor), HEADER.pack(b'FTG1', count, surfaces, fixed, materials)+packed+draws


def validate(data, key):
    tag, count, surfaces, fixed, materials = HEADER.unpack_from(data)
    require(tag == b'FTG1' and key[:3] == (surfaces, fixed, 0) and 0 < count <= 256
            and 0 < fixed <= surfaces <= 65536 and 0 < materials <= 1024)
    end = HEADER.size+STREAM.size*count
    require(len(data) == end+DRAW.size*surfaces)
    streams = list(STREAM.iter_unpack(data[HEADER.size:end]))
    for kind, n, stride, layout, _ in streams:
        require(0 < n <= 65535 and ((kind == 1 and LAYOUTS.get(layout) == stride)
                or (kind, stride, layout) in ((2, 2, 0), (3, 28, 0))))
    for i, row in enumerate(DRAW.iter_unpack(data[end:])):
        if i and not any(row):
            continue
        mat, vb, first, nv, ib, start, ni, strip = row[:8]
        require(mat < materials and vb < count and ib < count and streams[vb][0] == 1
                and streams[ib][0] == 2 and nv and first+nv <= streams[vb][1]
                and ni >= 3 and start+ni <= streams[ib][1] and strip in (0, 1)
                and (strip or not ni % 3) and (i or streams[ib][4] == key[3])
                and all(map(math.isfinite, row[8:])) and all(row[j] <= row[j+3] for j in range(8, 11)))


def spatial(table):
    """Two permutations of non-billboard surface IDs, independent of live material selection."""
    _, streams, surfaces, _, _ = HEADER.unpack_from(table)
    start = HEADER.size + streams*STREAM.size
    boxes = {i: row[8:] for i, row in enumerate(DRAW.iter_unpack(table[start:])) if row[3]}
    require(0 < len(boxes) <= surfaces <= 65536)

    def partition(ids):
        if len(ids) <= 8:
            return ids
        def extent(axis):
            return max(boxes[i][axis+3] for i in ids) - min(boxes[i][axis] for i in ids)
        axis = max(range(3), key=extent)
        ids.sort(key=lambda i: boxes[i][axis]+boxes[i][axis+3])
        mid = len(ids)//2
        return partition(ids[:mid]) + partition(ids[mid:])

    order = partition(list(boxes))
    heights = sorted(boxes, key=lambda i: boxes[i][1])
    return b'FSP1' + struct.pack(f'<{2*len(boxes)}H', *order, *heights)
