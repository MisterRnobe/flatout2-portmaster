"""Rewrite verified raster setters and disambiguate unrelated +0xe4 calls."""
import hashlib
import re

_KEYS = {
    7: 'DEPTH_TEST', 8: 'FILL', 9: 'SHADE', 14: 'DEPTH_WRITE', 15: 'ALPHA_TEST',
    19: 'SOURCE_BLEND', 20: 'DESTINATION_BLEND', 22: 'CULL', 23: 'DEPTH_FUNC',
    24: 'ALPHA_REF', 25: 'ALPHA_FUNC', 26: 'DITHER', 27: 'BLEND', 29: 'SPECULAR',
    60: 'TEXTURE_FACTOR', 136: 'CLIPPING', 137: 'LIGHTING', 139: 'AMBIENT',
    142: 'LOCAL_VIEWER', 143: 'NORMALIZE_NORMALS', 145: 'DIFFUSE_SOURCE',
    146: 'SPECULAR_SOURCE', 147: 'AMBIENT_SOURCE', 148: 'EMISSIVE_SOURCE',
    175: 'SLOPE_DEPTH_BIAS', 195: 'DEPTH_BIAS',
}
# The engine passes this in ecx, not as the first stack argument.
_VIRTUAL = set('''0058D049 00595228 005979A8 0059EDB8 0059F9B8 005A08FD 005A2519
005A75BB 005A8799 005A89DA 005A8B0D 005A8CCA 005A9494 005A95F8 005A972D
005A98AB 005A9D0D 005AB5EE 005AD489'''.split())
_DIRECT = re.compile(r'FO2_DEVICE_(?:DIRECT|ACTION)\(57, 3, \w+, (\w+), (\w+)\)')
_STACK = re.compile(r'FO2_DEVICE_STACK(_LW)?\((\w+), 57, 3\)')
_PC = re.compile(r'/\* 0x([0-9A-F]{8}):')
# Digests of the consumed lift and emitted calls, in source order.
_UNITS = {
    'recomp_0023.c': ('1dd67c46c5772601e77d976e36aa6871d32e422d26a7461e3f8627c797fff210',
                      '284dcd0db1bb61297d8b8aa67afea8fbbe163ae29e809097a51795195e673540'),
    'recomp_0024.c': ('f604ead7cd43bf3a87aba61eb8f1eb24ecb7d3def190c1e333ddad2bf1500b70',
                      'e799c67411f416a59f4675d1d45096bd5835cbb6fd6967c3c88e8c306d46aba2'),
}


def raster_calls(source, unit):
    lines = source.splitlines(keepends=True)
    consumed = hashlib.sha256()
    edits = []

    def edit(start, end, replacement):
        consumed.update(''.join(lines[start:end]).encode())
        edits.append((start, end, replacement))

    for i, line in enumerate(lines):
        if 'FO2_DEVICE_' not in line or '57, 3' not in line:
            continue
        keep = ''
        if direct := _DIRECT.search(line):
            key, value = direct.groups()
            start = i - 1
            if start < 0 or ' = MEM32(0x8DA788);' not in lines[start]:
                raise ValueError(f'Unexpected direct raster receiver in {unit}')
            call = lines[i+7]
            address = _PC.search(call)[1]
            end = i + (10 if 'RECOMP_ICALL_LW' in call else 9)
        elif stack := _STACK.search(line):
            address = _PC.search(line)[1]
            if address in _VIRTUAL:
                lw, table = stack.groups()
                for j in range(i-1, max(-1, i-64), -1):
                    if lines[j].startswith(f'    {table} = '):
                        if 'FO2_DEVICE_LOAD(' in lines[j]:
                            edit(j, j+1, lines[j].replace('FO2_DEVICE_LOAD(', 'MEM32('))
                        break
                target = f'MEM32({table} + 0xE4u)'
                invoke = f'RECOMP_ICALL_LW(0, {target})' if lw else f'RECOMP_ICALL({target})'
                edit(i, i+1, _STACK.sub(invoke, line) + ('    RECOMP_FLAGS_IN();\n' if lw else ''))
                continue
            # Preserve game cache stores between pushes, including the long
            # initial state setup and the two depth attachment branches.
            start = i - (17 if address == '005A6438' else 6)
            end = i + 1
            chunk = lines[start:i]
            value, key, receiver = re.findall(r'PUSH32\(esp, (\w+)\)', ''.join(chunk))
            if not any(f'{receiver} = MEM32(0x8DA788)' in x for x in chunk):
                raise ValueError(f'Unexpected raster receiver at {address}')
            keep = ''.join(x for x in chunk if x.startswith('    MEM32('))
        else:
            continue
        name = _KEYS[int(key.rstrip('u'), 0)]
        edit(start, end, keep + f'    fo2_set_raster(FO2_RASTER_{name}, {value});'
             f' /* raster {address} */\n    eax = 0;\n')

    before, after = _UNITS[unit]
    if edits and consumed.hexdigest() != before:
        raise ValueError(f'Unexpected raster instructions in {unit}')
    for start, end, replacement in reversed(edits):
        lines[start:end] = [replacement]
    result = ''.join(lines)
    output = re.findall(r'^    (?:fo2_set_raster\(.*|RECOMP_ICALL.*0xE4u\).*?)$', result, re.M)
    emitted = hashlib.sha256('\n'.join(output).encode()).hexdigest()
    if emitted != after or re.search(r'FO2_DEVICE_\w+\((?:\w+, )?57, 3\b', result):
        raise ValueError(f'Unexpected raster instructions in {unit}')
    return result
