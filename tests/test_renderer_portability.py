from pathlib import Path
import subprocess
import tempfile
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
from audit_renderer_portability import GAME_HOOKS, check_hooks, check_shared_inputs, check_platform_inputs


class Portability(unittest.TestCase):
    def test_guest_providers(self):
        self.assertEqual(len(GAME_HOOKS), 34)
        self.assertEqual(check_hooks(GAME_HOOKS, GAME_HOOKS, GAME_HOOKS), 34)
        missing = GAME_HOOKS - {'_fo2_upload_mip'}
        with self.assertRaisesRegex(ValueError, 'upload_mip'):
            check_hooks(GAME_HOOKS, missing, missing)
        with self.assertRaisesRegex(ValueError, 'upload_mip'):
            check_hooks(missing, GAME_HOOKS, GAME_HOOKS)
        extended = GAME_HOOKS | {'_fo2_another_call'}
        with self.assertRaisesRegex(ValueError, 'another_call'):
            check_hooks(extended, extended, GAME_HOOKS)

    def test_backend_headers(self):
        check_shared_inputs('images', ['/runtime/render/image.h', '/sdk/Metallic.h'])
        for header in ('Metal.framework/Headers/MTLDevice.h', 'MetalFX/MetalFX.h',
                       'OpenGLES.framework/Headers/ES2/gl.h', 'vulkan/vulkan.h',
                       'd3d9_metal/metal_context.h', 'GLES2/gl2.h', 'EGL/egl.h'):
            with self.subTest(header=header), self.assertRaises(ValueError):
                check_shared_inputs('images', [Path('/sdk')/header])

    def test_platform_inputs(self):
        for target, paths, imports in (
            ('armv7-apple-ios10.0', ['/runtime/d3d9_metal/renderer.h'], []),
            ('armv7-apple-ios10.0', [], ['_MTLCreateSystemDefaultDevice']),
            ('arm64-apple-ios12.0', ['/sdk/MetalFX.framework/Headers/MetalFX.h'], []),
            ('arm64-apple-ios17.0', ['/sdk/vulkan/vulkan.h'], []),
        ):
            with self.assertRaises(ValueError):
                check_platform_inputs(target, 'host', paths, imports)

    def test_ios_source_profiles(self):
        subprocess.run(['cmake', '-P', 'tests/ios_profiles.cmake'], cwd=ROOT, check=True)

    def test_legacy_files(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'files'
            subprocess.run(['c++', '-std=c++17', 'tests/legacy_files_check.cpp', '-lz', '-o', exe],
                           cwd=ROOT, check=True)
            subprocess.run([exe, work], check=True)
