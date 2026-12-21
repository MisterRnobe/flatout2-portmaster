import hashlib
from pathlib import Path
import re
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import raster_calls as rc


class RasterCallsTest(unittest.TestCase):
    def test_stack_cache_and_local_window(self):
        cache = '    MEM32(0x8E5670) = ecx;\n'
        source = ('''    eax = MEM32(0x8DA788);
    edx = FO2_DEVICE_LOAD(eax);
    PUSH32(esp, ecx);
    PUSH32(esp, 0x13u);
    PUSH32(esp, eax);
''' + cache + '    FO2_DEVICE_STACK_LW(edx, 57, 3); /* 0x005ACFBD: call */\n')
        native = '    fo2_set_raster(FO2_RASTER_SOURCE_BLEND, ecx); /* raster 005ACFBD */'
        spec = tuple(hashlib.sha256(x.encode()).hexdigest() for x in (source, native))
        with patch.dict(rc._UNITS, {'sample': spec}):
            result = rc.raster_calls(source, 'sample')
            self.assertEqual(result, cache + native + '\n    eax = 0;\n')
            self.assertEqual(rc.raster_calls(result, 'sample'), result)
            for changed in (source.replace('0x8DA788', '0x8DA718'), source.replace('5670','5674'),
                            result.replace('SOURCE_BLEND', 'DESTINATION_BLEND'), result * 2):
                with self.assertRaises(ValueError):
                    rc.raster_calls(changed, 'sample')

    def test_non_device_virtual_call(self):
        load = '    eax = FO2_DEVICE_LOAD(esi);\n'
        args = '    PUSH32(esp, edx);\n    ecx = esi;\n'
        call = '    FO2_DEVICE_STACK_LW(eax, 57, 3); /* 0x0058D049: call */\n'
        virtual = '    RECOMP_ICALL_LW(0, MEM32(eax + 0xE4u)); /* 0x0058D049: call */'
        spec = tuple(hashlib.sha256(x.encode()).hexdigest() for x in (load + call, virtual))
        with patch.dict(rc._UNITS, {'sample': spec}):
            result = rc.raster_calls(load + args + call, 'sample')
            self.assertEqual(result, '    eax = MEM32(esi);\n' + args + virtual + '\n    RECOMP_FLAGS_IN();\n')

    def test_generated_raster_sites(self):
        addresses, properties, virtuals = set(), set(), set()
        for unit in rc._UNITS:
            path = ROOT / 'work/gen' / unit
            if not path.exists():
                self.skipTest('requires local game lift')
            source = path.read_text()
            self.assertEqual(rc.raster_calls(source, unit), source)
            addresses.update(re.findall(r'/\* raster (\w+) \*/', source))
            properties.update(re.findall(r'fo2_set_raster\(FO2_RASTER_(\w+),', source))
            virtuals.update(re.findall(r'0xE4u\)\); /\* 0x(\w+):', source))
            if unit == 'recomp_0023.c':
                self.assertIn('fo2_reset_texture_stages(); /* 005A677A..005A699A */\n'
                              '    fo2_set_raster(FO2_RASTER_DEPTH_TEST, 1); /* raster 005A69AC */', source)
        self.assertEqual(len(addresses), 47)
        self.assertEqual(properties, set(rc._KEYS.values()))
        self.assertEqual(virtuals, rc._VIRTUAL)
