from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_target_build import COMPAT, check_source, verify_backend


class TargetBuild(unittest.TestCase):
    def test_guest_abi_headers(self):
        for name in ('graphics_abi.h', 'graphics_handles.h', 'backend_compat.h',
                     'd3d9_inventory.h', 'd3d9_locks.inc', 'd3d9_render_thread.inc',
                     'fo2_msvcrt.inc', 'command_checks.inc', 'fixture_registry.inc', 'texture_interfaces.h'):
            self.assertRegex('/runtime/guest/' + name, COMPAT)
        self.assertNotRegex('/runtime/render/presentation.h', COMPAT)

    def test_isolation(self):
        for target, library in (('iphone6', '/Metal.framework/Metal'),
                                ('ipad4', '/OpenGLES.framework/OpenGLES'),
                                ('vulkan-host', '/libvulkan.dylib')):
            verify_backend(target, library, '')
            with self.assertRaises(ValueError):
                verify_backend(target, '', library)
            foreign = '/Metal.framework/Headers/Metal.h' if target != 'iphone6' else '/vulkan/vulkan.h'
            with self.assertRaises(ValueError):
                verify_backend(target, library, foreign)
            with self.assertRaises(ValueError):
                verify_backend(target, library+'\n'+foreign, '')
        for target in ('iphone6', 'iphone6-player'):
            verify_backend(target, '/Metal.framework/Metal', '')
            with self.assertRaises(ValueError):
                verify_backend(target, '/Metal.framework/Metal', '/MetalFX.framework/MetalFX')

    def test_generated_inputs(self):
        with tempfile.TemporaryDirectory() as work:
            unit = Path(work) / 'recomp_0024.c'
            unit.write_text('RECOMP_ICALL(FO2_SLOT(eax,0));')
            self.assertEqual(check_source(unit), 1)
            for stale in ('FO2_SETUP_STACK(x,y)', 'sub_005FFA86', '0x008DA788u', 'd3dx9_30.dll!name'):
                unit.write_text(stale)
                with self.assertRaises(ValueError):
                    check_source(unit)
