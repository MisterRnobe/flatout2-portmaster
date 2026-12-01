import os
import struct
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class RTSceneLauncherTest(unittest.TestCase):
    def reference_archive(self, target):
        source = ROOT/'gamedata/data.bfs'
        if not source.exists(): self.skipTest('Scene launcher integration needs the local reference asset')
        with source.open('rb') as stream:
            h = struct.unpack('<6I', stream.read(24));assets=[]
            for index in [3071,4389]:
                stream.seek(h[5]+index*24)
                entry = list(struct.unpack('<6I', stream.read(24)));stream.seek(entry[1]);payload = stream.read(entry[3]);assets.append((index,entry,payload))
        offset = (24+4390*24+2047)//2048*2048
        with target.open('wb') as stream:
            stream.write(struct.pack('<6I', 0x31736662, h[1], offset, 4390, h[4], 24))
            for index,entry,payload in assets:
                entry[1] = offset
                stream.seek(24+index*24);stream.write(struct.pack('<6I', *entry))
                stream.seek(offset);stream.write(payload);offset+=len(payload)

    def launch(self, args=(), result=0, snapshot=True, water_result=0, dedicated=False, gain=None, replacement=None, scene=None, bad_scene=False):
        with tempfile.TemporaryDirectory(prefix='fo2-rt-launcher-') as temp:
            root = Path(temp)
            for name in ['TestMetalWater.command', 'TestMetal.command', 'TestMetalRTRace.command']:
                shutil.copy2(ROOT/name, root/name)
            (root/'scripts').mkdir()
            for name in ['reflection_mode.sh', 'prepare_test_scenario.py', 'prepare_scene.py']:
                shutil.copy2(ROOT/'scripts'/name, root/'scripts'/name)
            (root/'scripts/scenes').mkdir()
            shutil.copy2(ROOT/'scripts/scenes/derby-puddle.json', root/'scripts/scenes/derby-puddle.json')
            if bad_scene: (root/'scripts/scenes/derby-puddle.json').write_text('{"level":57}')
            if dedicated or '--auto-race' in args:
                (root/'gamedata/Savegame').mkdir(parents=True)
                (root/'gamedata/Savegame/profile').write_text('original')
                for name in ['FlatOut2.exe', 'd3dx9_30.dll', 'filesystem', 'data.bfs', 'zoom_platform.bfs']:
                    (root/'gamedata'/name).write_text(name)
            if dedicated and scene != '' and not bad_scene: self.reference_archive(root/'gamedata/data.bfs')
            archive_before = (root/'gamedata/data.bfs').read_bytes() if (root/'gamedata/data.bfs').exists() else None
            # The agent sandbox denies /dev/fd process substitution. Capture
            # output with subprocess instead; exercise the actual launch logic.
            common = root/'TestMetal.command'
            common.write_text('\n'.join(line for line in common.read_text().splitlines()
                                        if not line.startswith('exec > >(tee '))+'\n')
            binary = root/'work/metal/fo2-metal'
            binary.parent.mkdir(parents=True)
            binary.write_text('''#!/bin/bash
if [[ "$1" == --metal-check ]]; then
    [[ "${FO2_REFLECTION_MODE:-}" == ssr && "${FO2_RT_WATER:-}" == 0 ]] || exit 10
fi
if [[ "${2:-}" == --check-runtime && -n "${FO2_TEST_SCENE:-}" ]]; then exit 8; fi
if [[ "$1" == --metal-check-raytracing-water ]]; then
    echo "$1" >> "$FO2_FAKE_LOG"
    exit "$FO2_FAKE_WATER_RESULT"
fi
if [[ "$1" == --metal-check-raytracing-scene ]]; then
    echo "scene:$2" >> "$FO2_FAKE_LOG"
    exit "$FO2_FAKE_RT_RESULT"
fi
echo "$1" >> "$FO2_FAKE_LOG"
''')
            binary.chmod(0o755)
            play = root/'PlayMetal.command'
            play.write_text('#!/bin/bash\necho "play:$FO2_TEST_SCENARIO:$FO2_DEBUG_VIEW" >> "$FO2_FAKE_LOG"\necho "live:$FO2_RT_LIVE_DIAGNOSTIC" >> "$FO2_FAKE_LOG"\necho "water:$FO2_RT_WATER" >> "$FO2_FAKE_LOG"\n'
                            'echo "level:${FO2_TEST_LEVEL:-manual}" >> "$FO2_FAKE_LOG"\n'
                            'echo "replacement:${FO2_WATER_REPLACE_REFLECTION:-0}" >> "$FO2_FAKE_LOG"\n'
                            'echo "mode:${FO2_REFLECTION_MODE:-legacy}" >> "$FO2_FAKE_LOG"\n'
                            'echo "layout:${FO2_TEST_SCENE:-off}" >> "$FO2_FAKE_LOG"\n'
                            'echo "gain:${FO2_WATER_REFLECTION_GAIN:-1}" >> "$FO2_FAKE_LOG"\n'
                            'if [[ "$FO2_TEST_SCENARIO" == auto-race ]]; then\n'
                            '  [[ "$FO2_GAME_DIR" -ef "$FO2_METAL_SESSION_DIR/gamedata" ]] || exit 9\n'
                            '  echo changed > "$FO2_GAME_DIR/Savegame/profile"\nfi\n')
            play.chmod(0o755)
            if snapshot:
                snapshot_scene = root/'work/metal/runs/old run/rt-view-scene'
                snapshot_scene.mkdir(parents=True)
                (snapshot_scene/'scene.json').write_text('{}')
            env = dict(os.environ, FO2_FAKE_LOG=str(root/'calls'), FO2_FAKE_RT_RESULT=str(result), FO2_FAKE_WATER_RESULT=str(water_result), FO2_WATER_PHYSICS_TRACE='0')
            for name in ['FO2_RT_SCENE_DIR', 'FO2_METAL_SESSION_DIR', 'FO2_MEMORY_CHECK', 'FO2_TEST_SCENE_FILE']:
                env.pop(name, None)
            if scene is None: env.pop('FO2_TEST_SCENE', None)
            else: env['FO2_TEST_SCENE'] = scene
            if replacement is None: env.pop('FO2_WATER_REPLACE_REFLECTION', None)
            else: env['FO2_WATER_REPLACE_REFLECTION'] = str(replacement)
            if gain is None: env.pop('FO2_WATER_REFLECTION_GAIN', None)
            else: env['FO2_WATER_REFLECTION_GAIN'] = str(gain)
            run = subprocess.run(['bash', str(root/('TestMetalRTRace.command' if dedicated else 'TestMetalWater.command')), *args], env=env,
                                 capture_output=True, text=True, timeout=30)
            if not bad_scene: self.assertTrue((root/'calls').exists(), run.stdout+run.stderr)
            if dedicated or '--auto-race' in args:
                self.assertEqual((root/'gamedata/Savegame/profile').read_text(), 'original')
                self.assertEqual((root/'gamedata/data.bfs').read_bytes(), archive_before)
            return run, (root/'calls').read_text() if (root/'calls').exists() else ''

    def test_stone_skipping_and_explicit_modes(self):
        for args, mode in [((), 'rt'), (('--mode', 'standard'), 'standard'), (('--mode', 'ssr'), 'ssr')]:
            run, calls = self.launch(('--stone-skipping', *args), dedicated=True, bad_scene=True)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            self.assertIn('level:stone-skipping', calls)
            self.assertIn('layout:stone-skipping', calls)
            self.assertIn('mode:'+mode, calls)
            self.assertIn('water:'+('1' if mode=='rt' else '0'), calls)

    def test_benchmark_modes(self):
        for mode in ('standard', 'ssr', 'rt'):
            with self.subTest(mode=mode):
                run, calls = self.launch(('--derby', '--mode', mode), dedicated=True)
                self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
                self.assertIn('play:auto-race:'+('off' if mode=='standard' else 'ssr'), calls)
                self.assertIn('water:'+('1' if mode=='rt' else '0'), calls)
                self.assertIn('mode:'+mode, calls)
                self.assertIn('layout:derby-puddle', calls)

    def test_dedicated_race_uses_rt_and_isolated_derby(self):
        run, calls = self.launch(dedicated=True)
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('play:auto-race:ssr', calls)
        self.assertIn('level:water-derby', calls)
        self.assertIn('water:1', calls)
        self.assertIn('gain:1', calls)
        self.assertIn('replacement:1', calls)
        self.assertIn('layout:derby-puddle', calls)
        self.assertIn('--metal-check-raytracing-water', calls)

    def test_dedicated_race_allows_explicit_diagnostic_gain(self):
        run, calls = self.launch(('--derby',), dedicated=True, gain=4)
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('gain:4', calls)
        run, calls = self.launch()
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('gain:1', calls)

    def test_replacement_opt_out_and_manual_default(self):
        for dedicated in (False, True):
            run, calls = self.launch(dedicated=dedicated, replacement=0 if dedicated else None)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            self.assertIn('replacement:0', calls)

    def test_invalid_scene_stops_before_preflight_or_gameplay(self):
        run, calls = self.launch(('--derby',), dedicated=True, bad_scene=True)
        self.assertNotEqual(run.returncode, 0)
        self.assertEqual(calls, '')
        self.assertIn('Scene requires Derby Bowl 2', run.stdout+run.stderr)

    def test_scene_bootstrap_can_be_explicitly_disabled(self):
        run, calls = self.launch(dedicated=True, scene='')
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('layout:off', calls)

    def test_automatic_race_preserves_mask_and_rt_fallback(self):
        run, calls = self.launch(('--auto-race', '--rt-water', '--mask'), water_result=77)
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('play:auto-race:ssr-mask', calls)
        self.assertIn('level:water-derby', calls)
        self.assertIn('water:0', calls)

    def test_water_mode_preflight_and_fallback(self):
        for result in (0, 77, 1):
            run, calls = self.launch(('--rt-water', '--no-rt-scene'), water_result=result)
            self.assertIn('--metal-check-raytracing-water', calls)
            if result == 1:
                self.assertEqual(run.returncode, 1)
                self.assertNotIn('play:', calls)
            else:
                self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
                self.assertIn('water:'+('1' if result == 0 else '0'), calls)
                self.assertIn('live:0', calls)
                self.assertIn('play:manual:ssr', calls)

    def test_default_auto_scene_keeps_manual_gameplay(self):
        run, calls = self.launch()
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('old run/rt-view-scene', calls)
        self.assertIn('play:manual:ssr', calls)
        self.assertIn('live:1', calls)

    def test_live_diagnostic_can_be_disabled(self):
        run, calls = self.launch(('--no-rt-live',))
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('live:0', calls)

    def test_skip_unsupported_and_absent_snapshot(self):
        for args, result, snapshot in [((), 77, True), (('--no-rt-scene',), 1, True), ((), 0, False)]:
            run, calls = self.launch(args, result, snapshot)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            self.assertIn('play:manual:ssr', calls)
            if args or not snapshot:
                self.assertNotIn('scene:', calls)

    def test_real_error_stops_before_gameplay(self):
        run, calls = self.launch(result=1)
        self.assertEqual(run.returncode, 1)
        self.assertNotIn('play:', calls)

    def test_explicit_path_and_combined_flags(self):
        run, calls = self.launch(('--mask', '--rt-check', '--rt-scene', '/tmp/prepared scene'))
        self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
        self.assertIn('scene:/tmp/prepared scene', calls)
        self.assertIn('--metal-check-raytracing\n', calls)
        self.assertIn('play:manual:ssr-mask', calls)


if __name__ == '__main__':
    unittest.main()
