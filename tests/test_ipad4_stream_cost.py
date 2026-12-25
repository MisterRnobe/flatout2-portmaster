from scripts.ipad4_stream_cost import parse
from pathlib import Path
import tempfile
import subprocess
import unittest


class StreamTest(unittest.TestCase):
    def test_validate_pairs(self):
        log = """[PIPE G] id=12 meshes=1000
[STREAM COST] frame=160 path=M calls=2 comparisons=1 equal=1 bytes=1024 total=12000 compare=9200 empty=150
[STREAM COST] frame=160 path=R calls=0 comparisons=0 equal=0 bytes=0 total=0 compare=0 empty=0
[STREAM ARM] frame=640 slot=2 size=4096 ns=2500
[STREAM WATCH] frame=641 slot=2 size=4096 write=1 changed=0 restore=2100"""
        costs,watches = parse(log)
        self.assertEqual(costs[160]['game']['id'],12)
        self.assertEqual(watches[0]['arm'],2500)
        for invalid in (log.replace('path=R','path=M'),log.replace('equal=1','equal=2'),
                        log.replace('frame=641','frame=642'),log.split('[STREAM WATCH]')[0]):
            with self.assertRaises(ValueError):
                parse(invalid)

    def test_stream_profile(self):
        with tempfile.TemporaryDirectory() as work:
            binary=Path(work)/'stream'
            subprocess.run(['clang++','-std=c++17','-O2','-DFO2_GLES2','-DFO2_STREAM_COST',
                            Path(__file__).with_name('ipad4_stream_cost.cpp'),'-o',binary],check=True)
            out=subprocess.run([binary],capture_output=True,check=True,text=True)
            _,watches=parse(out.stderr)
            self.assertEqual([(v['write'],v['changed']) for v in watches],[(1,0),(1,1)])
