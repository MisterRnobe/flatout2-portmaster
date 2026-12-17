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
