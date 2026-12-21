"""Lift the screenshot and standalone surface branches of the player."""
import hashlib

# Keep window metrics and the caller's crop math. At B02D the two extra
# saved registers move the filename from esp+58h to esp+60h.
_RANGES = {
    'recomp_0023.c': [
        ('L_005AAF30:', 'L_005AAF98:', '''    esp -= 0x50u;
    PUSH32(esp, esi);
    esi = ecx;'''),
        ('    ecx = esp + 0x10; /* 0x005AB029: lea ecx, [esp + 0x10] */', 'L_005AB083:', '''    MEM32(esp + 0x10) = esi + edi;
    MEM32(esp + 0x18) = edx;
    MEM32(esp + 0x1C) = eax - ebx;
    eax = fo2_save_frame(MEM32(esp + 0x60), esp + 0x10);
    edi = POP32_VAL(esp);
    ebx = POP32_VAL(esp);
    goto L_005AB083;

L_005AB064:
    eax = fo2_save_frame(MEM32(esp + 0x58), 0);'''),
    ],
    'recomp_0024.c': [
        ('L_005AEA24:', 'L_005AEA3C:',
         '    eax = fo2_map_surface(MEM32(ecx+0x50),esp,MEM32(esp+24),MEM32(esp+28));'),
        ('L_005AEA90:', 'L_005AEA99:',
         '    eax = fo2_unmap_surface(MEM32(ecx+0x50));'),
    ],
}
_DIGEST = {'recomp_0023.c': 'd915cfdb9b5ee996a3d7ff83cbff679c685e77f42227c37d6554d612447f6a5e', 'recomp_0024.c': 'a4e6751ce2d5324b532e0e60915e5b249528f44065b6a77acb7ff525b70f20d7'}


def readback_calls(source, unit):
    digest = hashlib.sha256()
    cached = ('fo2_save_frame(' if unit == 'recomp_0023.c' else 'fo2_map_surface(') in source
    for head, end, body in _RANGES[unit]:
        if source.count(head) != 1 or source.count(end) != 1:
            raise ValueError('Missing or repeated readback range ' + end)
        start = source.index(head) + len(head)
        stop = source.index(end, start)
        native = '\n' + body + '\n\n'
        if cached and source[start:stop] != native:
            raise ValueError('Changed native readback before ' + end)
        digest.update(source[start:stop].encode())
        source = source[:start] + native + source[stop:]
    if not cached and digest.hexdigest() != _DIGEST[unit]:
        raise ValueError('Changed readback ' + digest.hexdigest())
    return source
