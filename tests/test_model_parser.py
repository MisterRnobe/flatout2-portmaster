from pathlib import Path
import re
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_native_races import check_model_parser
from refresh_guest_hooks import model_objects
from model_calls import direct_model_calls


class ModelParserTest(unittest.TestCase):
    direct = '[FO2 MODEL VERSION] file=000000aa version=00020000 direct=1\n'
    header = '[FO2 MODEL FALLBACK] file=000000aa section=header position=0 strict=0\n'

    def test_strict_trace(self):
        # The guest can reuse a file address after close.
        self.assertTrue(check_model_parser(self.direct * 2, 2, False))
        self.assertFalse(check_model_parser('', 0, False))
        self.assertFalse(check_model_parser(self.direct, 2, False))
        self.assertFalse(check_model_parser(self.direct.replace('direct=1', 'direct=0'), 1, False))
        for section in ('unprepared', 'materials', 'streams', 'surfaces', 'objects'):
            self.assertFalse(check_model_parser(self.direct + self.header.replace('header', section), 1, False))

    def test_reference_trace(self):
        version = self.direct.replace('direct=1', 'direct=0')
        reference = self.header + version
        self.assertTrue(check_model_parser(reference, 1, True))
        self.assertFalse(check_model_parser(version, 1, True))
        self.assertFalse(check_model_parser(reference.replace('strict=0', 'strict=1'), 1, True))
        self.assertFalse(check_model_parser(reference + self.header.replace('header', 'unprepared'), 1, True))

    def test_production_constructor(self):
        unit = Path(__file__).resolve().parents[1] / 'work/gen/recomp_0023.c'
        if not unit.exists():
            self.skipTest('local game lift unavailable')
        source = unit.read_text()
        direct = direct_model_calls(source)
        # Keep the exported addresses used by recomp_dispatch.c.
        exports = r'void sub_(0058[0-9A-F]{4})\(void\) \{'
        self.assertEqual(re.findall(exports, source), re.findall(exports, direct))
        body = direct.split('static void fo2_construct_model(')[1].split('void sub_0058E28E(')[0]
        self.assertEqual(body.count('RECOMP_CALL(sub_0054C5A0)'), 8)
        self.assertEqual(body.count('fo2_model_require_word(esp,'), 8)
        self.assertNotIn('RECOMP_CALL(sub_0058D100)', body)
        self.assertNotIn('L_0058D890:', body)
        self.assertIn('default: fo2_model_failure(entry);', body)
        self.assertIn('RECOMP_ENTER(0x0058E058u)', body)
        self.assertIn('fo2_model_surfaces(esp, edi, 0)', body)
        self.assertIn('fo2_model_material(esp, lengths)', body)
        self.assertIn('fo2_model_node(esp,MEM32(ebp + 8),2,0,&length)', body)
        self.assertIn('fo2_model_stream(esp + 12,edi,2,target,length,1)', body)
        # All entry points sharing the constructor use the same x87 policy.
        lw = unit.with_name('nfs_lw.h').read_text()
        for address in re.findall(r'case 0x(0058....)u: goto L_', body):
            self.assertIn(f'#define NFS_LW_0x{address}u 1', lw)
            self.assertIn(f'#define NFS_LWK_0x{address}u 0', lw)
        for site in ('0058D2AD', '0058D695', '0058D89F', '0058E18D'):
            with self.assertRaises(ValueError):
                direct_model_calls(source.replace('0x'+site+':', 'changed:', 1))

    def test_version_hook(self):
        unit = Path(__file__).resolve().parents[1] / 'work/gen/recomp_0023.c'
        if not unit.exists():
            self.skipTest('local game lift unavailable')
        source = model_objects(unit.read_text())
        self.assertEqual(source.count('fo2_model_version(esp);'), 1)
        self.assertEqual(model_objects(source), source)
        with self.assertRaises(ValueError):
            model_objects(source.replace('0x0058D223:', '0x0058D224:'))
