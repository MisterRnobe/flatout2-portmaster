"""Replace the Zoom player's single-pass FX calls in the Apple compilation unit."""
import hashlib


# Publish the guest stack for synchronous device callbacks. No guest call
# frame is pushed. The surrounding function keeps its original epilogue.
_CAPTURE = """    {
        extern void fo2_capture_material(uint32_t);
        RECOMP_REGS_OUT();
        fo2_capture_material(ebx);
        MEM32(esp + 0xC) = 1;
    }
"""
_TEXTURES = """    {
        extern void fo2_material_textures(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
        RECOMP_REGS_OUT();
        fo2_material_textures(MEM32(ebx + 0x54),MEM32(esp + 0x14),
                              MEM32(esp + 0x18),MEM32(esp + 0x1C),edi);
    }
"""
_BIND = """    {
        extern void fo2_bind_material(uint32_t,uint32_t);
        edi = MEM32(esp + 0xC);
        RECOMP_REGS_OUT();
        fo2_bind_material(MEM32(esi + 0x54),edi);
        eax = 0;
    }
"""
_RESTORE = """    {
        extern void fo2_restore_material(uint32_t);
        MEM32(esi + 0x8C) = 0xFFFFFFFFu;
        RECOMP_REGS_OUT();
        fo2_restore_material(MEM32(esi + 0x54));
        eax = 0;
    }
"""

# End addresses are exclusive. Check the entire region, including pushes,
# branches, spill slots and register choices. Device calls share FX offsets.
_RANGES = (
    ('005ACEDB','005ACEF3','d15d75300e65670567cfdeea7b0b6bd23011299560713bd78d2d508791d8376a',_CAPTURE),
    ('005B1062','005B107A','d1c562c8a5a75cdb54fea8ad1c5bd003902980fd5caea670e8fbf01d5859de91',_CAPTURE),
    ('005B1628','005B1640','4f058e3db96b45e7bfc07fa7ef4f693da9aa7dd2d604dc78142dff3351a26f2f',_CAPTURE),
    ('005AD305','005AD381','0699c0dff9f44f32547ac3727b2d2d265839d28e0282f0632f12c9289885a28b',_TEXTURES),
    ('005B109A','005B10BE','dcfc0f93127eefa5c247ad6839a62aad3647db56cf89d6d27a1619ebc90ee0b9',_RESTORE),
    ('005B165B','005B167A','944f4023b8aadb765c2ee91836f8e4f231d97f4a22dfcc076c6660ca064b29d9',_BIND),
)


# The prepared pack has a single pass, four texture bits and no guest
# diagnostics object. Keep source cleanup and the engine's layout lookup.
_LOAD = """    RECOMP_REGS_OUT();
    eax = fo2_load_material(ebx,edi);
    MEM32(esp + 0x10) = eax;
    if (eax) goto L_005AC4F6;
"""
_FREE_SOURCE = """    PUSH32(esp, ebx);
    RECOMP_CALL(sub_006023ED);
    RECOMP_FLAGS_IN();
    if (!MEM32(esp + 0x14)) {
        esp += 4;
        goto L_005AC683;
    }
"""
_FAILED = """    RECOMP_REGS_OUT();
    fo2_release_material(MEM32(esp + 0x10));
    ebx = edi = 0;
    ecx = MEM32(esp + 0x34);
    if (ecx) goto L_005AC70D;
    goto L_005AC728;
"""
_WRAPPER = """    MEM32(esi + 8) = MEM32(esp + 0x24);
    MEM32(esi + 0x54) = edi;
    MEM32(esi + 0x8C) = 0xFFFFFFFFu;
    MEM32(esi + 0x84) = MEM32(esi + 0x88) = 0;
    MEM32(esp + 0xC) = fo2_describe_material(edi,esi);
"""
# Include the separate 005AC4F6 suffix as well as the three full copies.
_LOADER = (
    ('    edx = MEM32(0x8DA788); /* 0x005AC47C:', 'L_005AC4E8:', 3, _LOAD),
    ('L_005AC4F6:', '    esi = MEM32(esp + 0x160); /* 0x005AC50A:', 4, 'L_005AC4F6:\n'+_FREE_SOURCE),
    ('L_005AC683:', 'L_005AC685:', 4, 'L_005AC683:\n'+_FAILED),
    ('L_005ACAF9:', 'L_005ACB04:', 1, 'L_005ACAF9:\n    fo2_suspend_material(ecx);\n    eax = 0;\n'),
    ('L_005ACB49:', 'L_005ACB54:', 1, 'L_005ACB49:\n    eax = 0; /* lazy rebind on capture */\n'),
    ('    eax = MEM32(esp + 0x24); /* 0x005ACC2C:', '    /* cmp MEM32(esp + 0xC), ebx */ /* 0x005ACD39:', 1, _WRAPPER),
    ('L_005ACE14:', 'L_005ACE1A:', 1, 'L_005ACE14:\n    RECOMP_REGS_OUT();\n    fo2_release_material(eax);\n    eax = 0;\n'),
    ('L_005AD381:', 'L_005AD400:', 1, ''),  # FMT1 rejects parameter bits 4 through 6.
)
_LOADER_DIGEST = 'dda6281dad9412778ed8a14be1fa3a66b7b70dff6348672c7460657cfff3f02b'


def direct_loader(source):
    digest = hashlib.sha256()
    edits = []
    for head, end, copies, body in _LOADER:
        if source.count(head) != copies:
            raise ValueError('Unexpected material loader count for ' + head)
        cursor = 0
        for _ in range(copies):
            start = source.index(head, cursor)
            cursor = source.index(end, start)
            digest.update(source[start:cursor].encode())
            edits.append((start, cursor, body))
    if digest.hexdigest() != _LOADER_DIGEST:
        raise ValueError('Changed material loader ' + digest.hexdigest())
    for start, stop, body in sorted(edits, reverse=True):
        source = source[:start] + body + source[stop:]
    return source


def direct_material_calls(source):
    def line(address):
        marker = f'/* 0x{address}:'
        if source.count(marker) != 1:
            raise ValueError(f'Expected one material instruction at {address}')
        return source.rindex('\n', 0, source.index(marker)) + 1

    for start, end, digest, body in _RANGES:
        first = line(start)
        last = source.index('L_005AD381:') if end == '005AD381' else line(end)
        if hashlib.sha256(source[first:last].encode()).hexdigest() != digest:
            raise ValueError(f'Changed material instructions at {start}')
        source = source[:first] + body + source[last:]
    return direct_loader(source)


if __name__ == '__main__':
    import sys
    from pathlib import Path
    source, output = map(Path, sys.argv[1:])
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(direct_material_calls(source.read_text()))
