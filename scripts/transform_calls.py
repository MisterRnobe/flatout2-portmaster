"""Replace verified matrix writes and restore the three engine +0xb0 calls."""
import hashlib
import re

# The first argument push moved esp by four before the local store. Keep
# the same destination for the later read at 005A5F9B.
_INITIAL = """    MEM32(esp + 0x1C) = eax;
    MEM32(esi + 0xC) = eax;
    MEM32(esi + 0x10) = edx;
    fo2_set_transform(FO2_MATRIX_WORLD, (const void*)ADDR(0x008E5E80u)); /* matrix 005A5F56 */
    fo2_set_transform(FO2_MATRIX_VIEW, (const void*)ADDR(0x008E5E80u)); /* matrix 005A5F6B */
    fo2_set_transform(FO2_MATRIX_TEXTURE0, (const void*)ADDR(0x008E5E80u)); /* matrix 005A5F80 */
    fo2_set_transform(FO2_MATRIX_TEXTURE1, (const void*)ADDR(0x008E5E80u)); /* matrix 005A5F95 */
    eax = 0;
"""
_PROJECTION = """    fo2_set_transform(FO2_MATRIX_PROJECTION, (const void*)ADDR(0x008E5F40u)); /* matrix 005A7362 */
    eax = 0;
"""
_OVERLAY = """    ecx = esp;
    fo2_set_transform(FO2_MATRIX_PROJECTION, (const void*)ADDR(ecx)); /* matrix 005AB470 */
    eax = 0;

"""
_RESTORE = """    MEM32(0x8E5DF4) = 1;
    fo2_set_transform(FO2_MATRIX_PROJECTION, (const void*)ADDR(0x008E5F40u)); /* matrix 005AB4B3 */
    eax = 0;

"""
_RANGES = {
    '005A5F3A': ('    ecx = MEM32(esp + 0x1C); /* 0x005A5F9B:', _INITIAL, 1),
    '005A7353': ('    edx = MEM32(0x8E5F68); /* 0x005A7368:', _PROJECTION, 2),
    '005AB462': ('L_005AB476:', _OVERLAY, 1),
    '005AB49A': ('L_005AB4B9:', _RESTORE, 1),
}
# Ordinary engine receivers in ecx, each with a single pointer argument.
_ENGINE = {'00592524': '0059252D', '005964E4': '005964ED', '005995FA': '0059964C'}
_PC = re.compile(r'/\* 0x([0-9A-F]{8}):')


def transform_calls(source):
    lines = source.splitlines(keepends=True)
    consumed = hashlib.sha256()
    edits = []
    for i, line in enumerate(lines):
        if not (match := _PC.search(line)):
            continue
        pc = match[1]
        if pc in _RANGES:
            stop, replacement, _ = _RANGES[pc]
            end = next((j for j in range(i+1, min(i+64, len(lines))) if lines[j].startswith(stop)), None)
        elif pc in _ENGINE:
            marker = '/* 0x' + _ENGINE[pc] + ':'
            end = next((j+1 for j in range(i+1, min(i+32, len(lines))) if marker in lines[j]), None)
            if end is None:
                raise ValueError(f'Missing engine call near {pc}')
            if '0xB0u));' in lines[end-1]:
                continue
            table = 'edx' if pc == '00592524' else 'ebx'
            local = pc != '00592524'
            target = f'MEM32({table} + 0xB0u)'
            invoke = f'RECOMP_ICALL_LW(0, {target})' if local else f'RECOMP_ICALL({target})'
            replacement = ''.join(lines[i:end-1]).replace('FO2_DEVICE_LOAD(', 'MEM32(')
            replacement += '    ' + invoke + '; ' + lines[end-1][lines[end-1].index(marker):]
            if local:
                replacement += '    RECOMP_FLAGS_IN();\n'
        else:
            continue
        if end is None:
            raise ValueError(f'Missing transform boundary near {pc}')
        consumed.update(''.join(lines[i:end]).encode())
        edits.append((i, end, replacement))
    if edits and consumed.hexdigest() != '4a550b0ff4454818c9792ce87d3a2920f926f1d4e14838d5c7b5fecbde388d8f':
        raise ValueError('Unexpected transform instructions')
    for start, end, replacement in reversed(edits):
        lines[start:end] = [replacement]
    result = ''.join(lines)
    for stop, body, count in _RANGES.values():
        if result.count(body + stop) != count:
            raise ValueError(f'Unexpected transform writes before {stop}')
    if result.count('fo2_set_transform(') != 8 or re.search(r'FO2_DEVICE_\w+\((?:\w+, )?(?:44|46), 3\b', result):
        raise ValueError('Unexpected transform call count')
    for address in _ENGINE.values():
        if result.count(f'0xB0u)); /* 0x{address}:') != 1:
            raise ValueError(f'Missing engine call at {address}')
    return result
