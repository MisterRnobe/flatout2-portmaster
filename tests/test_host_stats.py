from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class HostStats(unittest.TestCase):
    def test_producer_restart_and_presentation(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'host_stats'
            subprocess.run(['c++', '-std=c++17', '-O2', '-pthread', 'tests/host_stats_check.cpp',
                            'runtime/host/thread_stats.cpp', 'runtime/host/frame_stats.cpp',
                            '-o', exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True, timeout=15)
