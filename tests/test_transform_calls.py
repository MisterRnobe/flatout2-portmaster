from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import transform_calls as tc


class TransformCallsTest(unittest.TestCase):
    def test_stack_destinations_and_matrix_order(self):
        program = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[0x8E6000/4], calls;
#define MEM32(p) mem[(p)/4]
#define ADDR(p) (&MEM32(p))
void fo2_set_transform(Fo2TransformSlot slot, const void* src) {
    const Fo2TransformSlot order[] = {FO2_MATRIX_WORLD,FO2_MATRIX_VIEW,
        FO2_MATRIX_TEXTURE0,FO2_MATRIX_TEXTURE1,FO2_MATRIX_PROJECTION,
        FO2_MATRIX_PROJECTION,FO2_MATRIX_PROJECTION};
    assert(calls<7 && order[calls]==slot);
    assert(src==ADDR(calls<4 ? 0x8E5E80 : calls==5 ? 512 : 0x8E5F40));
    if (calls==6) assert(MEM32(0x8E5DF4)==1);
    ++calls;
}
int main(void) {
    uint32_t esp=512, esi=1024, eax=123, edx=456, ecx=0;
    MEM32(esp+0x20)=999;
''' + tc._INITIAL + r'''
    assert(esp==512 && eax==0 && MEM32(esp+0x20)==999);
    assert(MEM32(esp+0x1C)==123 && MEM32(esi+12)==123 && MEM32(esi+16)==456);
''' + tc._PROJECTION + tc._OVERLAY + tc._RESTORE + r'''
    assert(calls==7 && esp==512 && eax==0);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'matrix'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=program, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_production_sites_and_drift(self):
        path = ROOT / 'work/production/obj/models/recomp_0023_models.c'
        if not path.exists():
            self.skipTest('requires production lift')
        s = path.read_text()
        self.assertEqual(tc.transform_calls(s), s)
        self.assertEqual(s.count(tc._PROJECTION), 2)
        for pc in ('005964ED', '0059964C'):
            self.assertIn(f'RECOMP_ICALL_LW(0, MEM32(ebx + 0xB0u)); /* 0x{pc}: call dword ptr [ebx + 0xb0] */\n'
                          '    RECOMP_FLAGS_IN();', s)
        for changed in (s.replace(tc._PROJECTION, '', 1),
                        s.replace('FO2_MATRIX_TEXTURE0', 'FO2_MATRIX_TEXTURE1'),
                        s.replace(tc._OVERLAY, tc._OVERLAY.replace('ecx = esp;', 'ecx = esp + 4;'))):
            with self.assertRaises(ValueError):
                tc.transform_calls(changed)
