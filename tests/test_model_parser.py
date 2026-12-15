from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_native_races import check_model_parser
from refresh_guest_hooks import model_objects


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

    def test_version_hook(self):
        unit = Path(__file__).resolve().parents[1] / 'work/gen/recomp_0023.c'
        if not unit.exists():
            self.skipTest('local game lift unavailable')
        source = model_objects(unit.read_text())
        self.assertEqual(source.count('fo2_model_version(esp);'), 1)
        self.assertEqual(model_objects(source), source)
        with self.assertRaises(ValueError):
            model_objects(source.replace('0x0058D223:', '0x0058D224:'))
