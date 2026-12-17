"""Check transitive dependencies with the compiler, including .inc files."""
from pathlib import Path
import shlex
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
METAL = Path('runtime/d3d9_metal')


class RendererBoundary(unittest.TestCase):
    def dependencies(self, source, *flags):
        command = ['c++', '-std=c++17', *flags, '-MM', str(METAL / source)]
        output = subprocess.check_output(command, cwd=ROOT, text=True)
        headers = {(ROOT / item).resolve() for item in shlex.split(output.replace('\\\n', ' '))[1:]}
        for folder in ('runtime/guest', 'runtime/compat', 'runtime/sdk', 'third_party/mojoshader'):
            self.assertFalse([str(h) for h in headers if ROOT / folder in h.parents])
        return headers

    def test_material_draw(self):
        headers = self.dependencies('material_draw.cpp')
        self.assertIn(ROOT / 'runtime/render/resolved_object.h', headers)
        subprocess.run(['c++', '-std=c++17', '-fsyntax-only', str(METAL / 'material_draw.cpp')],
                       cwd=ROOT, check=True)

    @unittest.skipUnless(sys.platform == 'darwin', 'Requires Apple SDK')
    def test_metal_renderer(self):
        for prefix in ('/opt/homebrew/include', '/usr/local/include'):
            if (Path(prefix) / 'SDL2/SDL.h').exists():
                self.dependencies('renderer.mm', '-fobjc-arc', '-I' + prefix)
                return
        self.skipTest('SDL2 headers unavailable')
