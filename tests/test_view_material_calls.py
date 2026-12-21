from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import view_material_calls as vm


class ViewMaterialCallsTest(unittest.TestCase):
    def test_viewport_arguments_and_saved_register(self):
        # esp is just below the caller's return address and five arguments.
        program = r'''
#include <stdint.h>
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[0x8DA300/4], calls;
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
void fo2_set_viewport(uint32_t x,uint32_t y,uint32_t width,uint32_t height) {
    ++calls;
    assert(x==11 && y==22 && width==333 && height==444);
    assert(MEM32(0x8DA2CC)==x && MEM32(0x8DA2D0)==y);
    assert(MEM32(0x8DA2D4)==width && MEM32(0x8DA2D8)==height);
}
int main(void) {
    uint32_t eax,ecx,edx,esi=77,esp=512;
    MEM32(esp+4)=11; MEM32(esp+8)=22; MEM32(esp+12)=333;
    MEM32(esp+16)=444; MEM32(esp+20)=555;
    esp-=0x18;
''' + vm._VIEW + r'''
    assert(calls==1 && eax==0 && esp==512-0x1C);
    assert(MEM32(esp)==77 && MEM32(512+20)==555);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'view'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=program, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_repeated_refresh_rejects_drift(self):
        source = '\n'.join(body + end for _, end, _, body in vm._RANGES)
        self.assertEqual(vm.view_material_calls(source), source)
        for changed in (source.replace('0x2C', '0x30'), source.replace('0x8DA2CC', '0x8DA2D0'),
                        source.replace(vm._MATERIAL, ''), source + vm._VIEW, source + vm._MATERIAL):
            with self.assertRaises(ValueError):
                vm.view_material_calls(changed)

    def test_production_unit(self):
        path = ROOT / 'work/production/obj/models/recomp_0023_models.c'
        if not path.exists():
            self.skipTest('requires production lift')
        source = path.read_text()
        self.assertEqual(vm.view_material_calls(source), source)
        self.assertNotRegex(source, r'FO2_DEVICE_\w+\((?:\w+, )?(?:47|49), 2\b')
        self.assertIn('esp += 24; RECOMP_RETURN(); /* 0x005A5772:', source)
