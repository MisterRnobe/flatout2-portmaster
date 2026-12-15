from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_native_races import check_model_parser, check_model_builds, check_model_arrays, check_model_access
from refresh_guest_hooks import model_objects
from model_calls import direct_model_calls


class ModelParserTest(unittest.TestCase):
    version = '[FO2 MODEL VERSION] file=000000aa version=00020000 direct=1\n'
    closed = '[FO2 MODEL CONSTRUCTOR] entry=0058d1d0 closed=1\n'
    direct = '[FO2 MODEL FILE] raw=128 storage=fac1 path=data/car.bgm\n' + closed
    header = '[FO2 MODEL FALLBACK] file=000000aa section=header position=0 strict=0\n'

    def test_strict_trace(self):
        # The guest can reuse a file address after close.
        self.assertTrue(check_model_parser(self.direct * 2, 2, False))
        self.assertFalse(check_model_parser('', 0, False))
        self.assertFalse(check_model_parser(self.version, 1, False))
        self.assertFalse(check_model_parser(self.version+self.closed, 1, False))
        self.assertFalse(check_model_parser(self.direct+self.closed, 1, False))
        self.assertFalse(check_model_parser(self.direct.replace('closed=1', 'closed=0'), 1, False))
        self.assertFalse(check_model_parser(self.direct, 2, False))
        self.assertFalse(check_model_parser(self.direct + self.version, 1, False))
        for section in ('unprepared', 'materials', 'streams', 'surfaces', 'objects'):
            self.assertFalse(check_model_parser(self.direct + self.header.replace('header', section), 1, False))

    def test_table_access(self):
        direct = '[FO2 MODEL TABLES] format=FMD1 id=000000aa\n'
        reference = '[FO2 MODEL READ] raw=128 window=128 words=0\n'
        self.assertTrue(check_model_access(direct*2, 2, False))
        self.assertFalse(check_model_access(direct.replace('format=FMD1 ', ''), 1, False))
        self.assertTrue(check_model_access(reference, 1, True))
        self.assertFalse(check_model_access(reference, 1, False))
        self.assertFalse(check_model_access(direct, 1, True))
        self.assertFalse(check_model_access(direct, 2, False))
        for bad in (reference, '[FO2 MODEL HEADER]', '[FO2 MODEL READ] raw=128 window=0 words=7 native=7'):
            self.assertFalse(check_model_access(direct+bad, 1, False))
        self.assertFalse(check_model_access(reference.replace('window=128','window=4'), 1, True))

    def test_reference_trace(self):
        version = self.version.replace('direct=1', 'direct=0')
        reference = self.header + version
        self.assertTrue(check_model_parser(reference, 1, True))
        self.assertFalse(check_model_parser(reference+self.closed, 1, True))
        self.assertFalse(check_model_parser(version, 1, True))
        self.assertFalse(check_model_parser(reference.replace('strict=0', 'strict=1'), 1, True))
        self.assertFalse(check_model_parser(reference + self.header.replace('header', 'unprepared'), 1, True))

    @unittest.skipUnless(sys.platform == 'darwin', 'Apple FAC1 constructor')
    def test_constructor_entries(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'constructor'
            subprocess.run(['c++', '-std=c++17', '-DFO2_METAL',
                            Path(__file__).with_name('model_constructor_check.cpp'), '-o', binary], check=True)
            subprocess.run([binary], check=True)

    def test_production_constructor(self):
        unit = Path(__file__).resolve().parents[1] / 'work/gen/recomp_0023.c'
        if not unit.exists():
            self.skipTest('local game lift unavailable')
        source = unit.read_text()
        direct = direct_model_calls(source)
        # Keep the exported addresses used by recomp_dispatch.c.
        exports = r'void sub_(0058[0-9A-F]{4})\(void\) \{'
        self.assertEqual(re.findall(exports, source), re.findall(exports, direct))
        body = direct.split('extern void fo2_construct_model(uint32_t);')[1].split('void sub_0058E28E(')[0]
        entries = re.findall(exports, body)
        self.assertEqual(len(entries), 17)
        self.assertEqual(re.findall(r'RECOMP_ENTER\(0x(0058....)u\)', body), entries)
        self.assertEqual(re.findall(r'fo2_construct_model\(0x(0058....)u\)', body), entries)
        self.assertEqual(body.count('RECOMP_RETURN();'), len(entries))
        self.assertNotIn('RECOMP_CALL(', body)
        self.assertNotIn('RECOMP_ICALL', body)
        self.assertNotIn('PUSH32(', body)
        self.assertNotIn('MEM32(', body)
        self.assertNotIn('L_0058', body)
        self.assertNotIn('fo2_model_word(', body)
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
