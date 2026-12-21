"""Own vertex layouts independently of the adjacent effect interface."""
import hashlib

# Keep the layout metadata at +88h and the engine's cache writes. The
# producer compares retained storage, including after state block replay.
_RANGES = {
    'recomp_0023.c': [
        ('L_005A62DB:', 'L_005A62E9:', '    MEM32(0x8DA7C0) = esi;'),
    ],
    'recomp_0024.c': [
        ('    ecx = MEM32(eax + 0x668A88); /* 0x005ACDB2: mov ecx, dword ptr [eax + 0x668a88] */',
         'L_005ACDDB:', '''    MEM32(esi + 0x88) = ecx;
    MEM32(esi + 0x84) = fo2_create_declaration(MEM32(eax + 0x668A84));'''),
        ('L_005ACE07:', 'L_005ACE0D:', '''    if (!fo2_release_declaration(eax) && MEM32(0x8DA7B8) == eax) {
        MEM32(0x8DA7B8) = 0;
        MEM32(0x8DA7BC) = 0;
    }'''),
        ('L_005AD400:', 'L_005AD426:', '''    esi = MEM32(ebx + 0x84);
    MEM32(ebx + 0x5C) = MEM32(esp + 0x18);
    MEM32(ebx + 0x58) = MEM32(esp + 0x14);
    MEM32(ebx + 0x60) = MEM32(esp + 0x1C);
    MEM32(ebx + 0x64) = edi;'''),
        ('L_005B1410:', 'L_005B1423:', '''    PUSH32(esp, esi);
    esi = ecx;
    PUSH32(esp, edi);
    edi = MEM32(esi + 0x84);'''),
    ],
}
_DIGEST = {
    'recomp_0023.c': '854f6e47e8e4b92af813859ae73085dbbcf4d2d14c05e6ed21db5e0e84629a0c',
    'recomp_0024.c': 'c6a55a9b26232849f3c268512ccfeb4ba5ed2a5f040c95da4f1c22983a0bc4ee',
}


def declaration_calls(source, unit):
    digest = hashlib.sha256()
    edits = []
    for head, end, body in _RANGES[unit]:
        if source.count(head) != 1 or source.count(end) != 1:
            raise ValueError('Missing or repeated declaration range ' + end)
        start = source.index(head) + len(head)
        stop = source.index(end, start)
        native = '\n' + body + '\n\n'
        if source[start:stop] != native:
            digest.update(source[start:stop].encode())
            edits.append((start, stop, native))
    if edits and digest.hexdigest() != _DIGEST[unit]:
        raise ValueError('Changed declaration lifetime in ' + unit)
    for start, stop, native in reversed(edits):
        source = source[:start] + native + source[stop:]
    return source
