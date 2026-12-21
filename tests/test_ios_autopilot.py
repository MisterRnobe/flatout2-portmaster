import argparse
import contextlib
import io
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from ios_graphics_options import add_graphics_options, graphics_arguments, pilot_motion


class Autopilot(unittest.TestCase):
    def test_isolated_opt_in(self):
        parser = argparse.ArgumentParser()
        add_graphics_options(parser)
        self.assertEqual(graphics_arguments(parser, parser.parse_args([]), 'race'), [])
        args = parser.parse_args(['--autopilot', '--benchmark'])
        self.assertEqual(graphics_arguments(parser, args, 'race'), ['--ios-autopilot', '--ios-benchmark'])
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            graphics_arguments(parser, parser.parse_args(['--autopilot']), 'play')

    def test_motion_requires_local_bot_at_work(self):
        ready = '[FO2 SCENARIO] ready frame=2100\n'
        drive = ''.join(f'[FO2 PILOT] local=1 calls={n*200+1} xyz={n*30},5,0 gas=1 brake=0 steer={turn}\n'
                        for n, turn in enumerate((0, .1, -.2)))
        self.assertEqual(pilot_motion(ready + drive)['displacement_m'], 60)
        for log in (drive + ready, drive.replace('60,5', '20,5'), drive.replace('local=1', 'local=2'),
                    drive.replace('gas=1', 'gas=0'), drive.replace('60,5', 'nan,5'),
                    drive.replace('0.1', '0').replace('-0.2', '0')):
            self.assertIsNone(pilot_motion(ready + log if ready not in log else log))


if __name__ == '__main__':
    unittest.main()
