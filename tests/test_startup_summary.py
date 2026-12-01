import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('startup_summary', Path(__file__).resolve().parents[1]/'scripts/summarize_startup.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class StartupSummaryTest(unittest.TestCase):
    def test_interleaved_surfaces_failed_lock_and_first_present_boundary(self):
        report = module.summarize('''[t+1.000s] [FO2 STARTUP D3D] enter token=7e0050d0 object=00000001 caller=00a01234
[t+1.010s] [FO2 STARTUP D3D] leave token=7e0050d0 object=00000001 result=00000000 bridge_ms=10.000
[t+1.020s] [FO2 STARTUP D3D] enter token=7e0050d0 object=00000002 caller=00a02345
[t+1.030s] [FO2 STARTUP D3D] leave token=7e0050d0 object=00000002 result=8876086c bridge_ms=10.000
[t+2.000s] [FO2 STARTUP D3D] enter token=7e0050e0 object=00000002 caller=00a03456
[t+2.010s] [FO2 STARTUP D3D] leave token=7e0050e0 object=00000002 result=8876086c bridge_ms=10.000
[t+7.010s] [FO2 STARTUP D3D] enter token=7e0050e0 object=00000001 caller=00a04567
[t+7.030s] [FO2 STARTUP D3D] leave token=7e0050e0 object=00000001 result=00000000 bridge_ms=20.000
[FO2 PIPELINE] frame=0 new state 12.34ms vs=1 ps=2
[FO2 STARTUP] first Metal present 8.5 seconds after renderer initialization
[FO2 PIPELINE] frame=0 new state 999.0ms vs=1 ps=2
''')
        self.assertEqual(report['first_present_renderer_seconds'], 8.5)
        self.assertEqual(report['logged_slow_frame_zero_pipeline_ms'], 12.34)
        self.assertEqual(len(report['surface_bridge_calls']), 4)
        self.assertEqual(report['surface_guest_intervals'], [{'object': '00000001', 'lock_caller': '00a01234', 'unlock_caller': '00a04567', 'guest_interval_seconds': 6.0}])
        self.assertEqual(report['unpaired_surface_entries'], 0)

    def test_sparse_old_logs_are_not_fabricated_surface_measurements(self):
        report = module.summarize('[t+0.7s] [NFSU2] D3D9 COM kind=5 method=13\n[t+7.1s] [NFSU2] D3D9 COM kind=5 method=14\n')
        self.assertIsNone(report['first_present_renderer_seconds'])
        self.assertEqual(report['surface_guest_intervals'], [])
        self.assertEqual(report['largest_sparse_log_gaps'][0]['seconds'], 6.4)

    def test_overlapping_locks_pair_cpu_only_on_same_host_thread(self):
        report = module.summarize('''[t+1.0s] [FO2 STARTUP D3D] enter token=7e0050d0 object=01 caller=dead0000 thread=1 cpu_us=20 lifted=00A00100,00400200
[t+1.1s] [AS2 LOCK] surface 01 2048x1024 fmt=32 flags=800 rect=-1,-1--1,-1
[t+1.2s] [FO2 STARTUP D3D] leave token=7e0050d0 object=01 result=0 bridge_ms=200 thread=1 cpu_us=100
[t+2.0s] [FO2 STARTUP D3D] enter token=7e0050d0 object=02 thread=2
[t+2.1s] [FO2 STARTUP D3D] leave token=7e0050d0 object=02 result=0 bridge_ms=100 thread=2 cpu_us=10
[t+3.2s] [FO2 STARTUP D3D] enter token=7e0050e0 object=01 thread=1 cpu_us=1000100
[t+3.3s] [FO2 STARTUP D3D] leave token=7e0050e0 object=01 result=0 bridge_ms=100 thread=1
[t+4.2s] [FO2 STARTUP D3D] enter token=7e0050e0 object=02 thread=1 cpu_us=2000000
[t+4.3s] [FO2 STARTUP D3D] leave token=7e0050e0 object=02 result=0 bridge_ms=100 thread=1''')
        spans = {s['object']: s for s in report['surface_guest_intervals']}
        self.assertEqual(report['surface_interval_union_seconds'], 3.0)
        self.assertEqual(spans['01']['host_thread_cpu_seconds'], 1.0)
        self.assertEqual(spans['01']['surface']['height'], 1024)
        self.assertEqual(spans['01']['lock_lifted_callers'], ['00A00100', '00400200'])
        self.assertNotIn('host_thread_cpu_seconds', spans['02'])

if __name__ == '__main__':
    unittest.main()
