import unittest

from scripts.ipad4_profile import gpu_samples


class ProfileTest(unittest.TestCase):
    def test_only_complete_live_samples_in_window(self):
        row = '"PerformanceStatistics" = {"Tiler Utilization %"=0,"Renderer Utilization %"=9,"Device Utilization %"=10}'
        accum = row.replace('Statistics', 'StatisticsAccum')
        log = f'90\n{row}\n100\n{accum}\n{row}\n101\n"PerformanceStatistics" = {{}}\n102\n{row}'
        self.assertEqual(list(gpu_samples(log, 100, 2)), [dict(Tiler=0, Renderer=9, Device=10)])
