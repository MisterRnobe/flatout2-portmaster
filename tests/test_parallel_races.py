import contextlib
import io
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import check_native_races as races


class ParallelRacesTest(unittest.TestCase):
    def test_full_throttle_between_samples(self):
        log = """[FO2 SCENE INPUT] tick=500 human=11e27e10 car=11f777c0 gas=0.000
[FO2 THROTTLE] frame=650 held=1
[FO2 THROTTLE INPUT] frame=651 tick=506 human=11e27e10 car=11f777c0 full=1
[FO2 THROTTLE] frame=818 held=0
[FO2 THROTTLE INPUT] frame=819 tick=790 human=11e27e10 car=11f777c0 full=0
[FO2 SCENE INPUT] tick=1000 human=11e27e10 car=11f777c0 gas=0.000
"""
        self.assertTrue(races.check_throttle(log))
        self.assertTrue(races.check_throttle(log.replace('frame=651', 'frame=650')))
        for before, after in [('held=1', 'held=0'), ('held=0', 'held=1'), ('full=1', 'full=0'),
                              ('frame=651', 'frame=649'), ('frame=651', 'frame=819'),
                              ('11e27e10', '00000000'), ('11f777c0', '00000000')]:
            with self.subTest(before=before):
                self.assertFalse(races.check_throttle(log.replace(before, after)))
        self.assertFalse(races.check_throttle('[FO2 SCENE INPUT] tick=500 gas=1.000'))

    def test_manual_rocket_reset(self):
        log = """[FO2 RESET] frame=1300 held=1
[FO2 RESET] frame=1320 held=0
[FO2 RESET DECISION] frame=1301 stage=input player=1 mode=1 active=0
[FO2 RESET DECISION] frame=1301 stage=requested player=1 mode=1 active=0
[FO2 RESET DECISION] frame=1302 stage=accepted player=1 mode=1 active=1
[FO2 FADE] frame=1332 grouped=1
[FO2 LIT] frame=1500 faded_paint=12 faded_driver=1
"""
        self.assertEqual(races.rocket_reset_checks(log), dict(reset=True, fade=True))
        for before, after in [('held=0', 'held=1'), ('stage=input', 'stage=other'),
                              ('requested', 'blocked'), ('accepted player=1', 'accepted player=2'),
                              ('frame=1302', 'frame=1299')]:
            with self.subTest(before=before):
                self.assertEqual(races.rocket_reset_checks(log.replace(before, after)),
                                 dict(reset=False, fade=False))
        for before, after in [('frame=1332', 'frame=1301'), ('grouped=1', 'grouped=0'),
                              ('frame=1500', 'frame=1800'), ('faded_driver=1', 'faded_driver=0')]:
            with self.subTest(before=before):
                self.assertEqual(races.rocket_reset_checks(log.replace(before, after)),
                                 dict(reset=True, fade=False))

    def test_isolated_matrix_and_failure_propagation(self):
        started = threading.Barrier(4, timeout=10)
        with tempfile.TemporaryDirectory() as root:
            def run(case, player, output, *args, pass_inventory, **kwargs):
                self.assertEqual(output, Path(root) / pass_inventory)
                (output / case).mkdir()
                started.wait()
                return pass_inventory != 'ssr'

            with patch.object(sys, 'argv', ['check', '--jobs', '4', '--pass-inventory', 'matrix']), \
                    patch.object(races.tempfile, 'mkdtemp', return_value=root), \
                    patch.object(races, 'prepare_seed') as seed, patch.object(races, 'run_case', run), \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(races.main(), 1)
            seed.assert_called_once()
            self.assertEqual({str(p.relative_to(root)) for p in Path(root).glob('*/*')},
                             {'standard/rocket', 'standard/stunt', 'ssr/stunt', 'taa/derby'})

    def test_parallel_profiling_is_rejected(self):
        with patch.object(sys, 'argv', ['check', '--jobs', '2', '--profile']), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            races.main()
        self.assertEqual(error.exception.code, 2)
