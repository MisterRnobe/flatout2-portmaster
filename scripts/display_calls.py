"""Lift complete display queries, including argument pushes and receiver loads."""
import hashlib
import re

# First instruction, call PC, replacement. Keep saved registers and interleaved
# stores. Stack offsets below refer to ESP before the removed argument pushes.
_PROBE = {
    '005A587C': ('005A5887', '''PUSH32(esp, ebp);
    PUSH32(esp, edi);
    eax = fo2_display_count();'''),
    '005A58A0': ('005A58AB', '''edx = esp + 0x1C;
    eax = fo2_display_caps(edi, 1, edx);'''),
    '005A5B2B': ('005A5B47', '''ebx = esp + 0x20;
    MEM32(ebp + 0x20) = edi;
    MEM32(esi + 0x228) = 1;
    eax = fo2_display_current(ebx);'''),
    '005A63A9': ('005A63B8', 'eax = fo2_display_caps(edx, edi, 0x008DA2E0u);'),
    '005A69E5': ('005A6A11', '''{
        const uint32_t format = ecx;
        ecx = MEM32(esi + 0x70);
        MEM32(0x8DA7AC) = ebp;
        MEM32(0x8DA7B0) = ebp;
        MEM32(0x8DA7B4) = ebp;
        MEM32(0x8DA7C0) = ebp;
        eax = fo2_display_format(format, 3, 1);
    }'''),
}
for first, pc, tag in (
        ('005A6BE4', '005A6BF4', 80), ('005A6BFF', '005A6C0F', 73),
        ('005A6C1D', '005A6C2D', 71), ('005A6C45', '005A6C55', 77),
        ('005A6C6D', '005A6C7D', 75), ('005A6C9B', '005A6CAB', 79),
        ('005A6CC9', '005A6CD9', 80), ('005A6CF1', '005A6D01', 73)):
    _PROBE[first] = pc, f'eax = fo2_display_format({tag}, ebp, 2);'

_MODES = {
    '005AEB17': ('005AEB28', 'eax = fo2_display_format(ebp, 3, 0);'),
    '005B06A7': ('005B06B9', '''PUSH32(esp, ebp);
    ebp = MEM32(esp + 0x24);
    edx = MEM32(ebp + 0x70);
    eax = fo2_display_mode_count();'''),
    '005B06E3': ('005B06F7', '''{
        const uint32_t index = ecx;
        esi = esp + 0x1C;
        ecx = MEM32(esp + 0x34);
        eax = fo2_display_mode(index, ecx, esi);
    }'''),
    '005B0776': ('005B0785', 'eax = fo2_display_presentation();'),
    '005B0954': ('005B0969', 'eax = fo2_display_format(0x31545844u, 3, 0);'),
    '005B0970': ('005B0985', 'eax = fo2_display_format(0x33545844u, 3, 0);'),
    '005B098C': ('005B09A1', 'eax = fo2_display_format(0x35545844u, 3, 0);'),
    '005B09D5': ('005B09E6', 'eax = fo2_display_samples(esi);'),
    '005B0A85': ('005B0A97', '''edx = MEM32(ebp + 0x70);
    eax = fo2_display_caps(edx, 1, ebp + 0x74);'''),
    '005B0AD8': ('005B0AEE', '''edx = MEM32(ebp + 0x70);
    MEM32(ebp + 0x50) = eax;
    eax = fo2_display_identity(esp + 0x34);'''),
}
for first, pc, kind, usage in (
        ('005AEB3D', '005AEB54', 4, 0), ('005AEB69', '005AEB80', 5, 0),
        ('005AEB95', '005AEBAC', 1, 1), ('005AEBC1', '005AEBD8', 3, 1),
        ('005AEBED', '005AEC04', 5, 1)):
    _MODES[first] = pc, f'''eax = fo2_display_format(ecx, {kind}, {usage});
    ecx = MEM32(0x8DA418);'''

_UNITS = {'recomp_0023.c': _PROBE, 'recomp_0024.c': _MODES}
# Hash only the original instruction windows. An unrecognized lift must fail
# before removing a push, a stack-relative load or a side effect.
_ORIGINAL = {
    'recomp_0023.c': 'f790fd17ef4cf94884edf5a7d380b5d53dd7c3d188d21f45a4df92021cb58b23',
    'recomp_0024.c': '065200596d2c053b9c49bf2acb8a7fa4ca7cb03e77549e1b0da8e3af3606b349',
}
_PC = re.compile(r'/\* 0x([0-9A-F]{8}):')


def display_calls(source, unit):
    # Upgrade probes emitted before host session ownership.
    if unit == 'recomp_0023.c':
        source = source.replace('    MEM32(0x8DA784) = ebx; /* 0x005A5881: publish probe */\n', '')
    sites = _UNITS[unit]
    lines = source.splitlines(keepends=True)
    windows = []
    counts = {}
    for i, line in enumerate(lines):
        if '/* 0x005' not in line:
            continue
        match = _PC.search(line)
        if not match or match[1] not in sites:
            continue
        start = match[1]
        pc, body = sites[start]
        end = next((j+1 for j in range(i, min(i+20, len(lines))) if f'/* 0x{pc}:' in lines[j]), None)
        if not end:
            raise ValueError(f'Missing display query {pc}')
        old = ''.join(lines[i:end])
        new = f'    /* 0x{start}: native display */\n    {body} /* 0x{pc}: display */\n    RECOMP_FLAGS_OUT();\n'
        if old != new.removesuffix('    RECOMP_FLAGS_OUT();\n'):
            windows.append((i, end, new, old))
        elif lines[end:end+1] != ['    RECOMP_FLAGS_OUT();\n']:
            raise ValueError(f'Changed display flags at {pc}')
        counts[pc] = counts.get(pc, 0) + 1
    for pc, _ in sites.values():
        if counts.get(pc) != (11 if pc in ('005B06F7', '005B0785') else 1):
            raise ValueError(f'Unexpected display query count at {pc}')
    if not windows:
        return source
    digest = hashlib.sha256(''.join(w[3] for w in windows).encode()).hexdigest()
    if digest != _ORIGINAL[unit]:
        raise ValueError(f'Changed display queries in {unit}')
    for i, end, new, _ in reversed(windows):
        lines[i:end] = [new]
    return ''.join(lines)
