import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from frame_profile import summarize_frames


def timing(frame, wall=10000, racing=1):
    return (f'[FO2 GPU TIME] frame={frame} submission=2 ns=2000000\n'
            f'[FO2 GAME TIME] frame={frame} wall={wall} cpu=5400 pace=3000\n'
            f'[FO2 RENDER TIME] frame={frame} racing={racing} cpu=2100 drawable=80 slot=100 '
            'submissions=2 width=960 height=540\n'
            f'[FO2 GPU TIME] frame={frame} submission=1 ns=1200000\n')


class FrameProfileTest(unittest.TestCase):
    def test_transition_drawable_and_next_interval(self):
        transition = timing(131, racing=0).replace('drawable=80', 'drawable=1009349 layer=1 acquired=0')
        text = (timing(130) + transition + timing(132, wall=1011915) +
                '[FO2 CAPTURE TIME] frame=130 us=120000\n'
                '[FO2 CAPTURE TIME] frame=132 us=132000\n')
        report = summarize_frames(text, 10, (960, 540))
        self.assertEqual(report['samples'], 1)
        self.assertEqual(report['capture'], dict(total=2, measured_ms={132: 132.0}, next_wall_ms={132: None}))
        presentation = report['presentation']
        self.assertEqual(presentation['attempts'], 2)
        self.assertEqual(presentation['missed'], 1)
        self.assertEqual(presentation['unknown'], 1)
        self.assertEqual(presentation['stalls'], [dict(frame=131, racing=False,
                         wait_ms=1009.349, acquired=0, capture_ms=None, next_wall_ms=1011.915)])

    def test_drawable_without_gpu_completion(self):
        text = timing(150).replace('drawable=80', 'drawable=25000 layer=1 acquired=1')
        text = text.split('[FO2 GPU TIME] frame=150 submission=1')[0]
        text += '[FO2 CAPTURE TIME] frame=150 us=142000\n'
        text += timing(151).replace('drawable=80', 'drawable=0 layer=0 acquired=0')
        report = summarize_frames(text, 10, (960, 540))
        self.assertEqual(report['capture']['next_wall_ms'], {150: 10.0})
        self.assertEqual(report['presentation']['attempts'], 1)
        self.assertEqual(report['presentation']['missed'], 0)
        self.assertEqual(report['presentation']['stalls'][0]['capture_ms'], 142)

    def test_hdr_counts_and_totals_per_frame(self):
        text = timing(150) + timing(160) + timing(170)
        for frame, names in [(150, ['hdr-masks', 'hdr-color', 'hdr-material']),
                             (160, ['hdr-color', 'hdr-masks']), (170, ['hdr-masks'])]:
            for name in names:
                text += (f'[FO2 PASS TIME] frame={frame} submission=1 '
                         f'vertex=100000 fragment=250000 name={name}\n')
        passes = summarize_frames(text, 10, (960, 540))['passes']
        self.assertEqual(passes['hdr']['frames'], 3)
        self.assertEqual(passes['hdr']['encoders'], dict(median=2, p95=3))
        self.assertEqual(passes['hdr']['fragment'], dict(median=.5, p95=.75))
        self.assertEqual(passes['hdr-material']['frames'], 1)

    def test_passes(self):
        text = timing(130) + timing(140) + timing(150, racing=0)
        for frame in (130, 140, 150):
            for submission in (1, 2):
                text += (f'[FO2 PASS TIME] frame={frame} submission={submission} '
                         'vertex=100000 fragment=250000 name=scene draw\n')
        report = summarize_frames(text, 10, (960, 540))
        stats = report['passes']['scene draw']
        self.assertEqual(stats['frames'], 1)
        self.assertEqual(stats['vertex']['median'], .2)
        self.assertEqual(stats['fragment']['p95'], .5)

    def test_async_submissions_and_warmup(self):
        text = timing(130) + timing(131) + timing(132, 30000) + timing(133, racing=0)
        report = summarize_frames(text, 10, (960, 540))
        self.assertEqual(report['eligible'], 2)
        self.assertEqual(report['samples'], 2)
        self.assertEqual(report['gpu']['median'], 3.2)
        self.assertEqual(report['wall']['median'], 20)
        self.assertEqual(report['wall']['p95'], 30)
        self.assertEqual(report['fps'], 50)
        self.assertEqual(report['slowest']['frame'], 132)
        self.assertEqual(report['over25ms'], 1)
        self.assertEqual(report['render']['mean'], 2.1)
        self.assertEqual(report['game']['median'], 5.4)
        self.assertEqual(report['pace']['median'], 3)
        self.assertEqual(report['drawable']['median'], .08)
        self.assertEqual(report['slot']['median'], .1)

    def test_missing_and_mislabeled_samples(self):
        text = timing(200).split('[FO2 GPU TIME] frame=200 submission=1')[0]
        report = summarize_frames(text + timing(201).replace('GAME TIME', 'OTHER'), 0, (960, 540))
        self.assertEqual(report['samples'], 0)
        self.assertEqual(report['eligible'], 2)
        with self.assertRaises(ValueError):
            summarize_frames(timing(200) * 2, 0, (960, 540))
        with self.assertRaises(ValueError):
            summarize_frames(timing(200), 0, (1920, 1080))

    def test_nearest_rank_p95(self):
        text = ''.join(timing(i, 1000*i) for i in range(1, 21))
        self.assertEqual(summarize_frames(text, 0, (960, 540), warmup=0)['wall']['p95'], 19)

    def test_physics_log_starts_at_second_present(self):
        text = '[FF] 50.00 0\n[FF] 10.00 1\n[FF] 20.00 2\n'
        report = summarize_frames(text, 1, (960, 540), warmup=1)
        self.assertEqual(report['physics'], dict(intervals=2, hz=100, single=1))
