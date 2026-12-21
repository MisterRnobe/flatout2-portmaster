from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from texture_stage_calls import texture_stage_calls


class TextureStageCallsTest(unittest.TestCase):
    def test_virtual_call_preserves_stack_and_receiver(self):
        original = """    edx = FO2_DEVICE_LOAD(ecx); /* 0x005AF2B9: mov edx, dword ptr [ecx] */
    PUSH32(esp, eax); /* 0x005AF2BB: push eax */
    PUSH32(esp, esi); /* 0x005AF2BC: push esi */
    PUSH32(esp, edi); /* 0x005AF2BD: push edi */
    FO2_DEVICE_STACK(edx, 67, 4); /* 0x005AF2BE: call dword ptr [edx + 0x10c] */
    RECOMP_FLAGS_IN();
"""
        unit = 'recomp_0024.c'
        result = texture_stage_calls(original, unit)
        self.assertEqual(result.splitlines()[1:4], original.splitlines()[1:4])
        self.assertIn('edx = MEM32(ecx);', result)
        self.assertIn('RECOMP_ICALL(MEM32(edx + 0x10Cu));', result)
        self.assertEqual(texture_stage_calls(result, unit), result)
        with self.assertRaises(ValueError):
            texture_stage_calls(original.replace('esp, eax', 'esp, ebx'), unit)

    def test_reset_requires_verified_sequence(self):
        unit = 'recomp_0023.c'
        zero = '    ebp = 0; /* 0x005A6366: xor ebp, ebp */\n'
        end = '    eax = MEM32(0x8DA788); /* 0x005A69A0:'
        reset = '    fo2_reset_texture_stages(); /* 005A677A..005A699A */\n'
        self.assertEqual(texture_stage_calls(zero + reset + end, unit), zero + reset + end)
        with self.assertRaises(ValueError):
            texture_stage_calls(zero + '    ebp = 1;\n' + reset + end, unit)
        for invalid in ('', reset * 2, '    eax = MEM32(0x8DA788); /* 0x005A677A: changed */\n'):
            with self.assertRaises(ValueError):
                texture_stage_calls(zero + invalid + end, unit)

    def test_production_units(self):
        paths = (ROOT / 'work/production/obj/models/recomp_0023_models.c',
                 ROOT / 'work/macos/obj/recomp_0024_materials.c')
        if not all(path.exists() for path in paths):
            self.skipTest('requires production lift')
        model, materials = (path.read_text() for path in paths)
        self.assertEqual(model.count('fo2_reset_texture_stages();'), 1)
        self.assertIn('RECOMP_ICALL(MEM32(edx + 0x10Cu));', materials)
        self.assertNotIn('0x005B10B8:', materials)
        for source in (model, materials):
            self.assertNotRegex(source, r'FO2_DEVICE_\w+\((?:\w+, )?67, 4\b')
