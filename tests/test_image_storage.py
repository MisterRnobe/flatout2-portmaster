from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ImageStorage(unittest.TestCase):
    def test_guest_image_dependencies(self):
        deps = subprocess.check_output(['c++', '-std=c++17', '-MM',
                                        'runtime/guest/images.cpp'], cwd=ROOT, text=True)
        for legacy in ('/compat/', 'graphics_abi.h', 'backend_compat.h', 'd3d9_bridge.h', 'windows.h'):
            self.assertNotIn(legacy, deps)

    def test_pixels_after_release(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'image_storage'
            subprocess.run(['c++', '-std=c++17', '-DFO2_NATIVE_ONLY',
                            'tests/image_storage_check.cpp', 'runtime/d3d9_metal/metal_pixels.cpp',
                            'runtime/d3d9_metal/metal_pixel_input.cpp',
                            '-o', exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True, timeout=15)
