from pathlib import Path
import re
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_native_races import check_model_parser, check_model_builds, check_model_arrays, check_model_words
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

    def test_word_sources(self):
        direct = '[FO2 MODEL READ] raw=128 window=0 words=7 native=7\n'
        reference = '[FO2 MODEL READ] raw=128 window=128 words=0 native=0\n'
        self.assertTrue(check_model_words(direct*2, 2, False))
        self.assertTrue(check_model_words(reference, 1, True))
        self.assertFalse(check_model_words(reference, 1, False))
        self.assertFalse(check_model_words(direct, 1, True))
        self.assertFalse(check_model_words(direct, 2, False))
        for bad in ('native=6', 'native=0', ''):
            self.assertFalse(check_model_words(direct.replace('native=7', bad), 1, False))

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
        self.assertNotIn('sub_0054C5A0', body)
        self.assertNotIn('PUSH32(esp, 4);', body)
        self.assertEqual(re.findall(r'fo2_model_word\(esp,(\d+),', body), list('0123456'))
        self.assertNotIn('RECOMP_CALL(sub_0058D100)', body)
        self.assertNotIn('RECOMP_CALL(sub_006035CE)', body)
        self.assertNotIn('RECOMP_CALL(sub_0054CEC0)', body)
        for section in range(4):
            self.assertEqual(body.count(f'fo2_model_array(esp,{section},eax,0)'), 1)
        self.assertIn('fo2_model_array(esp,1,edx,ecx)', body)
        self.assertNotIn('L_0058D890:', body)
        self.assertIn('default: fo2_model_failure(entry);', body)
        self.assertIn('RECOMP_ENTER(0x0058E058u)', body)
        self.assertIn('fo2_model_surfaces(esp, edi, 0)', body)
        self.assertEqual(body.count('fo2_model_build_materials(esp,'), 1)
        self.assertNotIn('fo2_model_material(esp, lengths)', body)
        self.assertNotIn('0x0058D544:', body)
        self.assertNotIn('fo2_model_node(', body)
        self.assertNotIn('0x0058DEDC:', body)
        for kind in range(3):
            self.assertIn(f'fo2_model_build_nodes(esp,MEM32(ebp + 8),{kind});', body)
        self.assertIn('fo2_model_build_streams(esp,MEM32(ebp + 8),0)', body)
        self.assertIn('fo2_model_build_streams(esp,MEM32(ebp + 8),edi)', body)
        for address in ('D59A','D649','D669','D69E','D6F9','D719','D72E'):
            self.assertNotIn('0x0058'+address+':', body)
        # All entry points sharing the constructor use the same x87 policy.
        lw = unit.with_name('nfs_lw.h').read_text()
        for address in re.findall(r'case 0x(0058....)u: goto L_', body):
            self.assertIn(f'#define NFS_LW_0x{address}u 1', lw)
            self.assertIn(f'#define NFS_LWK_0x{address}u 0', lw)
        for site in ('0058D2AD', '0058D695', '0058D89F', '0058E18D'):
            with self.assertRaises(ValueError):
                direct_model_calls(source.replace('0x'+site+':', 'changed:', 1))

    def test_model_arrays(self):
        rows = '[FO2 MODEL FILE] nodes=2,0,1\n[FO2 MODEL SURFACES] mode=direct count=4\n'
        arrays = ''.join(f'[FO2 MODEL ARRAY] section={k} count={n} prefix={p}\n'
                         for k, n, p in [(0, 4, 4), (1, 2, 4), (3, 1, 16)])
        deleted = ''.join(f'[FO2 MODEL DELETE] section={k} cycles=3\n' for k in (0, 1, 3))
        self.assertTrue(check_model_arrays(rows, True))
        self.assertFalse(check_model_arrays(rows+arrays, True))
        valid = deleted + (rows+arrays)*2
        self.assertTrue(check_model_arrays(valid, False))
        for bad in (rows+arrays, valid.replace('prefix=16', 'prefix=4'),
                    valid.replace('cycles=3', 'cycles=1'), valid+arrays):
            self.assertFalse(check_model_arrays(bad, False))

    def test_native_resources(self):
        opened = '[FO2 MODEL FILE] raw=9 streams=3 materials=5 nodes=1,1,1\n'
        materials = '[FO2 MODEL BUILD] materials=5\n'
        streams = '[FO2 MODEL BUILD] streams=3\n'
        nodes = ''.join(f'[FO2 MODEL BUILD] nodes={kind} count=1\n' for kind in range(3))
        self.assertTrue(check_model_builds(opened, True))
        self.assertFalse(check_model_builds(opened+materials+streams, False))
        self.assertFalse(check_model_builds(opened+materials+streams+nodes.replace('count=1', 'count=2'), False))
        self.assertTrue(check_model_builds(opened.replace('1,1,1','1,1,0')+materials+streams+
                                          nodes.split('[FO2 MODEL BUILD] nodes=2')[0], False))
        self.assertTrue(check_model_builds((opened+materials+streams+nodes)*2, False))
        self.assertFalse(check_model_builds(opened+materials+streams, True))
        for bad in ('', materials, streams+materials, materials+streams.replace('3', '4')):
            self.assertFalse(check_model_builds(opened+bad+nodes, False))

    def test_version_hook(self):
        unit = Path(__file__).resolve().parents[1] / 'work/gen/recomp_0023.c'
        if not unit.exists():
            self.skipTest('local game lift unavailable')
        source = model_objects(unit.read_text())
        self.assertEqual(source.count('fo2_model_version(esp);'), 1)
        self.assertEqual(model_objects(source), source)
        with self.assertRaises(ValueError):
            model_objects(source.replace('0x0058D223:', '0x0058D224:'))
