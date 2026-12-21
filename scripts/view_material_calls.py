"""Remove the two verified stack payloads from the game lift."""
import hashlib

# Keep the enclosing stack frames, saved esi and original return cleanup.
_VIEW = """    edx = MEM32(esp + 0x24); /* 0x005A5713: mov edx, dword ptr [esp + 0x24] */
    eax = MEM32(esp + 0x1C); /* 0x005A5717: mov eax, dword ptr [esp + 0x1c] */
    ecx = MEM32(esp + 0x20); /* 0x005A571B: mov ecx, dword ptr [esp + 0x20] */
    PUSH32(esp, esi); /* 0x005A571F: push esi */
    esi = MEM32(esp + 0x2C); /* 0x005A5720: mov esi, dword ptr [esp + 0x2c] */
    MEM32(0x8DA2D4) = edx;
    MEM32(0x8DA2CC) = eax;
    MEM32(0x8DA2D0) = ecx;
    MEM32(0x8DA2D8) = esi;
    fo2_set_viewport(eax, ecx, edx, esi); /* viewport 005A5768 */
    eax = 0;
"""
_MATERIAL = """    fo2_reset_surface_material(); /* material 005A661A */
    eax = 0;
"""
_RANGES = (
    ('    edx = MEM32(esp + 0x24); /* 0x005A5713:', '    esi = POP32_VAL(esp); /* 0x005A576E:',
     '8cb60f184679a6ecb8e79f060aeae8b9bc51de91fe3adba69f9ade2ca5314b16', _VIEW),
    ('    eax = MEM32(0x8DA788); /* 0x005A6585:', '    fo2_set_raster(FO2_RASTER_LIGHTING, ebp); /* raster 005A662E */',
     'a9e442d58ceb5f16e0d0fe84d8a4299953f9689b83c2812d5d1af9d145be3411', _MATERIAL),
)


def view_material_calls(source):
    for start, end, digest, body in _RANGES:
        if source.count(end) != 1:
            raise ValueError(f'Unexpected payload boundary at {end}')
        if body + end in source:
            continue
        if source.count(start) != 1:
            raise ValueError(f'Missing payload at {start}')
        first, last = source.index(start), source.index(end)
        if hashlib.sha256(source[first:last].encode()).hexdigest() != digest:
            raise ValueError(f'Changed payload at {start}')
        source = source[:first] + body + source[last:]
    if source.count('fo2_set_viewport(') != 1 or source.count('fo2_reset_surface_material(') != 1:
        raise ValueError('Expected one viewport and one surface material submission')
    return source
