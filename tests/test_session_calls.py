"""Host sessions preserve the engine's success, failure and teardown paths."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from session_calls import session_calls
from display_calls import display_calls

UNIT = ROOT / 'work/gen/recomp_0023.c'
TYPES = ROOT / 'work/pcrecomp/runtime/recomp32'


@unittest.skipUnless(UNIT.exists(), 'Needs local game lift')
class HostSessionTest(unittest.TestCase):
    def setUp(self):
        self.source = session_calls(display_calls(UNIT.read_text(), UNIT.name))

    def test_sites(self):
        source = self.source
        self.assertEqual(source, session_calls(source))
        self.assertEqual(source.count('fo2_session_probe()'), 2)
        for token in ('0x8DA784', '0x8DA788', '0x008DA788', 'FO2_OPEN_ADAPTER(',
                      'FO2_SETUP_STACK(', 'FO2_RESOURCE_REF(', 'RECOMP_CALL(sub_005FFA80)'):
            self.assertNotIn(token, source)
        for statement in ('fo2_session_open(0x008DA410u)', 'fo2_session_close()', 'fo2_session_probe()'):
            self.assertEqual(source.count(statement), 2 if 'probe' in statement else 1)
            with self.assertRaises(ValueError):
                session_calls(source.replace(statement, 'other()', 1))

    @unittest.skipUnless((TYPES / 'recomp_types.h').exists(), 'Needs recompilation headers')
    def test_lifetime(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'session'
            bodies = []
            for name in ('005A6A50', '005A60B0'):
                start = self.source.index(f'void sub_{name}(void) {{')
                bodies.append(self.source[start:self.source.index('\n}', start) + 2])
            (Path(folder) / 'session.inc').write_text('\n'.join(bodies))
            subprocess.run(['c++', '-std=c++17', '-I', ROOT / 'runtime/guest', '-I', TYPES,
                            '-I', folder, Path(__file__).with_name('session_check.cpp'),
                            '-o', exe], check=True)
            subprocess.run([exe], check=True)
