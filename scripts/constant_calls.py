"""Lower fixed float4 uploads outside the palette and register probes."""
import hashlib
import re

# First instruction, size in normalized lift lines, original call, stage,
# first row, row count. The setup at 005A6323 sets edi=1 and the following
# test sets ebp=0 before the conditional PS0 update.
_SITES = {
    'recomp_0023.c': (
        'f042efab393f8fc8e12c020a1360de65c8f35910260bbd419bd88acde46b2901', [
            ('005A6323', 16, '005A635B', 'VERTEX', 15, 1),
            ('005A638C', 8, '005A639B', 'PIXEL', 0, 1),
            ('005A886E', 17, '005A88B6', 'PIXEL', 3, 1),
            ('005A88BC', 8, '005A88CD', 'PIXEL', 4, 1),
            ('005A88D3', 8, '005A88E4', 'PIXEL', 5, 1),
            ('005A8B5B', 10, '005A8B74', 'PIXEL', 3, 1),
            ('005A94F2', 8, '005A9506', 'PIXEL', 3, 1),
            ('005A9510', 11, '005A951D', 'PIXEL', 4, 1),
            ('005A967C', 12, '005A9689', 'PIXEL', 3, 1),
            ('005A97E6', 12, '005A9813', 'PIXEL', 3, 1),
            ('005A98FD', 19, '005A9951', 'PIXEL', 3, 1),
            ('005A9DEB', 12, '005A9E18', 'PIXEL', 5, 1),
            ('005AAC36', 15, '005AAC66', 'VERTEX', 14, 1),
            ('005AB384', 51, '005AB445', 'VERTEX', 0, 4),
            ('005AB44B', 12, '005AB45C', 'VERTEX', 4, 4),
        ]),
    'recomp_0024.c': (
        'eef5dec44233fcd83beda677b5d1fd24df904f0d4f7f6a2d16826cd66d8f2332', [
            ('005AB8B3', 12, '005AB8C4', 'PIXEL', 1, 1),
            ('005ABA2C', 13, '005ABA5B', 'VERTEX', 22, 1),
            ('005AD0CB', 16, '005AD0F5', 'PIXEL', 6, 1),
            ('005B10D1', 11, '005B10DF', 'VERTEX', 32, 1),
            ('005B1450', 13, '005B1495', 'VERTEX', 32, 1),
            ('005B1556', 9, '005B1573', 'VERTEX', 32, 1),
            ('005B18ED', 12, '005B1911', 'VERTEX', 64, 3),
        ]),
}
# Verify cached output too, including stack arithmetic before each call.
_NATIVE = {
    'recomp_0023.c': ('b1b352277b9c922367cedeb7766b937f54752c75641188d0f3f210df95e99afa',
                      [11, 3, 12, 3, 3, 5, 3, 2, 2, 7, 14, 7, 10, 46, 2]),
    'recomp_0024.c': ('abc36b9dc48bc2bb44272b5d31bfe7dbe433195330032da99d1ea846d237cb63',
                      [2, 8, 11, 2, 8, 4, 7]),
}
_PUSH = re.compile(r'PUSH32\(esp, (\w+)\);')
_LOCAL = re.compile(r'esp \+ 0x([A-F0-9]+)')


def _lower(block, pc, stage, first, count):
    pushes = [(i, m[1]) for i, line in enumerate(block) if (m := _PUSH.search(line))]
    # 005A6323 saves three registers before the four arguments.
    args = dict(pushes[-4:])
    data = pushes[-3][1]
    result = []
    removed = 0
    for i, line in enumerate(block):
        if 'FO2_DEVICE_DIRECT(' in line or 'FO2_DEVICE_ACTION(' in line:
            break  # Both branches contain only the setter and its fallback.
        if i in args:
            removed += 4
        elif not any(token in line for token in ('MEM32(0x8DA788)', 'FO2_DEVICE_LOAD(', 'FO2_DEVICE_STACK')):
            # Preserve the absolute addresses of interleaved stores and x87
            # temporaries, accounting only for arguments already removed.
            if removed and 'esp' in line:
                code, marker, annotation = line.partition('/*')
                code = _LOCAL.sub(lambda m: f'esp + 0x{int(m[1], 16)-removed:X}', code)
                line = code + marker + annotation
            result.append(line)
    result.append(f'    fo2_set_float_constants(FO2_CONSTANT_{stage}, {first}, {count}, '
                  f'(const void*)ADDR({data})); /* constants {pc} */\n    eax = 0;\n')
    return ''.join(result)


def constant_calls(source, unit):
    digest, sites = _SITES[unit]
    lines = source.splitlines(keepends=True)
    if '/* constants ' in source:
        expected, lengths = _NATIVE[unit]
        ends = [i+2 for i, line in enumerate(lines) if '/* constants ' in line]
        cached = hashlib.sha256()
        for end, length in zip(ends, lengths):
            cached.update(''.join(lines[end-length:end]).encode())
        if len(ends) != len(sites) or cached.hexdigest() != expected or any(
                f'0x{pc}: call' in source for _, _, pc, *_ in sites):
            raise ValueError(f'Changed native constant producer in {unit}')
        return source
    starts = {pc for pc, *_ in sites}
    indexes = [i for i, line in enumerate(lines)
               if (m := re.search(r'/\* 0x([0-9A-F]{8}):', line)) and m[1] in starts]
    blocks = [lines[i:i+size] for i, (_, size, *_) in zip(indexes, sites)]
    if len(indexes) != len(sites) or hashlib.sha256(''.join(map(''.join, blocks)).encode()).hexdigest() != digest:
        raise ValueError(f'Changed float constant producer in {unit}')
    for i, block, (_, size, *spec) in reversed(list(zip(indexes, blocks, sites))):
        lines[i:i+size] = [_lower(block, *spec)]
    return ''.join(lines)
