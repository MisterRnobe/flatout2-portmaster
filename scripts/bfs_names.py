"""Decode the BFS filename dictionary once, while cooking FAC1."""
import struct


def archive_paths(path):
    with path.open('rb') as f:
        magic, _, data, count, buckets, table = struct.unpack('<6I', f.read(24))
        if magic != 0x31736662 or count > 100000 or table + count*24 > data:
            raise ValueError('Bad BFS directory')
        if not buckets and table == 24:
            return {}  # Minimal archives without a filename dictionary.
        start = 20 + 8*buckets
        if not 20 <= table-start <= 32 << 20:
            raise ValueError('Bad BFS dictionary size')
        f.seek(start)
        names = f.read(table-start)
        entries = f.read(count*24)
    if len(names) != table-start or len(entries) != count*24:
        raise ValueError('Short BFS index')
    size, offsets, lengths, tree, bits = struct.unpack_from('<5I', names)
    n = (lengths-offsets)//4
    if not (size == len(names) and 20 <= offsets < lengths < tree < bits <= size and
            offsets+4*n == lengths and lengths+2*n == tree and not (bits-tree)%2):
        raise ValueError('Bad BFS filename dictionary')
    nodes = struct.unpack_from(f'<{(bits-tree)//2}H', names, tree)
    cache = {}

    def decode(index):
        if index in cache:
            return cache[index]
        if index >= n:
            raise ValueError('Bad BFS string index')
        offset, = struct.unpack_from('<I', names, offsets+4*index)
        length, = struct.unpack_from('<H', names, lengths+2*index)
        if length > 1023 or bits+offset > size:
            raise ValueError('Bad BFS string extent')
        pos = (bits+offset)*8
        out = bytearray()
        for _ in range(length):
            node = 0
            while nodes[node] < 0x8000:
                if pos >= size*8:
                    raise ValueError('Truncated BFS name')
                child = node+1 if names[pos//8] & (1 << (pos%8)) else nodes[node]
                if not node < child < len(nodes):
                    raise ValueError('Bad BFS filename tree')
                node = child
                pos += 1
            out.append(nodes[node] & 255)
        cache[index] = bytes(out)
        return cache[index]

    result = {}
    for *_, key in struct.iter_unpack('<6I', entries):
        name = decode(key & 65535) + b'/' + decode(key >> 16)
        if len(name) > 1023 or b'\0' in name:
            raise ValueError('Bad BFS filename')
        result[key] = name.lower().replace(b'\\', b'/')
    return result
