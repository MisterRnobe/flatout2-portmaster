from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import constant_calls as cc
from fo2_abi_inventory import constant_calls as inventory


class ConstantCallsTest(unittest.TestCase):
    def test_interleaved_stack(self):
        block = """    PUSH32(esp, ebx);
    PUSH32(esp, 4);
    edx = esp + 0x44;
    PUSH32(esp, edx);
    PUSH32(esp, 0);
    eax = MEM32(0x8DA788);
    PUSH32(esp, eax);
    MEM32(esp + 0x4C) = ecx; /* original esp + 0x4c */
    ecx = FO2_DEVICE_LOAD(eax);
    FO2_DEVICE_STACK_LW(ecx, 94, 4);
"""
        lowered = cc._lower(block.splitlines(True), '005AB445', 'VERTEX', 0, 4)
        self.assertEqual(lowered, """    PUSH32(esp, ebx);
    edx = esp + 0x40;
    MEM32(esp + 0x3C) = ecx; /* original esp + 0x4c */
    fo2_set_float_constants(FO2_CONSTANT_VERTEX, 0, 4, (const void*)ADDR(edx)); /* constants 005AB445 */
    eax = 0;
""")
        self.assertEqual(list(inventory('x', lowered.splitlines(), {})),
                         [('x', 4, '0x005AB445', 'NATIVE', 'VS', '0', '4', 'edx')])

    def test_direct_data_before_result(self):
        block = """    ecx = MEM32(0x8DA788);
    if ((edx = FO2_DEVICE_DIRECT(94, 4, ecx, 0x20u, eax, 1)) != 0) {
        eax = 0;
    } else {
        PUSH32(esp, 1);
        PUSH32(esp, eax);
        PUSH32(esp, 0x20u);
        PUSH32(esp, ecx);
    }
"""
        lowered = cc._lower(block.splitlines(True), '005B10DF', 'VERTEX', 32, 1)
        self.assertEqual(lowered, '    fo2_set_float_constants(FO2_CONSTANT_VERTEX, 32, 1, '
                         '(const void*)ADDR(eax)); /* constants 005B10DF */\n    eax = 0;\n')

    def test_production_and_drift(self):
        for unit, name in [('recomp_0023.c', 'production/obj/models/recomp_0023_models.c'),
                           ('recomp_0024.c', 'macos/obj/recomp_0024_materials.c')]:
            path = ROOT / 'work' / name
            if not path.exists():
                self.skipTest('requires production lift')
            s = path.read_text()
            self.assertEqual(cc.constant_calls(s, unit), s)
            for bad in (s.replace('FO2_CONSTANT_PIXEL', 'FO2_CONSTANT_VERTEX', 1),
                        s.replace('/* constants ', '/* missing ', 1)):
                with self.assertRaises(ValueError):
                    cc.constant_calls(bad, unit)
