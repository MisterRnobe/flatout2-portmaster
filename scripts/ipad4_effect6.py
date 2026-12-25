"""Install the iPad-only six-vertex effect path, retaining the lifted reference."""
import hashlib


def adapt_effect6(source):
    entry = 'void sub_005A03A0(void) {'
    head, _, rest = source.partition(entry)
    body, next_entry, tail = rest.partition('void sub_005A0850')
    if not next_entry or hashlib.sha256(body.encode()).hexdigest() != '5a00d95bd12a1518d0475e1154575c3499adfe6166831f215e58e21e24dcd6ba':
        raise ValueError('Unexpected six-vertex effect routine')
    body = body.replace('L_005A03A0:', '''L_005A03A0:;
    Fo2Effect6 effect;
    const uint32_t effectDst=MEM32(esp+4);
    const uint16_t effectCW=_fpu_cw;
    uint64_t effectStart=0,effectMiddle=0;
    int effectOK=0;
    if (fo2Effect6Mode) {
        if (fo2Effect6Mode==1) effectStart=mach_absolute_time();
        effectOK=fo2BuildEffect6(&effect,esp+4,eax,effectCW);
        if (fo2Effect6Mode==1) effectMiddle=mach_absolute_time();
        else if (effectOK) {
            memcpy((void*)ADDR(effectDst),effect.vertices,sizeof effect.vertices);
            eax=effectDst+144;
            MEM32(esp+4)=eax;
            ecx=effect.blue;
            edx=effect.vertices[5].color;
            _flag_a=1; _flag_b=1; _flag_k=FK_DEC; _cf=eax<24;
            RECOMP_FLAGS_OUT(); esp+=4; RECOMP_RETURN();
        }
    }''')
    ret = '    RECOMP_FLAGS_OUT(); esp += 4; RECOMP_RETURN();'
    body = body.replace(ret, '''    if (fo2Effect6Mode==1)
        fo2Effect6Audit(&effect,effectOK,effectDst,
            effectOK && eax==effectDst+144 && MEM32(esp+4)==eax && ecx==effect.blue &&
            edx==effect.vertices[5].color && _fpu_cw==effectCW &&
            _flag_a==1 && _flag_b==1 && _flag_k==FK_DEC && _cf==(eax<24),
            effectStart,effectMiddle);
''' + ret)
    return head + '#include "ipad4_effect6_audit.h"\n' + entry + body + next_entry + tail
