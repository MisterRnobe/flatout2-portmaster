"""Check the generated geometry blocks without game data or a GPU."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import geometry_calls as lift


class GeometryCallsTest(unittest.TestCase):
    def test_repeat_and_drift(self):
        source = ''.join(lift._HEADS[k] + '    ' + body + '\n' + lift._END
                         for k, body in lift._BLOCKS.items())
        source += ''.join(f'    eax = fo2_geometry_ready(); /* geometry {pc} */\n' for pc in lift._READY)
        self.assertEqual(lift.geometry_calls(source), source)
        for token in ('0x8DA7C0', 'esp+12', '0x1A', '5ABF92', '005ABE26'):
            with self.assertRaises(ValueError):
                lift.geometry_calls(source.replace(token, 'changed', 1))

    def test_ring_offsets_and_draw_cache(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[0x8da800/4], calls, refs;
#define MEM32(p) mem[(p)/4]
#define MEM16(p) (*(uint16_t*)((char*)mem+(p)))
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
uint32_t fo2_map_geometry(uint32_t key,uint32_t offset,uint32_t bytes,uint32_t out,uint32_t flags) {
    assert(key==77 && offset==8 && bytes==32 && flags==0x2000);
    assert(out==(calls<2 ? 0x428 : 0x430));
    ++calls;
    return 0;
}
uint32_t fo2_submit_range(uint32_t index,uint32_t type,uint32_t first,uint32_t count,
                          uint32_t base,uint32_t minimum,uint32_t vertices) {
    assert(type==4 && count==3);
    if (calls==4) {
        assert(!index && first==11 && !base && !minimum && !vertices);
        assert(MEM32(0x8DA7AC)==77 && MEM32(0x8DA7B0)==32);
    } else if (calls==5) {
        assert(index && first==13 && base==11 && minimum==7 && vertices==9);
        assert(MEM32(0x8DA7C0)==88);
    } else assert(index && !first && base==13 && !minimum && vertices==9);
    ++calls;
    return 0;
}
uint32_t fo2_release_geometry(uint32_t handle) { assert(handle==77); return --refs; }
int main(void) {
    uint32_t esp=256,eax=77,esi=0x428,edi,ebx=32,ecx=77,edx=0x2000,ebp=9;
    MEM32(esp+8)=8; MEM32(esp+12)=32; MEM32(esp+16)=edx;
    @5B0CB1
    esi=0x400; eax=77; ecx=8;
    @5B0D1A
    assert(edi==0x428 && esp==252 && MEM32(esp)==9);
    esp+=4; eax=77; MEM32(esp+16)=8; MEM32(esp+24)=edx;
    @5B0F10
    assert(edi==0x430 && esp==256);
    eax=77;
    @5B0F8A
    assert(edi==0x430 && esp==252 && MEM32(esp)==9);
    esp+=4; edi=77;
    MEM32(esi+0x14)=4; MEM16(esi+0x1A)=3; MEM16(esi+0x20)=7; MEM16(esi+0x18)=9;
    MEM32(esp+12)=11; MEM32(esp+16)=13;
    @5AD560
    edi=88;
    @5AD623
    edx=3;
    @5AB6CC
    assert(esp==256 && edx==13 && calls==7);
    refs=2; eax=77;
    @5ABD09
    assert(eax==1 && MEM32(0x8DA7AC)==77);
    eax=77;
    @5B0E6F
    assert(!eax && !MEM32(0x8DA7AC) && MEM32(0x8DA7C0)==88);
}
'''
        for site, body in lift._BLOCKS.items():
            code = code.replace('@' + site, body)
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'geometry'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_reset_repeat_and_drift(self):
        source = lift._RESET_HEAD + lift._RESET_BODY + lift._RESET_END
        self.assertEqual(lift.geometry_unbind(source), source)
        for token in ('0x8DA7AC', '0x8DA7B0', '0x8DA7C0', '005A6317', '005A6282', '005A62DB'):
            with self.assertRaises(ValueError):
                lift.geometry_unbind(source.replace(token, 'changed', 1))

    def test_reset_cache_and_no_context(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[0x8da800/4], ready, calls;
#define MEM32(p) mem[(p)/4]
int fo2_unbind_geometry(void) {
    ++calls;
    assert(MEM32(0x8DA7AC)==11 && MEM32(0x8DA7B0)==24 && MEM32(0x8DA7C0)==22);
    return ready;
}
static void reset(void) {
    uint32_t eax=123, esi=456;
    @reset
    assert(ready && !MEM32(0x8DA7AC) && !MEM32(0x8DA7B0) && !MEM32(0x8DA7C0));
    assert(MEM32(0x8DA7B8)==33);
L_005A6317:
    assert(!eax && !esi);
}
int main(void) {
    MEM32(0x8DA7AC)=11; MEM32(0x8DA7B0)=24; MEM32(0x8DA7C0)=22; MEM32(0x8DA7B8)=33;
    reset();
    ready=1;
    reset();
    assert(calls==2 && !MEM32(0x8DA7AC) && !MEM32(0x8DA7B0) && !MEM32(0x8DA7C0));
}
'''
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'reset'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code.replace('@reset', lift._RESET_BODY), text=True, check=True)
            subprocess.run([exe], check=True)
