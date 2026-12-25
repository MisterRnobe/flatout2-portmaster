import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from scripts.ipad4_profile import gpu_samples


class ProfileTest(unittest.TestCase):
    def test_only_complete_live_samples_in_window(self):
        row = '"PerformanceStatistics" = {"Tiler Utilization %"=0,"Renderer Utilization %"=9,"Device Utilization %"=10}'
        accum = row.replace('Statistics', 'StatisticsAccum')
        log = f'90\n{row}\n100\n{accum}\n{row}\n101\n"PerformanceStatistics" = {{}}\n102\n{row}'
        self.assertEqual(list(gpu_samples(log, 100, 2)), [dict(Tiler=0, Renderer=9, Device=10)])


class GlesRunTest(unittest.TestCase):
    def test_only_complete_rendered_runs(self):
        from scripts.ipad4_gles_profile import blocks, summary

        lines = ['[CPU RACE] begin race=120 uncapped']
        for i in range(1, 17):
            lines.append(f'[CPU RACE] block={i} mode=gles race={120+68*i} frames=60 '
                         f'ms={3000 if i<=8 else 5000} gameCPU=40 renderCPU=20 items=30000 sprites=6000')
        lines.append('[CPU RACE] end=complete cap restored')
        log = '\n'.join(lines)
        result = summary(blocks(log))
        self.assertEqual(result['frames'], 960)
        self.assertEqual(result['fps'], 15)
        self.assertEqual(result['items'], 500)
        for bad in (log.replace('gles', 'cpu', 1), log.replace('complete', 'closed'),
                    log.replace('block=2 ', 'block=1 '), log + log, '\n'.join(lines[1:])):
            with self.assertRaises(ValueError):
                blocks(bad)


class PipelineTest(unittest.TestCase):
    def test_pair_by_id_skip_warmup_and_include_final_present(self):
        from scripts.ipad4_pipeline import DETAIL, GAME, RENDER, SCENE, frames

        lines = ['[CPU RACE] begin race=120 uncapped']
        for i in range(1089):
            if i and i % 68 == 0:
                lines.append(f'[CPU RACE] block={i//68} mode=gles race={120+i} frames=60 '
                             'ms=3000 gameCPU=40 renderCPU=20')
                if i == 1088:
                    lines.append('[CPU RACE] end=complete cap restored')
            for side, stages in [('R', RENDER), ('G', GAME)]:
                fields = ' '.join(f'{key}=0' for key in stages[1:])
                lines.append(f'[PIPE {side}] id={200+i} end={50*i+50} wall=50 cpu=20 '
                             f'queued={50*i+40} other=50 {fields}')
        log = '\n'.join(lines)
        pairs = frames(log)
        self.assertEqual(len(pairs), 960)
        self.assertEqual([pairs[j][0]['id'] for j in (0, 60, -1)], [209, 277, 1288])
        detail = ' '.join(f'{key}=0' for key in SCENE + DETAIL)
        profiled = log.replace('observe=0', f'observe=0 {detail}')
        self.assertEqual(len(frames(profiled)), 960)
        with self.assertRaises(ValueError):
            frames(profiled.replace('surfaces=0', 'surfaces=1'))
        for bad in [log.replace('[PIPE G] id=209 ', ''), log.replace('other=50', 'other=60')]:
            with self.assertRaises(ValueError):
                frames(bad)

    def test_surface_ab_checks_phase_and_balance(self):
        from contextlib import redirect_stdout
        from io import StringIO
        from scripts.ipad4_pipeline import surface_ab

        rows = [(dict(id=i, sparse=mode, surfaces=100 if mode else 700,
                      selection=200, assembly=100, observe=11000, cpu=35000), {})
                for i, mode in enumerate((0, 1, 1, 0))]
        output = StringIO()
        with redirect_stdout(output):
            surface_ab(rows)
        self.assertIn('Visited n=2 surfaces=0.100', output.getvalue())
        with self.assertRaises(ValueError):
            surface_ab(rows[:3])
        rows[0][0]['sparse'] = 1
        with self.assertRaises(ValueError):
            surface_ab(rows)

    def test_mesh_ab_rejects_misaligned_consumer(self):
        from scripts.ipad4_pipeline import mesh_ab
        with self.assertRaises(ValueError):
            mesh_ab([({'id': 1, 'reuse': 1}, {'reuse': 0})])

    def test_mesh_revision_and_header_reuse(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'mesh-check'
            source = Path(__file__).with_name('ipad4_mesh_check.cpp')
            subprocess.run(['c++', '-std=c++17', '-DFO2_GLES2', source, '-o', exe], check=True)
            env = dict(os.environ, FO2_PIPELINE='1')
            env.pop('FO2_MESH_AB', None)
            subprocess.run([exe], env=env, check=True)

    def test_driver_ab_normalizes_by_vertices(self):
        from contextlib import redirect_stdout
        from io import StringIO
        from scripts.ipad4_pipeline import driver_ab
        rows = []
        for i in range(60):
            neon = int(i % 4 in (1, 2))
            rows.append((dict(id=i, neon=neon, posed=200 if neon else 100,
                              skin=100, drivers=110, observe=200, cpu=500), {}))
        output = StringIO()
        with redirect_stdout(output):
            driver_ab(rows)
        self.assertIn('nsPerVertex=500.000', output.getvalue())
        self.assertIn('nsPerVertex=1/1 skin=0/1', output.getvalue())
        rows[0][0]['skin'] = 111
        with self.assertRaises(ValueError):
            driver_ab(rows)

    def test_driver_neon_matches_scalar(self):
        import platform
        if platform.machine() not in ('arm64', 'aarch64'):
            self.skipTest('Host needs NEON')
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'driver-check'
            source = Path(__file__).with_name('ipad4_driver_check.cpp')
            subprocess.run(['c++', '-std=c++17', '-O2', '-ffp-contract=off', '-DFO2_GLES2',
                            source, '-o', exe], check=True)
            subprocess.run([exe], check=True)


class IsolationTest(unittest.TestCase):
    def test_require_complete_verified_replay(self):
        from scripts.ipad4_isolate import samples, summary
        lines = []
        for mode in ('prepare', 'frozen', 'frozen', 'prepare'):
            lines.append('[REPLAY] verified=15')
            for i in range(1, 4):
                lines.append(f'[ISOLATE] mode={mode} loop={i} frames=15 ms={i*150} gameCPU=0 renderCPU=9')
        lines.append('[ISOLATE] end=complete')
        log = '\n'.join(lines)
        result = list(summary(samples(log)))
        self.assertEqual(result[0][1], 90)
        self.assertEqual(result[1][2]['fps'], 50)
        for bad in (log.replace('verified=15', 'verified=14', 1), log.replace('complete', 'failed'),
                    log.replace('mode=frozen', 'mode=prepare', 1), log.replace('gameCPU=0', 'gameCPU=-1')):
            with self.assertRaises(ValueError):
                samples(bad)

    def test_no_draw_both_orders(self):
        from scripts.ipad4_isolate import samples, summary
        for seq in ('GCCGCGGC', 'CGGCGCCG'):
            lines = [f"[CPU RACE] block={i} mode={'gles' if m=='G' else 'cpu'} race={120+68*i} "
                     "frames=60 ms=3000 gameCPU=25 renderCPU=10" for i,m in enumerate(seq, 1)]
            with self.assertRaises(ValueError):
                samples('\n'.join(lines))
            lines.append('[CPU RACE] end=complete')
            self.assertEqual(list(summary(samples('\n'.join(lines))))[0][1], 240)

    def test_raster_ab_requires_same_draws_and_pixel_reference(self):
        from scripts.ipad4_isolate import samples, summary
        log = []
        for i, mode in enumerate(('full', 'pixel', 'pixel', 'full')):
            if mode == 'full':
                log.append('[REPLAY] verified=18')
            else:
                status = 'record' if i == 1 else 'verified'
                log.append(f'[RASTER] pixelCRC={status} frames=18 first=abcdef01')
            for loop in range(1, 10):
                log.append(f'[ISOLATE] mode={mode} loop={loop} frames=18 ms=900 gameCPU=0 renderCPU=20 draws=9000')
        log.append('[ISOLATE] end=complete')
        text = '\n'.join(log)
        self.assertEqual(list(summary(samples(text)))[1][2]['drawsPerFrame'], 500)
        for key in ('draws=9000', 'abcdef01', 'pixelCRC=verified', 'verified=18'):
            with self.assertRaises(ValueError):
                samples(text.replace(key, key+'0', 1))

    def test_draw_ab_checks_issued_calls(self):
        from scripts.ipad4_isolate import samples, summary
        log = []
        for i, mode in enumerate(('full', 'pixel', 'skip', 'skip', 'pixel', 'full')):
            if mode == 'full':
                log.append('[REPLAY] verified=5')
            else:
                status = 'record' if i < 3 else 'verified'
                log.append(f'[RASTER] pixelCRC={status} frames=5 first=abcd mode={mode}')
            issued = 0 if mode == 'skip' else 500
            for loop in range(1, 10):
                log.append(f'[ISOLATE] mode={mode} loop={loop} frames=5 ms=220 gameCPU=0 '
                           f'renderCPU=20 draws=500 issued={issued}')
        log.append('[ISOLATE] end=complete')
        text = '\n'.join(log)
        self.assertEqual(list(summary(samples(text)))[2][2]['drawsPerFrame'], 0)
        with self.assertRaises(ValueError):
            samples(text.replace('issued=0', 'issued=1', 1))

    def test_backend_requires_matching_workloads(self):
        from scripts.ipad4_isolate import samples, summary
        log = []
        modes = ('full', 'resident', 'simple', 'offscreen')
        for i, mode in enumerate(modes + modes[::-1]):
            status = 'record' if i == 2 else 'verified'
            log.append(f'[BACKEND] check={status} mode={mode} frames=4 streamBytes=800')
            uploads = 0 if mode == 'resident' else 8
            shows = 0 if mode == 'offscreen' else 4
            for loop in range(1, 13):
                log.append(f'[BACKEND] mode={mode} loop={loop} frames=4 ms=160 gameCPU=0 renderCPU=20 '
                           f'draws=400 uploads={uploads} bytes={100*uploads} shows={shows}')
        text = '\n'.join(log + ['[BACKEND] end=complete'])
        result = list(summary(samples(text)))
        self.assertEqual(result[0][1], 96)
        self.assertEqual(result[1][2]['bytesPerFrame'], 0)
        for key in ('check=record', 'loop=3', 'shows=0', 'uploads=0', 'bytes=800', 'draws=400', 'end=complete'):
            with self.assertRaises(ValueError):
                samples(text.replace(key, key+'1', 1))

    def test_stream_live_order(self):
        from scripts.ipad4_isolate import samples, summary
        for seq in ('FCCFCFFC', 'CFFCFCCF'):
            log = '\n'.join(f"[CPU RACE] block={i} mode={'full' if m=='F' else 'client'} "
                            f"race={80+68*i} frames=60 ms=3000 gameCPU=25 renderCPU=10"
                            for i,m in enumerate(seq, 1)) + '\n[CPU RACE] end=complete'
            self.assertEqual(list(summary(samples(log)))[0][1], 240)
            with self.assertRaises(ValueError):
                samples(log.replace('race=148', 'race=188'))

    def test_foliage_blocks(self):
        from scripts.ipad4_isolate import samples, summary
        for seq in ('FLLFLFFL', 'LFFLFLLF'):
            log = '\n'.join(f"[CPU RACE] block={i} mode={'full' if m=='F' else 'lite'} "
                            f"race={120+68*i} frames=60 ms=3000 gameCPU=25 renderCPU=10\n"
                            f"[FOLIAGE] block={i} savedQuads={0 if m=='F' else 120}"
                            for i,m in enumerate(seq, 1)) + '\n[CPU RACE] end=complete'
            self.assertEqual({m: s['savedQuadsPerFrame'] for m,n,s in summary(samples(log))},
                             {'full': 0, 'lite': 2})
            with self.assertRaises(ValueError):
                samples(log.replace('savedQuads=0', 'savedQuads=1', 1))

    def test_shader_comparison(self):
        from scripts.ipad4_isolate import samples, summary
        log = ['[SHADER] changed=0 frames=2']
        for i, tag in enumerate('SFFSFSSF'):
            mode = 'stock' if tag == 'S' else 'fast'
            status = 'record' if i == 0 else 'verified'
            log.append(f'[BACKEND] check={status} mode={mode} frames=2 streamBytes=2048')
            for loop in range(1,13):
                log.append(f'[BACKEND] mode={mode} loop={loop} frames=2 ms=100 gameCPU=0 '
                           'renderCPU=20 draws=500 uploads=0 bytes=2048 shows=2')
        text = '\n'.join(log+['[BACKEND] end=complete'])
        self.assertEqual(list(summary(samples(text)))[1][1], 96)
        for key in ('changed=0', 'uploads=0', 'mode=fast', 'check=record', 'draws=500'):
            with self.assertRaises(ValueError):
                samples(text.replace(key, key+'3', 1))
        for seq in ('SFFSFSSF', 'FSSFSFFS'):
            live = '\n'.join(f"[CPU RACE] block={i} mode={'stock' if m=='S' else 'fast'} "
                             f"race={80+68*i} frames=60 ms=3000 gameCPU=25 renderCPU=10"
                             for i,m in enumerate(seq, 1)) + '\n[CPU RACE] end=complete'
            self.assertEqual(list(summary(samples(live)))[0][1], 240)

    def test_shader_rgb_comparison(self):
        import tempfile
        from pathlib import Path
        from scripts.ipad4_shader_compare import analyze
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            (d/'shader-stock-0.rgba').write_bytes(bytes(8))
            (d/'shader-fast-0.rgba').write_bytes(bytes([0,0,0,255,1,9,2,0]))
            self.assertEqual(analyze(d,0,2,1),
                             dict(pixels=2, changed=1, above8=1, maximum=9, mae=2))
            self.assertNotIn('отдельных заездов',(d/'shader-0.html').read_text())
            with self.assertRaises(ValueError):
                analyze(d,0,3,1)

    def test_wall_cost_per_step(self):
        from scripts.ipad4_pipeline import step_costs
        paused = dict(steps=0, physics=0, collision=800)
        self.assertEqual(step_costs([paused]), {})
        rows = [paused, dict(steps=1, physics=1000, collision=2000),
                dict(steps=3, physics=5000, collision=6000)]
        self.assertEqual(step_costs(rows), dict(physics=1.5, collision=2))


class GameCpuBandsTest(unittest.TestCase):
    def test_rank_game_cpu_within_step_counts(self):
        from scripts.ipad4_pipeline import cpu_bands
        pairs = [({'id': i, 'cpu': i, 'steps': i//10}, {'wall': 100-i}) for i in reversed(range(21))]
        bands = [(steps, [g['id'] for g in mid], [g['id'] for g in tail])
                 for steps, mid, tail in cpu_bands(pairs)]
        self.assertEqual(bands, [(None, [8, 9, 10, 11], [19, 20]),
                                 (0, [4, 5], [9]), (1, [14, 15], [19])])
