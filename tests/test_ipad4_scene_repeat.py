from pathlib import Path
import subprocess
import tempfile
import unittest

from scripts.ipad4_scene_repeat import join, motion


class RepeatTest(unittest.TestCase):
    def test_motion_ignores_warmup_and_tail(self):
        def sample(x):
            return f'[FO2 PILOT] local=1 calls=201 xyz={x},4,2 gas=1\n'
        log=(sample(0)+'[CPU RACE] begin race=120 uncapped\n'+sample(200)+sample(203)+
             sample(202)+'[CPU RACE] end=complete cap restored\n'+sample(999))
        self.assertEqual(motion(log),4)
        self.assertIsNone(motion(''))

    def test_require_matched_counters(self):
        log = """[REPEAT R] id=3 contexts=5 switches=3 batches=1 direct=3 stream=1 context=40
[REPEAT G] id=3 hits=3 hidden=1 reads=4 terrain=1 eligible=3 same=2 landSame=1 duplicate=0 builds=0 packets=1 items=4 groups=2 overflow=0 material=16 track=8"""
        pairs=[({'id':3},{'id':3})]
        self.assertEqual(join(log,pairs)[0][2]['same'],2)
        for bad in (log+log,log.replace('same=2','same=4'),log.replace('overflow=0','overflow=1'),
                    log.replace('id=3','id=4'),log.splitlines()[1]):
            with self.assertRaises(ValueError):
                join(bad,pairs)

    def test_snapshot_identity(self):
        root=Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as work:
            exe=Path(work)/'repeat'
            subprocess.run(['c++','-std=c++17','-DFO2_GLES2','-I',root,
                            '-x','c++','-','-o',exe],input=r"""
#include "runtime/host/scene_repeat.h"
#include "runtime/scene/live.h"
#include <cassert>
int main() {
    fo2host::repeat::Game g;
    fo2scene::Item item{};
    auto vb=std::make_shared<fo2scene::Resource>();
    auto ib=std::make_shared<fo2scene::Resource>();
    item.mesh.vb=2; item.mesh.ib=3; item.index=ib; item.vertex=vb;
    auto read=[&]{g.rebuilt(52,18,true,true,item);};
    read(); read();
    assert(g.same==0 && g.duplicate==1 && vb.use_count()==2);
    g.end(1);
    read();
    assert(g.same==1 && g.landSame==1);
    ++vb->revision;
    read(); assert(g.same==1);
    g.end(2);
    ++item.mesh.start;
    read(); assert(!g.same);
    g.end(3);
    item.index=std::make_shared<fo2scene::Resource>();
    read(); assert(!g.same);
    g.end(4);
    g.invalidate();
    read(); assert(!g.same);
    vb->dynamic=true;
    read(); assert(g.eligible==1 && g.reads==2);
}
""",text=True,check=True)
            subprocess.run([exe],check=True,capture_output=True)
