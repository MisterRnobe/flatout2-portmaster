from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class MaterialGroupTest(unittest.TestCase):
    def test_pass_order_and_world_cache(self):
        source = r'''
#include "runtime/guest/material_group.h"
#include <cassert>
#include <map>
#include <cstring>
int main() {
    fo2scene::Frame frame;
    frame.batches.push_back({4,55,0,3});
    frame.instances={{1,0,1,{},7},{2,0,0x10000,{},7},{3,0,0,{},0}};
    std::map<unsigned,unsigned> memory={{0x8da718,100},{100,200},{0x114c,7}};
    for (unsigned offset:{0x74,0x78,0x7c,0xa4,0xa8}) memory[200+offset]=offset;
    auto read=[&](unsigned a,void* out,unsigned n) {
        if (!memory.count(a)) return false;
        assert(n==4);
        std::memcpy(out,&memory[a],4);
        return true;
    };
    std::vector<std::vector<unsigned>> trace;
    unsigned passes=2;
    auto run=[&] {
        return fo2guest::runMaterialGroup<false>(frame,0x1000,read,
            [&](unsigned a,unsigned value){assert(a==0x114c); memory[a]=value;},
            [&](unsigned renderer,unsigned method,std::vector<unsigned> args) {
                assert(renderer==100);
                if (method==0xa8) assert(memory[0x114c]==args.at(0));
                if (method==0xa4) assert(memory[0x114c]==0);
                args.insert(args.begin(),method);
                trace.push_back(args);
                return passes;
            });
    };
    assert(!run() && trace.empty());
    memory[200+0xc8]=0xc8;
    assert(run());
    std::vector<std::vector<unsigned>> expected={
        {0x74,55},{0x7c,0},{0xc8,1,1},{0xc8,2,0x10000},{0xa4},{0xc8,3,0},
        {0x7c,1},{0xa8,7},{0xc8,1,1},{0xc8,2,0x10000},{0xa4},{0xc8,3,0},{0x78}};
    assert(trace==expected && memory[0x114c]==0);
    trace.clear();
    passes=0;
    assert(run() && trace.size()==2 && trace.back()[0]==0x78);
    frame.batches.back().count=4;
    assert(!run() && trace.size()==2);

    trace.clear();
    frame.batches.back()={6,0x2000,0,3};
    memory[0x2014]=1;
    memory[0x2018]=13;
    memory[0x2068]=3;
    memory[0x114c]=99;
    unsigned mode=0;
    auto both=[&] {
        return fo2guest::runMaterialGroup<true>(frame,0x1000,read,
            [&](unsigned a,unsigned value){memory[a]=value;},
            [&](unsigned renderer,unsigned method,std::vector<unsigned> args) {
                assert(renderer==100);
                if (method==0x68) mode=args.at(1);
                if (mode==4) {
                    assert(memory[0x2014]==0 && memory[0x2018]==192 && memory[0x2068]==0x41);
                    if (method==0x78) {
                        assert(memory[0x114c]==7);
                        memory[0x2068]|=0x100;
                    } else assert(memory[0x114c]==99);
                } else {
                    assert(mode==2 && memory[0x2014]==1 && memory[0x2018]==13);
                    assert(memory[0x2068]==0x143);
                    if (method==0xa4) assert(memory[0x114c]==0);
                }
                args.insert(args.begin(),method);
                trace.push_back(args);
                return 1u;
            });
    };
    assert(!both() && trace.empty() && memory[0x2068]==3);
    memory[200+0x68]=0x68;
    for (unsigned slot:{6,19}) {
        frame.batches.back().bucket=slot;
        memory[0x114c]=99;
        memory[0x2068]=3;
        trace.clear();
        assert(both());
        expected={{0x68,3,4},{0x74,0x2000},{0x7c,0},{0xa4},{0xc8,3,0},
                  {0xa8,7},{0xc8,2,0x10000},{0xc8,1,1},{0x78},
                  {0x68,3,2},{0x74,0x2000},{0x7c,0},{0xc8,1,1},{0xc8,2,0x10000},
                  {0xa4},{0xc8,3,0},{0x78}};
        assert(trace==expected && memory[0x114c]==0);
    }
    frame.batches.back().bucket=7;
    assert(!both());
}
'''
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/'groups'
            subprocess.run(['c++', '-std=c++17', '-I', ROOT, '-x', 'c++', '-', '-o', exe],
                           input=source, text=True, check=True)
            subprocess.run([exe], check=True)
