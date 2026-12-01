import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class ReflectionLauncherTest(unittest.TestCase):
    def launch(self, mode=None, rt_result=0, cancel=False):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root/'scripts').mkdir()
            shutil.copy2(ROOT/'LaunchDev.command', root/'Launch.command')
            shutil.copy2(ROOT/'scripts/reflection_mode.sh', root/'scripts/reflection_mode.sh')
            catalog = root/'work/metal/water-physics-research/catalog'
            catalog.mkdir(parents=True)
            (catalog/'signatures.tsv').write_text('fixture\n')
            binary = root/'work/metal/fo2-metal'
            binary.write_text(f'#!/bin/bash\nprintf "%s\\n" "$*" > preflight.txt\nexit {rt_result}\n')
            binary.chmod(0o755)
            play = root/'PlayMetal.command'
            play.write_text('#!/usr/bin/env python3\nimport os,json,sys\nfrom pathlib import Path\nPath("launched.json").write_text(json.dumps(dict(env=dict(os.environ),args=sys.argv[1:])))\n')
            play.chmod(0o755)
            env = dict(os.environ)
            env.pop('FO2_REFLECTION_MODE', None)
            env.update(FO2_RT_WATER='1', FO2_DEBUG_VIEW='depth', FO2_WATER_LEGACY_CUBE='0', FO2_TEST_SCENARIO='auto-race', FO2_TEST_SCENE='derby-puddle', FO2_GAME_DIR='/bad/inherited', FO2_METAL_BINARY='/bad/binary')
            if cancel:
                picker = root/'work/metal/reflection-picker'
                picker.write_text('#!/bin/bash\necho cancel\n')
                picker.chmod(0o755)
            args = ['bash', str(root/'Launch.command')]
            if mode is not None: args += ['--mode', mode, '--fixture-arg', 'with spaces']
            result = subprocess.run(args, env=env, capture_output=True, text=True)
            launched = json.loads((root/'launched.json').read_text()) if (root/'launched.json').exists() else None
            return result, launched, (root/'preflight.txt').exists()

    def test_modes_override_inherited_diagnostics(self):
        for mode, view, rt, cube in [('standard', 'off', '0', '1'), ('ssr', 'ssr', '0', '0'), ('rt', 'ssr', '1', '0')]:
            with self.subTest(mode=mode):
                result, launch, preflight = self.launch(mode)
                self.assertEqual(result.returncode, 0, result.stderr)
                env = launch['env']
                self.assertEqual((env['FO2_REFLECTION_MODE'], env['FO2_DEBUG_VIEW'], env['FO2_RT_WATER'], env['FO2_WATER_LEGACY_CUBE']), (mode, view, rt, cube))
                self.assertEqual(env['FO2_TEST_SCENARIO'], 'manual')
                self.assertEqual(env['FO2_TEST_SCENE'], '')
                self.assertNotIn('FO2_GAME_DIR', env)
                self.assertNotIn('FO2_METAL_BINARY', env)
                self.assertEqual(launch['args'], ['--fixture-arg', 'with spaces'])
                self.assertEqual(preflight, mode == 'rt')

    def test_rt_unavailable_stops_without_ssr_fallback(self):
        result, launched, preflight = self.launch('rt', rt_result=77)
        self.assertEqual(result.returncode, 77)
        self.assertIsNone(launched)
        self.assertTrue(preflight)

    def test_cancel_and_invalid_mode_do_not_launch(self):
        for mode, cancel, code in [('bad', False, 2), (None, True, 0)]:
            result, launched, preflight = self.launch(mode, cancel=cancel)
            self.assertEqual(result.returncode, code, result.stderr)
            self.assertIsNone(launched)
            self.assertFalse(preflight)

if __name__ == '__main__': unittest.main()
