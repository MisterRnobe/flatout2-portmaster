import hashlib
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import engine_virtual_calls as ev


class EngineVirtualCallsTest(unittest.TestCase):
    def test_return_value_and_stack(self):
        load = '    edx = FO2_DEVICE_LOAD(ecx); /* 0x0059CEA6: load */\n'
        pushes = '    PUSH32(esp, 4);\n    PUSH32(esp, eax);\n    PUSH32(esp, ebp);\n'
        call = '    RECOMP_ICALL(MEM32(edx + 0x104u)); /* 0x0059CEAC: call */\n'
        tail = '    RECOMP_FLAGS_IN();\n    MEM32(esi) = eax;\n'
        restored = load.replace('FO2_DEVICE_LOAD', 'MEM32') + pushes + call
        original = load + '''    if (FO2_DEVICE_ARGS(edx, 65, 3, ebp, eax, 4)) {
        eax = 0;
    } else {
        PUSH32(esp, 4);
        PUSH32(esp, eax);
        PUSH32(esp, ebp);
        RECOMP_ICALL(MEM32(edx + 0x104)); /* 0x0059CEAC: call */
    }
'''
        digest = hashlib.sha256(restored.encode()).hexdigest()
        with patch.dict(ev._SITES, {'unit': {'0059CEAC': '0059CEA6'}}), patch.dict(ev._DIGEST, {'unit': digest}):
            for source in (original, restored):
                self.assertEqual(ev.engine_virtual_calls(source + tail, 'unit'), restored + tail)
            for changed in (original.replace('esp, 4', 'esp, 5'), original.replace('eax = 0', 'eax = 1'),
                            restored * 2, restored.replace('0059CEA6', '0059CEA7')):
                with self.assertRaises(ValueError):
                    ev.engine_virtual_calls(changed, 'unit')

    def test_stack_call_preserves_stores_and_copies(self):
        source = '''    edx = FO2_DEVICE_LOAD(ebp); /* 0x005AF663: load */
    PUSH32(esp, edi);
    PUSH32(esp, 0);
    PUSH32(esp, 2);
    PUSH32(esp, eax);
    ecx = ebp;
    MEM32(esp + 0x40) = eax;
    FO2_DEVICE_STACK(edx, 75, 2); /* 0x005AF672: call */
'''
        restored = source.replace('FO2_DEVICE_LOAD', 'MEM32').replace(
            'FO2_DEVICE_STACK(edx, 75, 2)', 'RECOMP_ICALL(MEM32(edx + 0x12Cu))')
        digest = hashlib.sha256((restored * 2).encode()).hexdigest()
        with patch.dict(ev._SITES, {'unit': {'005AF672': '005AF663'}}), patch.dict(ev._DIGEST, {'unit': digest}):
            self.assertEqual(ev.engine_virtual_calls(source * 2, 'unit'), restored * 2)
            with self.assertRaises(ValueError):
                ev.engine_virtual_calls(source, 'unit')
            with self.assertRaises(ValueError):
                ev.engine_virtual_calls(restored * 2 + '    FO2_DEVICE_STACK(edx, 75, 2);\n', 'unit')

    def test_production_receivers(self):
        for unit, name in (('recomp_0023.c', 'production/obj/models/recomp_0023_models.c'),
                           ('recomp_0024.c', 'macos/obj/recomp_0024_materials.c')):
            path = ROOT / 'work' / name
            if not path.exists():
                self.skipTest('requires production lift')
            source = path.read_text()
            self.assertEqual(ev.engine_virtual_calls(source, unit), source)
