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
    return source


if __name__ == '__main__':
    import sys
    from pathlib import Path
    source, output = map(Path, sys.argv[1:])
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(direct_material_calls(source.read_text()))
