from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import state_calls as sc
from check_renderer_dependencies import check_dependencies
from fo2_abi_inventory import constant_calls


class StateCallsTest(unittest.TestCase):
    def test_driver_ranges(self):
        # Compile the exact lifted fragment with a recording endpoint. No
        # storage is consumed until the count has passed both bounds checks.
        program = r'''
#include "frame_submission.h"
#include <assert.h>
#include <setjmp.h>
static unsigned bones, calls;
static jmp_buf rejected;
#define MEM32(p) bones
#define ADDR(p) ((uintptr_t)(p))
void fo2_validate_driver_bones(uint32_t count) {
    if (count > (256u-37u)/4u) longjmp(rejected,1);
}
void fo2_set_float_constants(Fo2ConstantStage stage,uint32_t first,uint32_t rows,const void* src) {
    const unsigned start[]={32,33,37}, count[]={1,4,4*bones}, address[]={512+48,512+64,0x8e9d90};
    assert(calls<3 && stage==FO2_CONSTANT_VERTEX && first==start[calls]);
    assert(rows==count[calls] && rows && (uintptr_t)src==address[calls]);
    ++calls;
}
int main(void) {
    const unsigned sizes[]={0,1,2,54,55,0x40000000u,UINT32_MAX};
    for (unsigned i=0;i<sizeof sizes/sizeof *sizes;++i) {
        bones=sizes[i];
        uint32_t eax=123,edx=0,esp=512;
        calls=0;
        if (setjmp(rejected)) { assert(bones>54 && !calls); continue; }
''' + sc._PALETTE + r'''
        assert(bones<=54 && calls==(bones ? 3 : 2) && !eax && edx==4*bones && esp==512);
    }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'palette'
            subprocess.run(['cc', '-std=c11', '-I', ROOT/'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=program, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_receiver_classification(self):
        stack = '    FO2_STATE_STACK(ebp, 59, 3); /* 0x0059798D: call */\n'
        self.assertIn('RECOMP_ICALL(FO2_SLOT(ebp,0xEC))', sc._ordinary(stack, 'recomp_0023.c'))
        with self.assertRaises(ValueError):
            sc._ordinary(stack.replace('0059798D', '0059798E'), 'recomp_0023.c')

    def test_player_inputs(self):
        paths = [ROOT/'work/gen/recomp_0010.c', ROOT/'work/production/obj/models/recomp_0023_models.c',
                 ROOT/'work/macos/obj/recomp_0024_materials.c']
        if not all(p.exists() for p in paths):
            self.skipTest('requires production lift')
        rows = []
        for p in paths:
            source = p.read_text()
            self.assertNotRegex(source, r'FO2_(?:DEVICE_\w+|STATE_STACK|STATE_ARGS)\(')
            rows.extend(constant_calls(str(p), source.splitlines(), {}))
        self.assertEqual(len({r[2] for r in rows}), 30)
        self.assertEqual(sum(r[4]=='VS' for r in rows), 16)
        self.assertEqual(sum(r[4]=='PS' for r in rows), 14)
        self.assertTrue(all(r[3]=='NATIVE' for r in rows))
        models = paths[1].read_text()
        self.assertLess(models.index('fo2_validate_driver_bones(eax)'), models.index('L_005AB16F:'))
        for old, new in [('edx *= 4u;', 'edx *= 8u;'), ('fo2_set_depth_attachment(0)', 'fo2_set_depth_attachment(edi)')]:
            with self.assertRaisesRegex(ValueError, 'native state sequence'):
                sc.state_calls(models.replace(old, new), 'recomp_0023.c')
        self.assertIn('RECOMP_ICALL(MEM32(eax + 0x94u))', models)
        self.assertNotRegex(models, '0x0*8DA7(CC|D0)')
        self.assertEqual(models.count('fo2_save_attachments();'), 1)
        self.assertEqual(models.count('fo2_restore_attachments()'), 1)
        self.assertEqual(models.count('fo2_set_depth_attachment('), 2)
        self.assertEqual(models.count('fo2_set_declaration(')+paths[2].read_text().count('fo2_set_declaration('), 3)

    def test_retired_player_symbols(self):
        for name in ('fo2_submit_device','fo2_bind_mip_target','fo2_restore_targets','fo2_cached_device_table'):
            with self.assertRaises(ValueError):
                check_dependencies('_'+name, [])
