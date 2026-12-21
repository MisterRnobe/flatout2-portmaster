"""Exercise the game's lifted recovery routine with controlled reset outcomes."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from refresh_guest_hooks import presentation_reset

UNIT = ROOT / 'work/gen/recomp_0023.c'
TYPES = ROOT / 'work/pcrecomp/runtime/recomp32'


class PresentationResetTest(unittest.TestCase):
    def test_reset_site(self):
        original = """    eax = MEM32(0x8DA788); /* 0x005A6222: mov eax, dword ptr [0x8da788] */
    ecx = MEM32(eax); /* 0x005A6227: mov ecx, dword ptr [eax] */
    PUSH32(esp, 0x008DA410u); /* 0x005A6229: push 0x8da410 */
    PUSH32(esp, eax); /* 0x005A622E: push eax */
    RECOMP_ICALL(FO2_SLOT(ecx,0x40)); /* 0x005A622F: call dword ptr [ecx + 0x40] */
"""
        native = presentation_reset(original)
        self.assertIn('fo2_frame_reset(0x008DA410u)', native)
        self.assertEqual(presentation_reset(native), native)
        for bad in (original.replace('0x40)', '0x44)'), original * 2, native + original, ''):
            with self.assertRaises(ValueError):
                presentation_reset(bad)

    @unittest.skipUnless(UNIT.exists() and (TYPES / 'recomp_types.h').exists(), 'Needs local game lift')
    def test_recovery(self):
        source = UNIT.read_text()
        body = source[source.index('void sub_005A6210(void) {'):source.index('void sub_005A6270(void) {')]
        native = presentation_reset(body)
        for token in ('0x8DA788', 'RECOMP_ICALL', 'FO2_SLOT'):
            self.assertNotIn(token, native)
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'reset'
            (Path(folder) / 'recovery.inc').write_text(native)
            subprocess.run(['c++', '-std=c++17', '-I', ROOT / 'runtime/guest', '-I', TYPES,
                            '-I', folder, Path(__file__).with_name('presentation_reset_check.cpp'),
                            '-o', exe], check=True)
            subprocess.run([exe], check=True)
