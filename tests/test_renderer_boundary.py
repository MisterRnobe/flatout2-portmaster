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

    def test_metal_resource_storage(self):
        for unit in ('metal_geometry', 'metal_programs', 'metal_pixels',
                        'metal_state', 'metal_scene', 'metal_presentation', 'metal_pixel_input'):
            with self.subTest(unit=unit):
                self.dependencies(METAL / (unit + '.cpp'), '-DFO2_NATIVE_ONLY', '-DFO2_METAL')

    def test_resource_ownership(self):
        for name in ('backend_storage_check', 'metal_shader_code_check'):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as tmp:
                source = Path('tests') / (name + '.cpp')
                headers = self.dependencies(source)
                if name == 'backend_storage_check':
                    self.assertFalse([h for h in headers if ROOT / METAL in h.parents])
                exe = Path(tmp) / name
                subprocess.run(['c++', '-std=c++17', source, '-o', exe], cwd=ROOT, check=True)
                subprocess.run([exe], check=True)

    def test_shader_generation_stays_in_backend(self):
        for path in (ROOT / 'runtime/render').rglob('*.h'):
            with self.subTest(header=path.name):
                self.assertNotRegex(path.read_text(),
                                    r'metal_stdlib|\[\[(?:buffer|texture|stage_in)\b|R"MSL\(|\.vertex\.metal')

    def test_shared_backend_controls(self):
        for name in ('guest/command_stream.cpp', 'guest/scene_commands.inc',
                     'guest/scene_capture.inc', 'guest/guest_runtime.cpp',
                     'host/main.cpp', 'host/ios_host.mm', 'render/command_consumer.cpp',
                     'render/ray_only_scope.h', 'render/backend_controls.h', 'render/commands.h'):
            with self.subTest(source=name):
                self.assertNotRegex((ROOT / 'runtime' / name).read_text(),
                                    r'(?m)fo2Metal|fo2PreviewScene|requestMetal|checkMetal|'
                                    r'#include .*d3d9_metal/|^\s*#.*\bFO2_METAL\b')

    def test_producer_and_consumer_without_gpu(self):
        # Discard unused guest entry points just as a standalone player does.
        flags = ['-std=c++17', '-pthread', '-DNFS_R36S', '-DFO2_NATIVE_ONLY',
                 '-DFO2_PRODUCTION', '-DFO2_NO_GRAPHICS_FIXTURES', '-DFO2_TEST_PRODUCER',
                 '-Iruntime/guest', '-Iruntime/host', '-Iruntime/native',
                 '-include', 'runtime/host/macos_compat.h']
        if sys.platform == 'darwin':
            flags.append('-Wl,-dead_strip')
        else:
            flags += ['-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections']
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'producer'
            subprocess.run(['c++', *flags, 'tests/backend_controls_check.cpp',
                            'tests/command_consumer_check.cpp', 'runtime/guest/command_stream.cpp',
                            'runtime/render/command_consumer.cpp', '-o', str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=15)

    def test_command_consumer(self):
        source = Path('runtime/render/command_consumer.cpp')
        flags = ['-std=c++17', '-DFO2_NATIVE_ONLY']
        self.dependencies(source, *flags[1:])
        self.dependencies(Path('tests/command_consumer_check.cpp'), *flags[1:])
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'consumer'
            subprocess.run(['c++', *flags, '-pthread', 'tests/command_consumer_check.cpp',
                            str(source), '-o', str(binary)], cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=15)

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
