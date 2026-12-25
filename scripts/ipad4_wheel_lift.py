"""Generate private iPad collision units and the ARM benchmark variants."""
import hashlib
from pathlib import Path
import sys


def terrain_call(unit, player=False):
    marker = '    RECOMP_CALL(sub_00562DA0); /* 0x005638F5: call 0x562da0 */'
    if unit.count(marker) != 1:
        raise ValueError('Terrain test call moved')
    if player:
        return unit.replace(marker, """    {
        int ok = fo2WheelMode ? fo2TerrainTriangle((float*)ADDR(ecx),(float*)ADDR(edx),
            (float*)ADDR(esi),(float*)ADDR(edi),(float*)ADDR(MEM32(esp))) : -1;
        if (ok>=0 && fo2WheelMode==2) eax=(uint32_t)ok;
        else {
            RECOMP_CALL(sub_00562DA0);
            if (ok>=0) fo2WheelAudit(WheelTerrain,ok!=(uint8_t)eax);
        }
    }""")
    return unit.replace(marker, """    {
        int ok = terrainNative ? fo2TerrainTriangle((float*)ADDR(ecx),(float*)ADDR(edx),
            (float*)ADDR(esi),(float*)ADDR(edi),(float*)ADDR(MEM32(esp))) : -1;
        if (ok<0) { RECOMP_CALL(sub_00562DA0); }
        else eax=(uint32_t)ok;
    }""")


def wheel_calls(unit, name, player=False):
    """Never share planes across vehicles."""
    if name == '42BCC0':
        anchor = '    RECOMP_CALL(sub_005639E0);'
        if unit.count(anchor)!=1:
            raise ValueError('Sweep site moved')
        unit = unit.replace('L_0042BCC0:', '''    Fo2WheelCache wheelCache;
    wheelCache.valid=0;
L_0042BCC0:''')
        if player:
            return unit.replace(anchor, """    if (fo2WheelMode) {
#define FO2_SWEEP_CALL() fo2WheelSweep(&wheelCache)
        RECOMP_CALL_LW(0, FO2_SWEEP_CALL);
#undef FO2_SWEEP_CALL
    } else { RECOMP_CALL(sub_005639E0); }""")
        return unit.replace(anchor, '''    PUSH32(esp,0);
    sub_005639E0(wheelPlanes ? &wheelCache : NULL);''')
    if name != '5639E0':
        return unit
    unit = unit.replace('sub_005639E0(void)', 'sub_005639E0(Fo2WheelCache* cache)')
    marker = '    RECOMP_CALL(sub_005298B0);'
    if unit.count(marker)!=3:
        raise ValueError('Edge sites moved')
    edge = """    if (wheelEdgeNative) {
        eax=fo2WheelEdge((float*)ADDR(ecx),(float*)ADDR(edx),*(float*)ADDR(esp),
                         (float*)ADDR(edi),(float*)ADDR(esi));
    } else { RECOMP_CALL(sub_005298B0); }"""
    face = """    if (wheelFaceNative) {
        eax=fo2WheelFace((float*)ADDR(eax),(float*)ADDR(esi),
                         (float*)ADDR(edx),(float*)ADDR(ecx),&g_backedges);
    } else { RECOMP_CALL(sub_005291D0); }"""
    if player:
        unit = unit.replace('sub_005639E0(Fo2WheelCache* cache)', 'fo2WheelSweep(Fo2WheelCache* cache)')
        edge = edge.replace('wheelEdgeNative','fo2WheelMode==2').replace(
            'else { RECOMP_CALL(sub_005298B0); }', """else {
        float* best=(float*)ADDR(edi);
        float* out=(float*)ADDR(esi);
        float limit=*best, hit[3];
        int ok=fo2WheelEdge((float*)ADDR(ecx),(float*)ADDR(edx),*(float*)ADDR(esp),&limit,hit);
        RECOMP_CALL(sub_005298B0);
        fo2WheelAudit(WheelEdge,ok!=(uint8_t)eax || memcmp(best,&limit,4) ||
                      (ok && memcmp(out,hit,12)));
    }""")
        face = """    if (fo2WheelLiftFace || (recomp_yield_hook && g_backedges>=RECOMP_YIELD_EVERY-1u)) {
        RECOMP_CALL(sub_005291D0);
    } else {
        unsigned edges=0;
        int ok=fo2WheelFace((float*)ADDR(eax),(float*)ADDR(esi),
                            (float*)ADDR(edx),(float*)ADDR(ecx),&edges);
        if (fo2WheelMode==2) { eax=ok; g_backedges+=edges; }
        else {
            unsigned start=g_backedges;
            RECOMP_CALL(sub_005291D0);
            fo2WheelFaceAudit(ok,(uint8_t)eax,edges,g_backedges-start);
        }
    }"""
    unit = unit.replace(marker,edge)
    marker = '    RECOMP_CALL(sub_005291D0); /* 0x00563D14: call 0x5291d0 */'
    if unit.count(marker)!=1:
        raise ValueError('Wheel face call moved')
    unit = unit.replace(marker,face)

    def before(pc, text):
        nonlocal unit
        lines = [line for line in unit.splitlines() if '/* 0x0056'+pc+':' in line]
        if len(lines)!=1:
            raise ValueError('Unexpected wheel instruction '+pc)
        unit = unit.replace(lines[0],text+'\n'+lines[0])
    before('3AA5', '''    unsigned wheelCount=ecx;
    Fo2WheelPlane* slot=NULL;
    uint64_t bit=0;''')
    before('3B43', '''    if (cache && wheelCount<=64) {
        unsigned index=wheelCount-MEM32(esp+0x6C);
        bit=UINT64_C(1)<<index;
        slot=&cache->planes[index];
        if (cache->valid & bit) {
            const float* d=(const float*)ADDR(edi+12);
            float dot=(slot->raw[1]*d[1]+slot->raw[2]*d[2])+slot->raw[0]*d[0];
            if (dot>=0) goto L_00563F37;
            memcpy(ADDR(esp+0x14),slot->unit,12);
            fp_push(dot);
            fp_push(slot->inverse);
            fp_push(slot->plane);
            goto wheelPlaneReady;
        }
    }''')
    if player:
        unit = unit.replace('if (cache->valid & bit)', 'if (fo2WheelMode==2 && (cache->valid & bit))')
        before('3AA5', '    int rawMismatch;')
        before('3BB4', """    rawMismatch=slot && (cache->valid & bit) &&
        memcmp(slot->raw,ADDR(esp+0x14),12);""")
        before('3C4A', """    if (fo2WheelMode==1 && slot && (cache->valid & bit))
        fo2WheelAudit(WheelPlane,rawMismatch || memcmp(slot->unit,ADDR(esp+0x14),12) ||
            memcmp(&slot->inverse,&_st[1],4) || memcmp(&slot->plane,&_st[0],4));""")
    before('3BB4', '''    if (slot) memcpy(slot->raw,ADDR(esp+0x14),12);''')
    before('3C4A', '''    if (slot) {
        memcpy(slot->unit,ADDR(esp+0x14),12);
        slot->inverse=_st[1];
        slot->plane=_st[0];
        cache->valid|=bit;
    }
wheelPlaneReady:;''')
    return unit


DIGESTS = {
    '42BCC0': 'd808e01a35a49e557eb57be05e89cf254385f5726e201ddc6c27ad4b7532b83e',
    '5630D0': 'bc8a1ca1bdaa05447be5e9bfd7b1594655ab081ee11bac70d01e7491476a9e7a',
    '5639E0': '3c7e91a80162ebba56dc7ce03a16613669d80cb809914d3999a4322121e27ed1',
}


def adapt(path):
    code = path.read_text()
    names = {'recomp_0001.c':['42BCC0'], 'recomp_0021.c':['5630D0','5639E0']}[path.name]
    for name in names:
        start = code.index(f'void sub_00{name}(void) {{')
        end = code.index('\n}',start)+2
        unit = code[start:end]
        if hashlib.sha256(unit.encode()).hexdigest()!=DIGESTS[name]:
            raise ValueError('Review changed wheel lift '+name)
        body = terrain_call(unit,True) if name=='5630D0' else wheel_calls(unit,name,True)
        if name=='5639E0':
            # Preserve the original ABI for all other callers.
            body = unit+'\n\nint fo2WheelMode=0,fo2WheelLiftFace=0;\n'+body
        code = code[:start]+body+code[end:]
    return code


if __name__ == '__main__':
    Path(sys.argv[2]).write_text(adapt(Path(sys.argv[1])))
