import unittest

from scripts.ipad4_observe_ab import events, HEADER, samples, trace


class ObserveTest(unittest.TestCase):
    def test_broken_trace(self):
        for blob in (b'', HEADER.pack(1, 160, 0), HEADER.pack(1, 160, 0)+HEADER.pack(3, 0, 0)):
            with self.assertRaises(ValueError):
                trace(blob)
        for blob in (b'x', HEADER.pack(4, 500, 4)+b'abc'):
            with self.assertRaises(ValueError):
                list(events(blob))

    def test_boundary_reports_previous_frame(self):
        lines = """[PIPE G] id=656 observe=14352
[PIPE R] id=656
[OBS AB] frame=225 mode=1 material=3/4 mesh=5/10 pose=0/6 errors=0
[PIPE G] id=657 observe=13271"""
        self.assertEqual(samples(lines)[225][0]['observe'],14352)
        for bad in (lines+lines, lines.replace('mode=1','mode=0'),
                    lines.replace('3/4','5/4'), lines.replace('errors=0','errors=1')):
            with self.assertRaises(ValueError):
                samples(bad)
