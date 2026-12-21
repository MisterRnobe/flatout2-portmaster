"""Exercise the lifted layout lifetime without game data or a GPU."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import declaration_calls as lift


class DeclarationCallsTest(unittest.TestCase):
    def test_repeat_and_drift(self):
        for unit, ranges in lift._RANGES.items():
            source = ''.join(f'{head}\n{body}\n\n{end}\n' for head, end, body in ranges)
            self.assertEqual(lift.declaration_calls(source, unit), source)
            for head, end, body in ranges:
                with self.assertRaises(ValueError):
                    lift.declaration_calls(source.replace(body, 'changed'), unit)

    def test_wrapper_fields_and_release(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[0x8da800/4],refs;
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
uint32_t fo2_create_declaration(uint32_t elements) {
    assert(elements==123);
    return 17;
}
uint32_t fo2_release_declaration(uint32_t key) {
    assert(key==17 && refs);
    return --refs;
}
static void release(uint32_t eax) {
    @release
}
int main(void) {
    uint32_t eax=24, ecx=40, esi=512, edi=77, ebx=esi, esp=1024;
    MEM32(esi+0x54)=91;
    MEM32(eax+0x668A84)=123;
    @create
    assert(MEM32(esi+0x84)==17 && MEM32(esi+0x88)==40);
    MEM32(0x8DA7B8)=17; MEM32(0x8DA7BC)=40;
    MEM32(esp+0x14)=1; MEM32(esp+0x18)=2; MEM32(esp+0x1C)=3;
    @material
    assert(esi==17 && MEM32(ebx+0x58)==1 && MEM32(ebx+0x5C)==2);
    assert(MEM32(ebx+0x60)==3 && MEM32(ebx+0x64)==77);
    ecx=ebx;
    @draw
    assert(edi==17 && esi==512 && MEM32(esp)==77 && MEM32(esp+4)==17);
    refs=2;
    release(17);
    assert(MEM32(0x8DA7B8)==17 && MEM32(0x8DA7BC)==40);
    release(17);
    assert(!MEM32(0x8DA7B8) && !MEM32(0x8DA7BC));
    refs=1;
    MEM32(0x8DA7B8)=19; MEM32(0x8DA7BC)=44;
    release(17);
    assert(MEM32(0x8DA7B8)==19 && MEM32(0x8DA7BC)==44 && MEM32(esi+0x54)==91);
}
'''
        for name, (_, _, body) in zip(('create', 'release', 'material', 'draw'), lift._RANGES['recomp_0024.c']):
            code = code.replace('@' + name, body)
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'declaration'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
