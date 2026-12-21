"""Last state producers in the game lift. Offline D3DX keeps its own ABI."""
import hashlib
import re

# Ranges include the original calls and any interleaved guest stores.
# The digest covers complete ranges before editing, including the x87 code.
def _rows(pc, stage, first, count, data, scratch):
    return (f'    fo2_set_float_constants(FO2_CONSTANT_{stage}, {first}, {count}, '
            f'(const void*)ADDR({data})); /* reference 0x{pc} */\n'
            f'    {scratch} = eax = 0;\n')


def _declaration(reg, pc):
    return f'    fo2_set_declaration({reg}); /* declaration {pc} */\n    eax = 0;\n'


def _evict(block):
    # Managed pool eviction is a successful no-op for native storage.
    return ''.join(block[2:7] + block[8:-1]) + '    eax = 0;\n'


def _vector(block):
    stores = ''.join(line for line in block if 'PUSH32' not in line and
                     '0x8DA788' not in line and 'FO2_DEVICE' not in line)
    return stores + _rows('005ACED2', 'VERTEX', 22, 1, '0x008E58D0u', 'ecx')


_PALETTE = """    edx = MEM32(ebp + 0x8);
    fo2_validate_driver_bones(edx);
    fo2_set_float_constants(FO2_CONSTANT_VERTEX, 32, 1, (const void*)ADDR(esp + 0x30)); /* palette 005AB26C */
    fo2_set_float_constants(FO2_CONSTANT_VERTEX, 33, 4, (const void*)ADDR(esp + 0x40)); /* palette 005AB283 */
    edx *= 4u;
    if (edx) fo2_set_float_constants(FO2_CONSTANT_VERTEX, 37, edx, (const void*)ADDR(0x008E9D90u)); /* palette 005AB29F */
    eax = 0;
"""
_MIP = """    fo2_set_mip_target(eax, ecx == 4, ecx == 4 ? MEM32(esp + 0x18) : 0);
    MEM32(0x8DA790) = 0;
    esi = MEM32(esp + 0x14);
    if (esi) edi = MEM32(esi + 0x50);
"""
_RESTORE = """    PUSH32(esp, esi);
    esi = ecx;
    if (!fo2_restore_attachments()) goto L_005AAE1B;
"""

# Anchor, lines relative to anchor, length, replacement.
_EDITS = {
    'recomp_0010.c': [
        ('0x004CDA51:', 0, 8, '    edx = esp + 0x10;\n' +
         _rows('004CDA62', 'VERTEX', 80, 4, 'edx', 'ecx')),
    ],
    'recomp_0023.c': [
        ('0x005A5FB6:', 0, 1, '    eax = MEM32(esi);\n'),
        ('0x005A6061:', 0, 1, '    RECOMP_ICALL(MEM32(eax + 0x94u)); /* 0x005A6061: engine lighting */\n'),
        ('0x005A6236:', 0, 8, '    eax = 0; /* managed pool eviction */\n'),
        ('0x005A62D6:', 0, 1, ''),
        ('L_005A62E9:', 1, 8, _declaration('esi', '005A62ED')),
        ('0x005A6EA0:', 0, 12, lambda b: ''.join(b[1:5]) + '    edx = esp;\n' +
         _rows('005A6ED5', 'VERTEX', 0, 10, 'edx', 'ecx')),
        ('L_005AAD40:', 1, 18, '    fo2_save_attachments();\n'),
        ('L_005AADB0:', 1, 74, _RESTORE),
        ('L_005AAE60:', 11, 60, _MIP),
        ('0x005AAEC5:', 0, 9, '    fo2_set_depth_attachment(edi);\n    eax = 0;\n'),
        ('0x005AAED6:', 0, 9, '    fo2_set_depth_attachment(0);\n    eax = 0;\n'),
        ('L_005AAEF8:', 1, 24, lambda b: ''.join(b[:7])),
        ('0x005AB15C:', 0, 1, lambda b: b[0] + '    fo2_validate_driver_bones(eax);\n'),
        ('L_005AB25B:', 1, 33, _PALETTE),
    ],
    'recomp_0024.c': [
        ('0x005ACEA6:', 0, 12, _vector),
        ('0x005AD426:', 0, 9, _declaration('esi', '005AD42F')),
        ('0x005AD96C:', 0, 8, '    eax = 0; /* managed pool eviction */\n'),
        ('0x005ADC50:', 0, 16, _evict),
        ('0x005B1392:', 0, 12, _rows('005B13A3', 'PIXEL', 2, 1, '0x008E5D90u', 'ecx')),
        ('0x005B13A9:', 0, 12, _rows('005B13BA', 'VERTEX', 16, 7, '0x008E5870u', 'edx')),
        ('0x005B1423:', 0, 9, _declaration('edi', '005B142C')),
    ],
}

# A state block would take only its receiver. These sites instead dispatch
# game objects via ECX, effect methods with extra arguments or adapter setup.
# Keep the original argument pushes and method lookup in their original order.
_STACK = re.compile(r'^    FO2_STATE_STACK\((\w+), (\d+), \d+\); (/\* 0x(\w+):.*)$', re.M)
_ARGS = re.compile(r'^    if \(FO2_STATE_ARGS\([^\n]+\n        eax = 0;\n    } else {\n'
                   r'((?:        PUSH32[^\n]+\n)+        [^\n]+/\* 0x(\w+):[^\n]+\n)    }\n', re.M)
_OTHER = {
    'recomp_0023.c': '0058E236 0058E321 00591BAB 00592A45 00592CE2 005970E9 005978F7 0059798D 00597A02 005987A1 0059A82B 0059E5E0 005A76DE',
    'recomp_0024.c': '005AB633 005AB720 005AC417 005AC4AE 005AC4E3 005AC70F 005AD4D5 005AD51E 005AE0A4 005B0AEE',
}


def _ordinary(source, unit):
    allowed = set(_OTHER.get(unit, '').split())
    def stack(m):
        if m[4] not in allowed:
            raise ValueError('Unknown state receiver ' + m[4])
        return f'    RECOMP_ICALL(FO2_SLOT({m[1]},0x{int(m[2])*4:X})); {m[3]}'

    def args(m):
        if m[2] not in allowed:
            raise ValueError('Unknown state arguments ' + m[2])
        return ''.join(line[4:] for line in m[1].splitlines(True))

    result = _ARGS.sub(args, _STACK.sub(stack, source))
    if 'FO2_STATE_STACK(' in result or 'FO2_STATE_ARGS(' in result or re.search(r'FO2_DEVICE_(?!.*0x005B10B[58]:)', result):
        raise ValueError('Unclassified game state hook in ' + unit)
    return result


def state_calls(source, unit):
    if unit not in _EDITS:
        return source
    if '/* reference ' not in source:
        lines = source.splitlines(True)
        positions = {}
        for i, line in enumerate(lines):
            if match := re.search(r'^L_[A-F0-9]{8}:|0x[A-F0-9]{8}:', line):
                positions.setdefault(match[0], []).append(i)
        edits = []
        digest = hashlib.sha256()
        for anchor, offset, length, replacement in _EDITS[unit]:
            if len(positions.get(anchor, [])) != 1:
                raise ValueError('Missing or duplicate state anchor ' + anchor)
            i = positions[anchor][0] + offset
            block = lines[i:i+length]
            digest.update(''.join(block).encode())
            edits.append((i, length, replacement(block) if callable(replacement) else replacement))
        if digest.hexdigest() != _ORIGINAL[unit]:
            raise ValueError('Changed state call sequence in ' + unit)
        for i, length, replacement in reversed(edits):
            lines[i:i+length] = [replacement]
        source = ''.join(lines)
        source = source.replace('ecx=bank;', 'ecx=0;').replace('edx=descriptor;', 'edx=0;')
        source = source.replace('ecx=_flag_a ? descriptor :', 'ecx=_flag_a ? 0 :')
    # The reference regions have their own digests. Check the remaining
    # native ranges on cached lifts, before accepting a partial refresh.
    if unit == 'recomp_0023.c':
        required = (_PALETTE, _MIP, _RESTORE, _declaration('esi', '005A62ED'),
                    '    fo2_save_attachments();', '    fo2_set_depth_attachment(edi);',
                    '    fo2_set_depth_attachment(0);', '    fo2_validate_driver_bones(eax);',
                    '    RECOMP_ICALL(MEM32(eax + 0x94u)); /* 0x005A6061: engine lighting */')
    elif unit == 'recomp_0024.c':
        required = (_declaration('esi', '005AD42F'), _declaration('edi', '005B142C'))
    else:
        required = ()
    if any(source.count(text) != 1 for text in required):
        raise ValueError('Changed native state sequence in ' + unit)
    return _ordinary(source, unit)

_ORIGINAL = {
    'recomp_0010.c': '6969adf61bf7bcacf447eaa49f87e335d8009363ae11203b4fc5c02c0731a403',
    'recomp_0023.c': '3ea5d6f2f7e56346151f3f9e16d9d7c391e4b4823c7024354911a3948cc0c031',
    'recomp_0024.c': '11e016b1cf4ffe3615c83e649357a4a4cc36dbdf0bd8007110dbe77d58d1769c',
}

_REFERENCES = {
    'Stunt': ('extern uint32_t fo2_stunt_registers', '/* 0x004CDA68:',
        '72ee9a93317ff5cc8aea51024d657deaa05097d1eb5d9d7c0511692aa65dc467'),
    'transform': ('L_005A6D33:', 'L_005A6EDB:',
        '7d9ca5e197e726ee9592f5cebb5514f555112b631bc6861169836e26f71e027a'),
    'vector': ('extern uint32_t fo2_effect_registers', '/* 0x005ACED8:',
        'cf4a4cd5dc4f7cf71cbb7ebd40c621f3a852f028fedabaee1f56a932eaf88f6f'),
    'material': ('L_005B11AA:', '/* 0x005B13C0:',
        '77b7c556987fd4e9ddd818584efe09c253b5115d5d4b3b41b87c2a4946be101e'),
}


def cached_reference(source, key):
    if '/* reference ' not in source:
        return False
    begin, end, digest = _REFERENCES[key]
    if source.count(begin)!=1 or source.count(end)!=1 or hashlib.sha256(
            source[source.index(begin):source.index(end)].encode()).hexdigest()!=digest:
        raise ValueError('Changed native register reference: ' + key)
    return True
