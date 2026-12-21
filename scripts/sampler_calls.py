"""Replace verified game sampler writes after setter folding, before slot encoding."""
import hashlib
import re

# The first load is shared by the two branches at 005AA900. The material
# changes at 005AD1E3..005AD26C use the local x87 window.
_SPLIT = {'005A663A', '005A6666', '005AA8F9', '005AAB1D',
          '005AD1E3', '005AD20A', '005AD232', '005AD258'}
_KEYS = {'1': 'ADDRESS_U', '2': 'ADDRESS_V', '3': 'ADDRESS_W', '5': 'MAG',
         '6': 'MIN', '7': 'MIP', '0xAu': 'MAX_ANISOTROPY'}
# Two setters have a game cache store between the argument pushes and call.
_STACK = {'005A6660': ('ebp', '1', 'edi'), '005AAB30': ('0', '0xAu', 'eax')}
_SETTER = re.compile(r'FO2_DEVICE_(?:DIRECT|ACTION|ARGS|STACK(?:_LW)?)\((?:\w+, )?69, 4\b')
_CALL = re.compile(r'FO2_DEVICE_(?:DIRECT|ACTION|ARGS)\((?:e[cd]x, )?69, 4, e[ac]x, (\w+), (\w+), (\w+)\)')
_PC = re.compile(r'/\* 0x([0-9A-F]{8}):')
# Count, consumed instructions in lift order, canonical calls on repeat refresh.
_EMITTED = re.compile(r'^    fo2_set_sampler\(.*$', re.M)
_UNITS = {
    'recomp_0023.c': (97, '0000fc5061fbdc2c49bc3b3f07af6d0ba5130efb49a908c1107565d082d1d52c',
                      '3ae313d2ee03949ab11a57cbe6fe11b3076938b951547bf63e8ec5e22249fffe'),
    'recomp_0024.c': (4, 'fdaac920344533375d973c0eab54a312aaaf7a43353fbd408cf85d4af9e47bf5',
                     '9dfb4faa67d6ac8166c02640513f8421e1e243eed7d32bea19c0c1e417f78869'),
}


def sampler_calls(source, unit):
    count, expected, emitted = _UNITS[unit]
    lines = source.splitlines(keepends=True)
    consumed = hashlib.sha256()
    edits = []

    def edit(start, end, replacement):
        consumed.update(''.join(lines[start:end]).encode())
        edits.append((start, end, replacement))

    for i, line in enumerate(lines):
        if '0x8DA788' in line and (pc := _PC.search(line)) and pc[1] in _SPLIT:
            edit(i, i + 2, '')
        if 'FO2_DEVICE_' not in line or not _SETTER.search(line):
            continue
        if 'FO2_DEVICE_STACK(' in line:
            address = _PC.search(line)[1]
            if address == '005ACAFE':
                # Effect::OnLostDevice has the same offset and only a receiver.
                # Keep the material call, without probing a graphics descriptor.
                edit(i - 2, i + 1, lines[i-2].replace('FO2_DEVICE_LOAD(eax)', 'MEM32(eax)')
                     + lines[i-1] + line.replace('FO2_DEVICE_STACK(ecx, 69, 4)',
                                                 'RECOMP_ICALL(MEM32(ecx + 0x114u))'))
                continue
            if address not in _STACK:
                raise ValueError(f'Unexpected sampler stack call at {address}')
            slot, key, value = _STACK[address]
            first, end, keep = i - 5, i + 1, lines[i-1]
        else:
            match = _CALL.search(line)
            if not match:
                raise ValueError(f'Unexpected sampler operands in {unit}: {line}')
            slot, key, value = match.groups()
            direct = 'FO2_DEVICE_ARGS' not in line
            first = i - int(direct)
            call = i + 7 + int(direct)
            address = _PC.search(lines[call])[1]
            end = call + (3 if 'RECOMP_ICALL_LW' in lines[call] else 2)
            keep = ''
        # Only the success result survives. No fallbacks or descriptor loads.
        edit(first, end, keep + f'    fo2_set_sampler({slot}, FO2_SAMPLER_{_KEYS[key]}, {value});'
             f' /* sampler {address} */\n    eax = 0;\n')

    if edits:
        if consumed.hexdigest() != expected:
            raise ValueError(f'Unexpected sampler instructions in {unit}: {consumed.hexdigest()}')
        for start, end, replacement in reversed(edits):
            lines[start:end] = [replacement]
    result = ''.join(lines)
    if result.count('fo2_set_sampler(') != count:
        raise ValueError(f'Missing or duplicated sampler writes in {unit}')
    calls = '\n'.join(_EMITTED.findall(result))
    if hashlib.sha256(calls.encode()).hexdigest() != emitted:
        raise ValueError(f'Unexpected native sampler arguments in {unit}')
    return result
