"""Replace the format probes and depth storage factory as one operation."""
import hashlib

_HEAD = '    MEM32(esi + 0x8) = ebx; /* 0x005ADC71: mov dword ptr [esi + 8], ebx */\n'
_END = '    /* cmp eax, ebp */ /* 0x005ADDA0:'
_BODY = '''    eax = fo2_create_depth(esi+0x50,esi+0x54,MEM32(esi+0x38),MEM32(esi+0x3C),
                           edi==6 || edi==0x12);
    RECOMP_FLAGS_IN();
'''
_ORIGINAL = 'ca1619eba90752f38ee91bca5a63cf9c127618e983e3d2af14d90113bcc644cb'


def depth_calls(source):
    if source.count(_HEAD) != 1 or source.count(_END) != 1:
        raise ValueError('Missing or repeated depth factory')
    start = source.index(_HEAD) + len(_HEAD)
    stop = source.index(_END, start)
    old = source[start:stop]
    if old == _BODY:
        return source
    if hashlib.sha256(old.encode()).hexdigest() != _ORIGINAL:
        raise ValueError('Changed depth format probes or factory')
    return source[:start] + _BODY + source[stop:]
