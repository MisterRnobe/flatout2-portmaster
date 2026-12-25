import unittest
from scripts.ipad4_simulation import measure


class SimulationOnly(unittest.TestCase):
    def test_require_motion_steps_and_no_graphics(self):
        log = '[FO2 FOREST]\n[SIM ONLY] begin pilot=1200\n'
        for i in range(1,41):
            log += f'[FO2 PILOT] local=1 calls={i*100} xyz={i*3},0,0\n'
            log += (f'[SIM ONLY] block={i} loops=99 zero=0 steps=100 pilot=100 ai=700 '
                    'wall=1000000 cpu=600000 update=400000 physics=50000 collision=100000 '
                    'frame=0 world=0 hud=0 effects=0 quads=0 observe=0 present=0 shown=0\n')
        log += '[SIM ONLY] end=complete\n'
        self.assertEqual(measure(log)[1],117)
        for key in ('observe=0','present=0','world=0','shown=0','ai=700','pilot=100 ','block=40'):
            with self.assertRaises(ValueError):
                measure(log.replace(key,key.split('=')[0]+'=9',1))
