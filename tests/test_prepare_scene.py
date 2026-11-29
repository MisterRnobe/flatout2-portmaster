import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('scene_prepare', ROOT/'scripts/prepare_scene.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class PrepareSceneTest(unittest.TestCase):
    def test_native_profile_callback_and_validated_grid(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            module.prepare_scene(ROOT/'scripts/scenes/derby-puddle.json', target)
            frontend = (target/'fo2-scene-frontend.lua').read_text()
            grid = (target/'fo2-scene-grid.lua').read_text()
            self.assertIn('CommandLine["-profilenr"]="1"', frontend)
            self.assertIn('originalProfileLoad(slot,function()', frontend)
            self.assertIn('ProfileLoad=originalProfileLoad', frontend)
            self.assertIn('Settings.Dev.EnableAI=false', frontend)
            self.assertIn('Settings.Dev.EnableAI~=nil', frontend)
            self.assertIn('native AI toggle unavailable', frontend)
            self.assertIn('PreRace.Level=56', frontend)
            self.assertNotIn('menu_singleplayer', frontend)
            self.assertNotIn('menu_mainmenu', frontend)
            self.assertEqual(grid.count('.Position='), 8)
            self.assertEqual(grid.count('.Orientation='), 8)
            self.assertIn('if Count==8 and Startpoints and Startpoints[8]', grid)
            self.assertNotIn('db.', grid) # Level data may use a separate Lua state.
            self.assertEqual(len((target/'fo2-scene-expected.txt').read_text().splitlines()), 9)

    def test_invalid_layout_does_not_write_generated_assets(self):
        original = json.loads((ROOT/'scripts/scenes/derby-puddle.json').read_text())
        bad = []
        for key, value in [('level', 57), ('profile', 0), ('park_ai', 'false'), ('spawns', [])]:
            data = json.loads(json.dumps(original));data[key] = value;bad.append(data)
        for value in (float('nan'), float('inf'), 10001):
            data = json.loads(json.dumps(original));data['spawns'][0]['position'][0] = value;bad.append(data)
        data = json.loads(json.dumps(original));data['spawns'][1] = data['spawns'][0];bad.append(data)
        for data in bad:
            with tempfile.TemporaryDirectory() as folder:
                target = Path(folder);config = target/'config.json';config.write_text(json.dumps(data))
                with self.assertRaises(ValueError):module.prepare_scene(config, target)
                self.assertEqual(list(target.glob('fo2-*')), [])


if __name__ == '__main__':
    unittest.main()
