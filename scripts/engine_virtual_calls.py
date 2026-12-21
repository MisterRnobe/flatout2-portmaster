"""Restore engine virtual calls misidentified as texture or scissor setters."""
from collections import Counter
import hashlib
import re

# Call PC -> table load PC. These receivers are engine objects in ecx.
# Several dispatch entries share the same lifted instructions.
_SITES = {
    'recomp_0023.c': {
        '0059CEAC': '0059CEA6', '0059CF00': '0059CED4', '0059CF4E': '0059CF32',
        '005A8407': '005A83FB', '005A8569': '005A8558', '005A85B9': '005A85B4',
        '005AA309': '005AA2FE',
    },
    'recomp_0024.c': {
        '005AF1D9': '005AF1D2', '005AF4B9': '005AF4B0',
        '005AF672': '005AF663', '005AFA7B': '005AFA72',
    },
}
_COPIES = {'005AF1D9': 4, '005AF672': 2}
_PC = re.compile(r'/\* 0x([0-9A-F]{8}):')
_STACK = re.compile(r'FO2_DEVICE_STACK\((\w+), (65, 3|75, 2)\)')
_ARGS = re.compile(r'    if \(FO2_DEVICE_ARGS\(\w+, (65, 3|75, 2), ')
# Check the complete restored sequences, including argument pushes, stores
# and the table register. Repeated refreshes must have the same digest.
_DIGEST = {
    'recomp_0023.c': 'a630ade7fb996aed25ed3fc288402d3f6c9b88b7464971def16cf7cd06db0922',
    'recomp_0024.c': '1465de63e0e354f0f576de82bbe7721539352b596adda3f68b1b6e97ee6770fb',
}


def engine_virtual_calls(source, unit):
    sites = _SITES[unit]
    loads = set(sites.values())
    lines = source.splitlines(keepends=True)
    found = Counter()
    digest = hashlib.sha256()
    start = None
    for i, line in enumerate(lines):
        if not (pc := _PC.search(line)):
            continue
        address = pc[1]
        if address in loads:
            start = i
        if address not in sites:
            continue
        if start is None or _PC.search(lines[start])[1] != sites[address]:
            raise ValueError(f'Unexpected engine table load at {address}')
        found[address] += 1
        lines[start] = lines[start].replace('FO2_DEVICE_LOAD(', 'MEM32(')
        if stack := _STACK.search(line):
            offset = '104' if stack[2] == '65, 3' else '12C'
            lines[i] = _STACK.sub(f'RECOMP_ICALL(MEM32({stack[1]} + 0x{offset}u))', line)
        elif 'u)); /*' not in line:
            # Keep the original argument pushes and call, dropping the
            # speculative success branch. The engine consumes eax.
            branch = next((j for j in range(start, i) if _ARGS.match(lines[j])), None)
            if (branch is None or lines[branch+1:branch+3] != ['        eax = 0;\n', '    } else {\n']
                    or lines[i+1] != '    }\n'):
                raise ValueError(f'Unexpected device fallback at {address}')
            lines[branch:branch+3] = ['', '', '']
            for j in range(branch+3, i+1):
                lines[j] = lines[j][4:]
            lines[i] = lines[i].replace(')); /*', 'u)); /*')
            lines[i+1] = ''
        digest.update(''.join(lines[start:i+1]).encode())
        start = None
    result = ''.join(lines)
    expected = {pc: _COPIES.get(pc, 1) for pc in sites}
    if found != expected or digest.hexdigest() != _DIGEST[unit]:
        raise ValueError(f'Unexpected engine virtual calls in {unit}')
    if re.search(r'FO2_DEVICE_\w+\((?:\w+, )?(?:65, 3|75, 2)\b', result):
        raise ValueError(f'Unclassified texture or scissor call in {unit}')
    return result
