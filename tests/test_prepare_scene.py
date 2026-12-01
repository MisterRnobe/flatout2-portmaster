import importlib.util
import hashlib
import struct
import zlib
import os
from unittest import mock
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('scene_prepare', ROOT/'scripts/prepare_scene.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class PrepareSceneTest(unittest.TestCase):
    def test_actual_binary_stage_changes_only_eight_pose_records(self):
        source = ROOT/'gamedata/data.bfs'
        if not source.exists(): self.skipTest('Needs local reference stage')
        with source.open('rb') as stream:
            h=struct.unpack('<6I',stream.read(24));stream.seek(h[5]+3071*24)
            entry=struct.unpack('<6I',stream.read(24));stream.seek(entry[1]);original=zlib.decompress(stream.read(entry[3]))
        self.assertEqual(hashlib.sha256(original).hexdigest(), module.COMPILED_REFERENCE_SHA)
        scene=json.loads((ROOT/'scripts/scenes/derby-puddle.json').read_text())
        patched=module.compiled_scene_payload(original,scene['spawns'])
        begin=module.COMPILED_GRID_OFFSET;end=begin+8*48
        self.assertEqual(patched[:begin],original[:begin]);self.assertEqual(patched[end:],original[end:])
        for i,spawn in enumerate(scene['spawns']):
            pose=struct.unpack_from('<12f',patched,begin+i*48)
            self.assertEqual(list(pose[:3]),spawn['position'])
            self.assertAlmostEqual(sum(v*v for v in pose[3:6]),1,places=6)
        self.assertEqual(module.compiled_scene_payload(patched,scene['spawns']),patched)
        bad=bytearray(original);bad[100]^=1
        with self.assertRaises(ValueError):module.compiled_scene_payload(bad,scene['spawns'])

    def test_native_profile_callback_and_validated_grid(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            with mock.patch.object(module, 'patch_startpoints', return_value={'index': 4389}), mock.patch.object(module, 'install_compiled_grid', return_value={'index': 3071}):
                module.prepare_scene(ROOT/'scripts/scenes/derby-puddle.json', target)
            frontend = (target/'fo2-scene-frontend.lua').read_text()
            grid = (target/'fo2-scene-grid.lua').read_text()
            self.assertIn('CommandLine["-profilenr"]="1"', frontend)
            self.assertIn('originalProfileLoad(slot,function()', frontend)
            self.assertIn('ProfileLoad=originalProfileLoad', frontend)
            self.assertNotIn('Settings.Dev', frontend)
            # Native scene physics applies the idle rule. The frontend Settings
            # proxy is not safe to write during the profile-loading callback.
            self.assertNotIn('Settings.GlobalRules', frontend)
            self.assertEqual((target/'fo2-scene-ai.txt').read_text().strip(), '1')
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


class ArchivePatchTest(unittest.TestCase):
    def fixture(self, path, payload):
        packed = zlib.compress(payload)
        header = struct.pack('<6I', 0x31736662, 1, 2048, 1, 997, 24)
        entry = struct.pack('<6I', 1, 2048, len(payload), len(packed), 0, 12345)
        path.write_bytes(header+entry+bytes(2048-48)+packed)

    def test_bounded_append_preserves_source_and_unrelated_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder)/'source.bfs';target = Path(folder)/'target.bfs'
            original = b'Count = 8\nStartpoints = {}\n';self.fixture(source, original)
            before = source.read_bytes();target.write_bytes(before)
            new = b'Count = 8\nStartpoints = {[1]={Position={1,2,3}}}\n'
            result = module.patch_startpoints(target, new, source_archive=source, index=0, reference_sha=hashlib.sha256(original).hexdigest())
            after = target.read_bytes();record = struct.unpack_from('<6I', after, 24)
            self.assertEqual(source.read_bytes(), before)
            self.assertEqual(after[:24], before[:24])
            self.assertEqual(after[48:len(before)], before[48:])
            self.assertEqual(record[4:], (0, 12345))
            self.assertEqual(record[1] % 2048, 0)
            self.assertEqual(zlib.decompress(after[record[1]:record[1]+record[3]]), new)
            self.assertEqual(result['installed_sha'], hashlib.sha256(new).hexdigest())
            size = target.stat().st_size
            module.patch_startpoints(target, new, index=0, reference_sha=hashlib.sha256(original).hexdigest())
            self.assertEqual(target.stat().st_size, size)

    def test_unknown_reference_source_alias_and_hardlink_are_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder)/'source.bfs';self.fixture(source, b'original')
            before = source.read_bytes()
            with self.assertRaises(ValueError):module.patch_startpoints(source, b'new', index=0, reference_sha='bad')
            with self.assertRaises(ValueError):module.patch_startpoints(source, b'new', index=0, source_archive=source)
            hardlink = Path(folder)/'hardlink.bfs';os.link(source, hardlink)
            with self.assertRaises(ValueError):module.patch_startpoints(hardlink, b'new', index=0)
            self.assertEqual(source.read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
