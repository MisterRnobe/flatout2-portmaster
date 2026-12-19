"""Check transitive dependencies with the compiler, including .inc files."""
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
METAL = Path('runtime/d3d9_metal')


class RendererBoundary(unittest.TestCase):
    def dependencies(self, source, *flags):
        command = ['c++', '-std=c++17', *flags, '-MM', str(source)]
        output = subprocess.check_output(command, cwd=ROOT, text=True)
        headers = {(ROOT / item).resolve() for item in shlex.split(output.replace('\\\n', ' '))[1:]}
        for folder in ('runtime/guest', 'runtime/compat', 'runtime/sdk', 'third_party/mojoshader'):
            self.assertFalse([str(h) for h in headers if ROOT / folder in h.parents])
        return headers

    def test_scene_packets(self):
        allowed = {ROOT / 'runtime/render', ROOT / 'runtime/scene'}
        for name in ('material_group.h', 'scene_packet.h', 'scene_consumer.h'):
            source = Path('runtime/render') / name
            with self.subTest(header=name):
                headers = self.dependencies(source, '-x', 'c++')
                self.assertIn(ROOT / source, headers)
                for header in headers:
                    if ROOT in header.parents:
                        self.assertTrue(allowed.intersection(header.parents), str(header))
                subprocess.run(['c++', '-std=c++17', '-fsyntax-only', '-x', 'c++', '-'],
                               input=f'#include "{source}"\n', text=True, cwd=ROOT, check=True)

    def test_headless_scene(self):
        source = Path('tests/headless_scene_check.cpp')
        headers = self.dependencies(source)
        self.assertIn(ROOT / 'runtime/render/scene_consumer.h', headers)
        allowed = {ROOT / 'runtime/render', ROOT / 'runtime/scene', ROOT / 'tests'}
        for header in headers:
            if ROOT in header.parents:
                self.assertTrue(allowed.intersection(header.parents), str(header))
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'headless'
            subprocess.run(['c++', '-std=c++17', '-O2', source, '-o', exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_material_draw(self):
        headers = self.dependencies(METAL / 'material_draw.cpp')
        self.assertIn(ROOT / 'runtime/render/resolved_object.h', headers)
        subprocess.run(['c++', '-std=c++17', '-fsyntax-only', str(METAL / 'material_draw.cpp')],
                       cwd=ROOT, check=True)

    @unittest.skipUnless(sys.platform == 'darwin', 'Requires Apple SDK')
    def test_metal_renderer(self):
        for prefix in ('/opt/homebrew/include', '/usr/local/include'):
            if (Path(prefix) / 'SDL2/SDL.h').exists():
                self.dependencies(METAL / 'renderer.mm', '-fobjc-arc', '-I' + prefix)
                return
        self.skipTest('SDL2 headers unavailable')
