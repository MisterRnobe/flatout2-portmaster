from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class CommandStorage(unittest.TestCase):
    def check_cpu(self, *sources):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'check'
            subprocess.run(['c++', '-std=c++17', '-DFO2_NATIVE_ONLY',
                            *sources, '-o', exe], cwd=ROOT, check=True)
            return subprocess.run([exe], check=True, timeout=15, capture_output=True, text=True).stderr

    def test_geometry_submission(self):
        self.check_cpu("tests/geometry_submission_check.cpp", "runtime/guest/geometry.cpp")


    def test_geometry_and_programs(self):
        self.check_cpu('tests/geometry_program_check.cpp', 'runtime/d3d9_metal/metal_geometry.cpp',
                       'runtime/d3d9_metal/metal_programs.cpp')

    def test_registers(self):
        output = self.check_cpu('tests/register_submission_check.cpp', 'runtime/guest/registers.cpp')
        self.assertIn('verified=1 mismatch=0', output)

    def test_metal_material_restore(self):
        self.check_cpu('tests/metal_state_check.cpp', 'runtime/guest/state_input.cpp', 'runtime/d3d9_metal/metal_state.cpp',
                       'runtime/d3d9_metal/metal_programs.cpp')

    def test_producer_without_fixtures(self):
        flags = ['c++', '-std=c++17', '-DNFS_R36S', '-DFO2_NATIVE_ONLY',
                 '-DFO2_NO_GRAPHICS_FIXTURES', '-Iruntime/guest', '-Iruntime/host', '-Iruntime/native']
        with tempfile.TemporaryDirectory() as work:
            for unit in ('command_stream', 'state_input'):
                src = f'runtime/guest/{unit}.cpp'
                deps = subprocess.check_output([*flags, '-MM', src], cwd=ROOT, text=True)
                for header in ('graphics_abi.h', 'graphics_handles.h', 'backend_compat.h', '/compat/',
                               'command_checks.inc', 'fixture_registry.inc', 'program_input.h',
                               'd3d9_render_thread.inc', 'd3d9_locks.inc', 'd3d9_inventory.h'):
                    self.assertNotIn(header, deps)
                obj = Path(work) / (unit + '.o')
                subprocess.run([*flags, '-c', src, '-o', obj], cwd=ROOT, check=True)
                symbols = subprocess.check_output(['nm', '-g', obj], text=True)
                for legacy in ('DeviceHandle', 'GraphicsObject', 'D3DLOCKED_RECT', 'D3DVERTEXELEMENT9',
                               'backendAcquireTexture', 'backendCreateTexture', 'backendCreateCubeTexture'):
                    self.assertNotIn(legacy, symbols)

    def test_guest_headers(self):
        for unit in ('geometry', 'registers'):
            deps = subprocess.check_output(['c++', '-std=c++17', '-MM',
                                            f'runtime/guest/{unit}.cpp'], cwd=ROOT, text=True)
            for legacy in ('/compat/', 'graphics_abi.h', 'backend_compat.h', 'd3d9_bridge.h', 'windows.h'):
                self.assertNotIn(legacy, deps)
