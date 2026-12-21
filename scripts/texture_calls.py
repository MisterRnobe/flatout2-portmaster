"""Lift the game image factories, mip consumers and matching release sites."""
import hashlib
import re

# Stack offsets are relative to the label, before any method arguments.
# Keep the enclosing engine object's stores and the original failure branches.
_PREFIX = {
    'D977': """    edi = esi + 0x50;
    eax = fo2_create_image(edi,ebp,ebx,MEM32(esp+0x14),1,
            MEM32(esp+0x18),MEM32(esi+0x54),MEM32(esp+0x1C));
""",
    'DAC0': """    PUSH32(esp, ebx);
    ebx = MEM32(esp + 0xC);
    PUSH32(esp, ebp);
    PUSH32(esp, edi);
    edi = MEM32(esp + 0x10);
    MEM32(esi + 0x40) = ebx;
    ebx = esi + 0x50;
    MEM32(esi + 0xC) = eax;
    eax = MEM32(eax * 4 + 0x69BFE8);
    MEM32(esi + 0x54) = eax;
    MEM32(esi + 0x58) = ecx;
    MEM32(esi + 0x38) = edi;
    MEM32(esi + 0x3C) = edi;
    MEM32(esi + 0x5C) = edx;
    MEM32(esi + 0x8) = 4;
    eax = fo2_create_image(ebx,edi,edi,MEM32(esp+0x14),6,edx,eax,ecx);
""",
    'D9A9': '    eax = fo2_image_levels(MEM32(edi));\n',
    'DB1C': '    eax = fo2_image_levels(MEM32(ebx));\n',
    'EAA0': """    eax = fo2_update_image(MEM32(MEM32(esp+4)+0x50),MEM32(ecx+0x50));
""",
    'EA84': """    eax = fo2_unmap_image(MEM32(ecx+0x50),0,MEM32(esp+8));
    RECOMP_FLAGS_OUT(); esp+=12; RECOMP_RETURN();
""",
    'EA6E': '    eax = fo2_unmap_image(MEM32(ecx+0x50),MEM32(esp+4),MEM32(esp+8));\n',
    'E9E1': '    eax = fo2_map_image(MEM32(ecx+0x50),MEM32(esp+12),MEM32(esp+16),esp,MEM32(esp+24),MEM32(esp+28));\n',
    'EA05': '    eax = fo2_map_image(MEM32(ecx+0x50),0,MEM32(esp+16),esp,MEM32(esp+24),MEM32(esp+28));\n',
}

# Both loaders keep the texture in a callee-saved register. The cube face
# is a separate argument, never part of the mip index.
for labels, reg, owner, level, output in (
    ('E140 E15C E1AE E1C9 E22B E240 E29E E2BF', 'esi', '0x90', '0x18', '0x54'),
    ('E6D0 E6ED E740 E75C E7EC E802 E847 E868', 'ebp', '0x8C', '0x14', '0x50'),
):
    for i, label in enumerate(labels.split()):
        face = 'MEM32(esp+0x28)' if i % 2 == 0 else '0'
        target = f'MEM32(MEM32(esp+{owner})+0x50)'
        if i < 2:
            _PREFIX[label] = (f'    {reg} = {target};\n'
                              f'    fo2_extent = fo2_image_extent({reg},MEM32(esp+{level}));\n'
                              '    eax = fo2_extent ? 0 : 0x8876086Cu;\n')
        elif i < 4:
            _PREFIX[label] = f'    eax = fo2_map_image({reg},{face},MEM32(esp+{level}),esp+{output},0,0);\n'
        elif i < 6:
            _PREFIX[label] = f'    eax = fo2_unmap_image({reg},{face},MEM32(esp+{level}));\n'
        else:
            _PREFIX[label] = f'    eax = fo2_select_upload({target},{face},MEM32(esp+{level}),esp+0x34,fo2_upload_local);\n'

for label, handle in zip('D84C D854 EC69 EC71 ED1C ED24'.split(), 'ecx ecx eax eax ecx ecx'.split()):
    _PREFIX[label] = f'    eax = fo2_release_image({handle});\n'

_PREFIX['DDDE'] = '    eax = fo2_select_upload(ecx,MEM32(esp+16),MEM32(esp+20),esp+8,fo2_upload_local);\n'
_PREFIX['DDFF'] = '    eax = fo2_select_upload(ecx,0,MEM32(esp+20),esp+8,fo2_upload_local);\n'
# Keep the palette comparison and rep movsd before this lookup.
_PREFIX['9B85'] = '    eax = fo2_select_upload(MEM32(ecx+0x50),0,0,esp+0x10,fo2_upload_local);\n'


_DECL = """#if defined(FO2_STATE_HOOKS) && defined(__APPLE__) && !defined(FO2_GRAPHICS_SITES)
    uint32_t fo2_upload_local[3] = {0};
    extern int fo2_locate_upload(uint32_t,uint32_t,uint32_t,uint32_t*);
    extern uint32_t fo2_upload_mip(uint32_t,const uint32_t*);
#endif
"""
_RELEASE = re.compile(r'    \{\n        const uint64_t ref_result = FO2_RESOURCE_REF\(eax, 1\);\n'
                      r'(?:[^\n]*\n){6}[^\n]*0x005A(?:9BF7|DE70|E31B|E8C4):[^\n]*\n        }\n    }\n')
_ORIGINAL = {
    'recomp_0023.c': '27d46023d8739dec8ab18537f0e708f4b845e6c4c797ade1993a52c107f9c476',
    'recomp_0024.c': '39ad7a91611e2275683e7d7ea572aadca18c4ecdc4ecc9e9903adfc14f11104b',
}
_COUNTS = {'recomp_0023.c': 1, 'recomp_0024.c': 53}


# Direct packed conversion currently lives in the Apple runtime. Other
# builds select a real surface and take the existing conversion import.
_CONVERT = '    if (fo2_upload_local[0]) { eax=fo2_upload_mip(esp,fo2_upload_local); esp+=40; }\n    else\n'
_RETIRE = '    if (fo2_upload_local[0]) { fo2_upload_local[0]=0; eax=0; }\n    else\n'


def _consumers(source, unit):
    count = _COUNTS[unit]
    guarded = '#if defined(__APPLE__)\n' + _CONVERT + '#endif\n'
    if source.count(_RETIRE + '    eax = fo2_release_image(eax);') != count:
        raise ValueError('Changed mip cleanup')
    # A zero texture selects the standalone destination from the stack.
    # The alternate function entry 005A9BE3 has no enclosing mip local.
    small = unit == 'recomp_0023.c'
    sites = {'005A9BEB': 1} if small else {'005ADE51': 1, '005AE306': 27, '005AE8AF': 25}
    if guarded not in source:
        source = source.replace(_CONVERT, guarded)
    for pc, copies in sites.items():
        call = 'RECOMP_CALL_LW(0, ' if small else 'RECOMP_CALL('
        tail = f'sub_005FFA86); /* 0x{pc}: call 0x5ffa86 */\n'
        native = f'    eax=fo2_upload_mip(esp,fo2_upload_local); esp+=40; /* upload {pc} */\n'
        source = source.replace(guarded + '    ' + call + tail, native)
        if source.count(native) != copies:
            raise ValueError('Changed mip conversion at ' + pc)
        if small:
            standalone = '    eax=fo2_upload_mip(esp,0); esp+=40; /* surface 005A9BEB */\n'
            source = source.replace('    RECOMP_CALL(' + tail, standalone)
            if source.count(standalone) != 1:
                raise ValueError('Changed standalone surface conversion')
    if 'sub_005FFA86' in source or _CONVERT in source:
        raise ValueError('Unconverted game surface call')
    return source


def texture_calls(source, unit):
    small = unit == 'recomp_0023.c'
    labels = [k for k in _PREFIX if (k == '9B85') == small]
    # Cached builds must contain all the same typed operations.
    heads = {k: 'L_005A' + k + ':\n' for k in labels}
    if small:
        heads['9B85'] = '    MEM32(esp + 0x10) = esi; /* 0x005A9BA0: mov dword ptr [esp + 0x10], esi */\n'
    if 'fo2_select_upload(' in source:
        for k, head in heads.items():
            n = source.count(head)
            if not n or source.count(head + _PREFIX[k]) != n:
                raise ValueError('Changed native image block ' + k)
        if source.count('fo2_select_upload(') != (1 if small else 106):
            raise ValueError('Missing mip upload')
        return _consumers(source, unit)

    digest = hashlib.sha256()
    def replace(match):
        digest.update(match[0].encode())
        key = '9B85' if small else match[1]
        return heads[key] + _PREFIX[key]

    pattern = r'^L_005A(' + '|'.join(labels) + r'):\n.*?(?=^    RECOMP_FLAGS_IN\(\);|^    RECOMP_FLAGS_OUT\(\);|^\nL_)'
    if small:
        pattern = re.escape(heads['9B85']) + r'.*?(?=^    RECOMP_FLAGS_IN\(\);)'
    source = re.sub(pattern, replace, source, flags=re.M | re.S)
    if source.count(_DECL) != _COUNTS[unit]:
        raise ValueError('Missing mip locals')
    source = source.replace(_DECL, '    uint32_t fo2_upload_local[3] = {0};\n')
    # Normalize the intermediate guards before rewriting both upload paths.
    guard = _DECL.splitlines(True)[0]
    for body in (_CONVERT, _RETIRE):
        old = guard + body + '#endif\n'
        if source.count(old) != _COUNTS[unit]:
            raise ValueError('Changed upload consumer')
        source = source.replace(old, body)

    def release(match):
        digest.update(match[0].encode())
        return '    eax = fo2_release_image(eax);\n'

    source, count = _RELEASE.subn(release, source)
    if count != (2 if small else 53) or digest.hexdigest() != _ORIGINAL[unit]:
        raise ValueError('Changed image lifetime in ' + unit)
    return _consumers(source, unit)
