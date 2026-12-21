"""Exercise the session without the guest SDK or any graphics framework."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SessionLifecycle(unittest.TestCase):
    def test_queue_and_window(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'session'
            subprocess.run(['c++', '-std=c++17', '-O2', '-pthread', 'tests/session_lifecycle_check.cpp',
                            'runtime/guest/session.cpp', 'runtime/host/display.cpp', 'runtime/host/thread_stats.cpp',
                            '-o', exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True, timeout=15)
