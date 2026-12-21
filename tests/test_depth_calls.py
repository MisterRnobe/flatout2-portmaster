"""Depth preference, wrapper fields and direct receiver inventory."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import depth_calls as lift
from fo2_abi_inventory import direct_virtuals


class DepthCallsTest(unittest.TestCase):
    def test_repeat_and_drift(self):
        source = lift._HEAD + lift._BODY + lift._END
        self.assertEqual(lift.depth_calls(source), source)
        for token in ('0x50', '0x54', '0x12', '005ADC71'):
            with self.assertRaises(ValueError):
                lift.depth_calls(source.replace(token, 'changed'))

    def test_direct_receivers(self):
        lines = """    eax = MEM32(0x8DA784);
    ecx = MEM32(eax);
    PUSH32(esp, 2);
    PUSH32(esp, eax); /* 0x005ADCAB: push eax */
    RECOMP_ICALL(FO2_SLOT(ecx,0x28)); /* 0x005ADCAC: call dword ptr [ecx + 0x28] */""".splitlines()
        self.assertEqual(list(direct_virtuals('game', lines, {})),
                         [('game', 5, '0x005ADCAC', '8da784', 10)])
        self.assertFalse(list(direct_virtuals('game', lines, {('game', 0x5ADCAC, 'HOOK'): None})))
        for reg in ('eax', 'ecx'):
            self.assertFalse(list(direct_virtuals('game', lines[:2] + [reg + ' = 0;'] + lines[2:], {})))

    def test_wrapper_and_fallback_order(self):
        code = r'''
#include <cassert>
#include "frame_submission.h"
#include "depth_choice.h"
static uint32_t mem[128], expected;
#define MEM32(p) mem[(p)/4]
#define RECOMP_FLAGS_IN()
uint32_t fo2_create_depth(uint32_t key,uint32_t format,uint32_t w,uint32_t h,uint32_t wide) {
    assert(key==0x90 && format==0x94 && w==320 && h==180 && wide==expected);
    return 17;
}
int main() {
    uint32_t esi=0x40, eax=0;
    MEM32(esi+0x38)=320; MEM32(esi+0x3C)=180;
    for (unsigned edi=0; edi<=20; ++edi) {
        expected=(edi==6 || edi==18);
        @body
        assert(eax==17);
    }
    const unsigned tags[]={80,73,71,77,75,79};
    for (unsigned start=0; start<=2; start+=2)
        for (unsigned accept=start; accept<=6; ++accept) {
            unsigned next=start;
            auto tag=fo2guest::chooseDepthTag(start!=0,[&](unsigned t) {
                assert(next<6 && t==tags[next]);
                return next++==accept;
            });
            assert(tag==(accept==6 ? 0 : tags[accept]));
            assert(next==(accept==6 ? 6 : accept+1));
        }
}
'''
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'depth'
            subprocess.run(['c++', '-std=c++17', '-I', ROOT / 'runtime/guest', '-x', 'c++', '-', '-o', exe],
                           input=code.replace('@body', lift._BODY), text=True, check=True)
            subprocess.run([exe], check=True)
