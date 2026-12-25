import unittest

from scripts.ipad4_isolate import samples, summary


class BakedReplayTest(unittest.TestCase):
    def setUp(self):
        lines = []
        for i, mode in enumerate(('fast', 'resident', 'baked', 'baked', 'resident', 'fast')):
            if i in (1, 3):
                lines.extend(f'[BAKE] frame={f} calls=50 draws=20 valid=1' for f in range(2))
            lines.extend(f'[BAKE] mode={mode} loop={n} frames=8 ms=250 renderCPU=10 draws=160 shows=8'
                         for n in range(1, 7))
        self.log = '\n'.join(lines + ['[BACKEND] end=complete'])

    def test_summary(self):
        rows = list(summary(samples(self.log)))
        self.assertEqual(rows[-1], ('baked', 96, dict(fps=32, ms=31.25, renderCPU=10, drawsPerFrame=20)))

    def test_incomplete_or_different_work(self):
        for old, new in [('complete', 'failed'), ('valid=1', 'valid=0'), ('shows=8', 'shows=7'),
                         ('draws=160', 'draws=159'), ('mode=baked', 'mode=fast')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                samples(self.log.replace(old, new, 1))


class RendererLimitsTest(unittest.TestCase):
    def setUp(self):
        order = ['base', 'off', 'half', 'flat', 'thin']
        lines = []
        for mode in order + order[::-1]:
            if mode == 'half':
                lines.append('[LIMIT] target=960x540 half=480x270')
            shows = 0 if mode == 'off' else 8
            draws = 11 if mode == 'thin' else 21
            crc = 0 if mode == 'off' else order.index(mode)
            lines.extend(f'[LIMIT] check={mode} frame={i} crc={crc}{i} draws={draws} total=21'
                         for i in range(2))
            lines.extend(f'[LIMIT] mode={mode} loop={n} frames=8 ms=200 renderCPU=10 draws={8*draws} shows={shows}'
                         for n in range(1, 7))
        self.log = '\n'.join(lines + ['[BACKEND] end=complete'])

    def test_summary(self):
        rows = list(summary(samples(self.log)))
        self.assertEqual(len(rows), 5)
        self.assertEqual(rows[-1], ('thin', 96, dict(fps=40, ms=25, renderCPU=10, drawsPerFrame=11)))

    def test_reject_bad_samples(self):
        for old, new in [('complete', 'failed'), ('480x270', '960x540'), ('shows=0', 'shows=8'),
                         ('draws=88', 'draws=168'), ('crc=00', 'crc=99'), ('loop=5', 'loop=3')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                samples(self.log.replace(old, new, 1))


class ShaderStageTest(unittest.TestCase):
    def test_matching_passes(self):
        order = ['stock', 'grey', 'single', 'alpha', 'light', 'detail']
        lines = []
        for mode in order + order[::-1]:
            for i in range(2):
                lines.append(f'[STAGE] mode={mode} i={i} directional=0 fog=0 terrain=0')
                lines.append(f'[LIMIT] check={mode} frame={i} crc={i} draws=12 total=12')
            lines.extend(f'[LIMIT] mode={mode} loop={n} frames=8 ms=200 renderCPU=10 draws=96 shows=8'
                         for n in range(1, 7))
        log = '\n'.join(lines + ['[BACKEND] end=complete'])
        self.assertEqual(len(samples(log)), 72)
        for key in ['crc=0', 'fog=0', 'draws=12']:
            with self.assertRaises(ValueError):
                samples(log.replace(key, key+'9', 1))


class EffectSplitTest(unittest.TestCase):
    def test_removed_draws(self):
        order = ['stock', 'test', 'blend', 'plants', 'hud', 'particles']
        lines = []
        for mode in order + order[::-1]:
            draws = 12 - dict(plants=3, hud=4, particles=1).get(mode, 0)
            for i in range(2):
                lines.append(f'[EFFECT] mode={mode} i={i} test=6 blend=7 plants=3 hud=4 particles=1')
                lines.append(f'[LIMIT] check={mode} frame={i} crc={i} draws={draws} total=12')
            lines.extend(f'[LIMIT] mode={mode} loop={n} frames=8 ms=200 renderCPU=10 draws={8*draws} shows=8'
                         for n in range(1, 7))
        log = '\n'.join(lines + ['[BACKEND] end=complete'])
        self.assertEqual(len(samples(log)), 72)
        for key in ['particles=1', 'draws=88', 'test=6', 'draws=9']:
            with self.assertRaises(ValueError):
                samples(log.replace(key, key+'9', 1))


class DiscardSplitTest(unittest.TestCase):
    def test_partition_and_draws(self):
        order = ['stock', 'hudtest', 'planttest', 'other', 'test']
        lines = []
        for mode in order + order[::-1]:
            for i in range(2):
                lines.append(f'[EFFECT] mode={mode} i={i} hudtest=1 planttest=3 other=2 test=6')
                lines.append(f'[LIMIT] check={mode} frame={i} crc={i} draws=12 total=12')
            lines.extend(f'[LIMIT] mode={mode} loop={n} frames=8 ms=200 renderCPU=10 draws=96 shows=8'
                         for n in range(1, 7))
        log = '\n'.join(lines + ['[BACKEND] end=complete'])
        self.assertEqual(len(samples(log)), 60)
        for bad in (log.replace('other=2', 'other=3'), log.replace('draws=12', 'draws=11', 1),
                    log.replace('hudtest=1 planttest=3', 'hudtest=2 planttest=2', 1)):
            with self.assertRaises(ValueError):
                samples(bad)


class BlendMaskTest(unittest.TestCase):
    def test_selected_masks(self):
        order = ['stock', 'maskhud', 'maskworld', 'both']
        lines = []
        for mode in order + order[::-1]:
            for i in range(2):
                lines.append(f'[EFFECT] mode={mode} i={i} maskhud=1 maskworld=2 both=3 masked={order.index(mode)} test=7')
                lines.append(f'[LIMIT] check={mode} frame={i} crc={i} draws=12 total=12')
            lines.extend(f'[LIMIT] mode={mode} loop={n} frames=8 ms=200 renderCPU=10 draws=96 shows=8'
                         for n in range(1, 7))
        log = '\n'.join(lines + ['[BACKEND] end=complete'])
        self.assertEqual(len(samples(log)), 48)
        for bad in (log.replace('both=3', 'both=4'), log.replace('masked=1', 'masked=0', 1),
                    log.replace('test=7', 'test=2')):
            with self.assertRaises(ValueError):
                samples(bad)
