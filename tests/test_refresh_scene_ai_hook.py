import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('refresh', Path(__file__).resolve().parents[1]/'scripts/refresh_scene_ai_hook.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class RefreshTest(unittest.TestCase):
    def test_exact_entry_idempotence_and_return_guard(self):
        source = 'void sub_00409520(void) {\nL_00409520:\n ebp=MEM32(edi + 0x33C);\n // 0x0040995E: ret 4\n}\nvoid sub_other(void) {}\n'
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory);path = folder/'recomp_0000.c';path.write_text(source)
            module.refresh(folder);once = path.read_text();module.refresh(folder)
            self.assertEqual(path.read_text(), once)
            self.assertEqual(once.count(module.SKIP), 1)
            self.assertEqual(once.count(module.MARKER), 1)
            self.assertIn('void sub_other(void) {}', once)
            path.write_text(source.replace('ret 4', 'ret 8'))
            with self.assertRaises(ValueError):module.refresh(folder)
            self.assertNotIn(module.HOOK, path.read_text())


if __name__ == '__main__':unittest.main()
