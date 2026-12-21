"""Check descriptor decoding against the actual lifted macro expansions."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from refresh_guest_hooks import remove_legacy_effect_hooks, descriptor_calls, discard_device_results, original_slots


class GraphicsDescriptors(unittest.TestCase):
    def test_effect_guards_on_real_lift(self):
        unit = ROOT / 'work/gen/d3dx_recomp_0020.c'
        if not unit.exists():
            self.skipTest("local D3DX lift unavailable")
        from refresh_guest_hooks import refresh_unit
        with tempfile.TemporaryDirectory() as folder:
            copy = Path(folder) / unit.name
            copy.write_bytes(unit.read_bytes())
            refresh_unit(copy, descriptors=True)
            source = copy.read_text()
            refresh_unit(copy, descriptors=True)
            self.assertEqual(copy.read_text(), source)
            self.assertNotIn('fo2_effect_', source)
            self.assertNotIn('fo2_plan_effect_pass', source)
            self.assertNotIn('fo2_start_material_pass', source)
            for address in ('0x00B0893C', '0x00B09B73', '0x00AFF34A', '0x00B07DE1'):
                self.assertIn(address, source)

    def test_reject_partial_legacy_hooks(self):
        with self.assertRaises(ValueError):
            remove_legacy_effect_hooks('fo2_plan_effect_pass(edi,esi);')

    def test_stunt_register_hook(self):
        from refresh_guest_hooks import refresh_unit
        unit = ROOT / 'work/gen/recomp_0010.c'
        if not unit.exists():
            self.skipTest("local game lift unavailable")
        with tempfile.TemporaryDirectory() as folder:
            copy = Path(folder) / unit.name
            copy.write_text(unit.read_text())
            source = refresh_unit(copy, descriptors=True).read_text()
            self.assertEqual(source.count('uint32_t bank=fo2_stunt_registers(esp);'), 1)
            self.assertEqual(refresh_unit(copy, descriptors=True).read_text(), source)
            copy.write_text(source.replace('0x004CDA62', '0xFFFFFFFF'))
            with self.assertRaisesRegex(ValueError, 'Stunt'):
                refresh_unit(copy, descriptors=True)

    def test_game_register_hooks(self):
        from refresh_guest_hooks import direct_game_registers, check_matrix_helpers
        folder = ROOT / 'work/gen'
        if not (folder / 'recomp_0017.c').exists():
            self.skipTest("local game lift unavailable")
        helpers = (folder / 'recomp_0017.c').read_text()
        check_matrix_helpers(helpers)
        with self.assertRaises(ValueError):
            check_matrix_helpers(helpers.replace('0x0052AA86', '0xFFFFFFFF'))
        for unit, address in [('recomp_0023.c','0x005A6ED5'), ('recomp_0024.c','0x005ACED2')]:
            matrix = unit=='recomp_0023.c'
            source = direct_game_registers((folder / unit).read_text(), matrix)
            self.assertEqual(source.count('uint32_t bank=fo2_effect_registers('), 1)
            self.assertEqual(direct_game_registers(source, matrix), source)
            with self.assertRaises(ValueError):
                direct_game_registers(source.replace(address, '0xFFFFFFFF'), matrix)

    def test_material_register_guard(self):
        from refresh_guest_hooks import direct_material_registers, refresh_unit
        unit = ROOT / 'work/gen/recomp_0024.c'
        if not unit.exists():
            self.skipTest("local game lift unavailable")
        with tempfile.TemporaryDirectory() as folder:
            copy = Path(folder) / unit.name
            copy.write_bytes(unit.read_bytes())
            refresh_unit(copy, descriptors=True)
            source = copy.read_text()
            refresh_unit(copy, descriptors=True)
            self.assertEqual(copy.read_text(), source)
            self.assertEqual(source.count('descriptor=fo2_material_registers('), 1)
            for address in ('0x005B11AC', '0x005B126C', '0x005B13A3', '0x005B13BA'):
                with self.assertRaises(ValueError):
                    direct_material_registers(source.replace(address, '0xFFFFFFFF'))

    def test_only_method_operands(self):
        for op in ('RECOMP_ICALL(', 'RECOMP_ITAIL(', 'RECOMP_ICALL_LW(0, '):
            for address in ('ebx', 'eax + 0x4', 'esi + 0x1D8'):
                source = op + 'MEM32(' + address + '));'
                rewritten = descriptor_calls(source)
                self.assertIn('FO2_SLOT(', rewritten)
                self.assertEqual(original_slots(rewritten), source)
                self.assertEqual(descriptor_calls(rewritten), rewritten)
        for expression in ('MEM32(ebx + 0x4) = 0;', 'eax = MEM32(ebx + 0x4);',
                           'RECOMP_ICALL(MEM32(0x69BD20));', 'RECOMP_ICALL(MEM32(esp + 0x4));',
                           'RECOMP_ICALL(MEM32(eax + 0x7));', 'RECOMP_ICALL(MEM32(eax + 0x1DC));'):
            self.assertEqual(descriptor_calls(expression), expression)

    def test_state_slot_validation(self):
        self.assertEqual(descriptor_calls('FO2_STATE_STACK(MEM32(edx + 0x14), 5, 1);'),
                         'FO2_STATE_STACK(edx, 5, 1);')
        with self.assertRaises(ValueError):
            descriptor_calls('FO2_STATE_STACK(MEM32(edx + 0x10), 5, 1);')

    def test_action_and_fallback(self):
        source = """    if ((edx = FO2_DEVICE_DIRECT(57, 3, eax, 2, 1)) != 0) {
        eax = 0;
    } else {
        edx = MEM32(eax);
        RECOMP_ICALL(MEM32(edx + 0xE4)); /* 0x005A64BC: call dword ptr [edx + 0xe4] */
    }
    edx = MEM32(esi); /* 0x005A64C2: mov edx, dword ptr [esi] */
"""
        action = discard_device_results(source)
        self.assertIn('if (FO2_DEVICE_ACTION(', action)
        self.assertEqual(action, discard_device_results(action))
        read_first = source.replace('MEM32(esi)', 'MEM32(edx)')
        self.assertEqual(read_first, discard_device_results(read_first))
        self.assertEqual(source + read_first, discard_device_results(action + read_first))
        self.assertEqual(read_first, discard_device_results(action.replace('MEM32(esi)', 'MEM32(edx)')))
        header = (ROOT / 'runtime/guest/arm64_guest.h').read_text()
        macros = header[header.index('#ifdef FO2_D3DX_LIFTED'):header.index('// Only the three')]
        code = r"""
#include <stdint.h>
#include <assert.h>
#include "graphics_descriptor.h"
#define FO2_STATE_HOOKS
#define FO2_D3DX_LIFTED
static uint32_t mem[256], reads, calls, last, success;
static uint32_t read_word(uint32_t p) {
    ++reads;
    assert(p < sizeof(mem));
    return mem[p/4];
}
#define MEM32(p) read_word(p)
#define RECOMP_ICALL(t) do { last=(t); ++calls; } while(0)
uint32_t fo2_submit_device(uint32_t d, uint32_t m, uint32_t n, uint32_t sp,
                           const uint32_t *args, int mode) {
    assert(!d && m==57 && n==3 && !sp && args[0]==24 && mode==2);
    return success;
}
unsigned fo2_submit_state(uint32_t d,uint32_t m,uint32_t n,uint32_t sp,const uint32_t *args) {
    assert(m==5 && n==1 && sp==512 && !args);
    return success && fo2_descriptor_kind(d)==11 ? 4 : 0;
}
""" + macros + r"""
int main(void) {
    uint32_t device=fo2_descriptor(2,42), block=fo2_descriptor(11,42);
    assert(device && device!=block && device!=fo2_descriptor(2,43));
    assert(!fo2_descriptor(0,1) && !fo2_descriptor(16,1));
    assert(fo2_descriptor(11,0xfffffu)==0x7ebfffffu);
    assert(!fo2_descriptor(11,1u<<20) && !fo2_descriptor(11,UINT32_MAX));
    assert(!fo2_descriptor_kind(0x7e002390u) && !fo2_descriptor_kind(0x7f000000u));
    assert(fo2_method(device,118)==0x7e002760u && !fo2_method(device,119));
    assert(fo2_method(block,5)==0x7e00b050u && !fo2_method(block,6));
    assert(fo2_method(fo2_descriptor(3,1),2)==0x7e003020u);
    assert(fo2_method(fo2_descriptor(4,1),2)==0x7e004020u);
    assert(!reads);
    mem[6]=device; mem[7]=19; mem[21]=77;
    for(success=0;success<2;++success) {
        uint32_t eax=24,edx=0,esi=28,esp=512;
        calls=reads=0;
""" + descriptor_calls(action) + r"""
        assert(edx==19 && reads==2-success && calls==1-success);
        if (!success) assert(last==0x7e002390u);
        FO2_STATE_STACK(block,5,1);
        assert(esp==512+4*success && calls==2*(1-success));
        if (!success) assert(last==0x7e00b050u);
        esp=512;
        FO2_STATE_STACK(64,5,1);
        assert(last==77 && reads==3-success);
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'descriptors'
            subprocess.run(['cc', '-std=c11', '-I', str(ROOT/'runtime/guest'),
                            '-fsanitize=address,undefined', '-x', 'c', '-', '-o', str(exe)],
                           input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
