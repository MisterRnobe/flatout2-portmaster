from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class MaterialGroupTest(unittest.TestCase):
    def test_pass_order_and_world_cache(self):
        source = r'''
#include "runtime/guest/material_group.h"
#include "runtime/guest/group_geometry.h"
#include "runtime/guest/driver_palette.h"
#include <cassert>
#include <map>
#include <cstring>
// Reference sink for the pass-order test only.
namespace fo2guest {
template<bool TwoPass,class Read,class Write,class Invoke>
bool runMaterialGroup(const fo2scene::Frame& frame,uint32_t queues,Read read,Write write,Invoke invoke,uint32_t* cursor=nullptr) {
    return withMaterialCallbacks<TwoPass>(read,invoke,[&](auto& callbacks) {
        return visitMaterialGroup<TwoPass>(frame,queues,read,write,callbacks,cursor);
    });
}
}
int main() {
    const float ortho[]={0,0,0,1},perspective[]={0,0,-1,0};
    const fo2scene::MaterialRoutes lit{false,true,false,false};
    const fo2scene::MaterialRoutes disabled{};
    const fo2scene::MaterialRoutes overlay{false,false,false,false,true};
    const fo2scene::MaterialRoutes shadow{false,false,false,true};
    fo2scene::MaterialBatch range{0,0,0,1};
    assert(!fo2guest::acceptsRange(range,32,perspective,disabled));
    assert(!fo2guest::acceptsRange(range,32,ortho,lit));
    assert(fo2guest::acceptsRange(range,32,perspective,lit));
    assert(fo2guest::acceptsRange(range,32,nullptr,lit));
    assert(fo2guest::acceptsRange(range,28,ortho,overlay));
    assert(fo2guest::acceptsRange(range,36,ortho,shadow));
    assert(fo2guest::acceptsRange(range,12,ortho,shadow));
    range.program=fo2scene::GroupProgram::Water;
    assert(fo2guest::acceptsRange(range,16,perspective,disabled));
    assert(!fo2guest::acceptsRange(range,32,perspective,lit));
    uint32_t mesh[13]={0,77,0,0,24,4,2u<<16|6,8u<<16|6,7u<<16|3,2000,3000,0,0};
    uint32_t stream[10]={};
    stream[7]=24;
    stream[9]=101;
    uint32_t index=102;
    auto load=[&](uint32_t a,void* out,size_t size) {
        if (a==1000 && size==sizeof mesh) std::memcpy(out,mesh,size);
        else if (a==2000 && size==sizeof stream) std::memcpy(out,stream,size);
        else if (a==3028 && size==4) std::memcpy(out,&index,size);
        else return false;
        return true;
    };
    fo2guest::GroupGeometry g;
    assert(g.prepare(1000,load) && g.stream==101 && g.indices==102 && g.tint==77);
    assert(g.range.indexed && g.range.start==7 && g.range.base==8 &&
           g.range.minimum==3 && g.range.vertices==6 && g.range.triangles==2);
    // The standalone Water strip uses packed XYZ + diffuse, unlike sorted groups.
    mesh[3]=0x42;
    mesh[4]=stream[7]=16;
    mesh[5]=5;
    assert(!g.prepare(1000,load));
    assert(g.prepare(1000,load,true) && g.range.indexed && g.range.strip && g.stride==16);
    mesh[3]=0;
    assert(!g.prepare(1000,load,true));
    mesh[4]=stream[7]=24;
    mesh[5]=4;
    mesh[2]=0x4000;
    mesh[11]=4000;
    assert(g.prepare(1000,load) && g.update==2000 && g.updateOffset==24*(8+3) &&
           g.vertexBytes==144 && g.vertexData==4000 && g.stream==101);
    mesh[2]=0;
    assert(g.prepare(1000,load) && !g.update && !g.vertexData);
    mesh[10]=0;
    assert(!g.prepare(1000,load));
    mesh[7]=8u<<16;
    mesh[5]=5;
    assert(g.prepare(1000,load) && !g.indices && !g.range.indexed &&
           g.range.start==8 && g.range.strip && !g.range.base);
    mesh[9]=0;
    assert(g.prepare(1000,load) && g.vertexData==4000 && g.vertexBytes==144);
    mesh[7]|=4;
    mesh[12]=5000;
    assert(g.prepare(1000,load) && g.indexData==5000 && g.indexBytes==8);
    mesh[11]=0;
    assert(!g.prepare(1000,load));
    fo2guest::GroupRing ring{32};
    assert(ring.reserve(256,16,24,48) && ring.offset==48 && ring.first==2 &&
           ring.remaining==208 && ring.available==8);
    ring.offset=240;
    assert(ring.reserve(256,24,24,48) && ring.offset==0 && ring.first==0);
    ring.offset=254;
    assert(ring.reserve(256,2,2,2) && ring.first==127);
    assert(!ring.reserve(256,2,2,257) && !ring.reserve(256,2,2,7));
    assert(!ring.reserve(256,2,0,2));
    fo2guest::DriverPalette palette;
    uint32_t descriptor[]={2,128};
    auto bone=fo2scene::identity;
    bone[12]=42;
    auto readPose=[&](uint32_t a,void* out,size_t n) {
        if (a==64 && n==8) std::memcpy(out,descriptor,8);
        else if (a==192 && n==64) std::memcpy(out,bone.data(),64);
        else if ((a==128 || a==0x8e5f00 || a==0x8e5f40) && n==64)
            std::memcpy(out,fo2scene::identity.data(),64);
        else return false;
        return true;
    };
    assert(palette.prepare(64,readPose) && palette.count==13 && palette.rows[39]==42 &&
           palette.rows[4]==1 && palette.rows[19]==1 && palette.rows[23]==0);
    auto snapshot=palette.snapshot();
    assert(snapshot.bones.size()==32 && snapshot.bones[19]==42 && snapshot.clip[0]==1);
    bone[12]=NAN;
    assert(!palette.prepare(64,readPose) && !palette.count);
    assert(snapshot.bones[19]==42);
    try { palette.snapshot(); assert(false); } catch (const std::logic_error&) {}
    descriptor[0]=55;
    assert(!palette.prepare(64,readPose));
    descriptor[0]=0;
    assert(!palette.prepare(64,readPose));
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
    unsigned cursor=7;
    bool local=false;
    auto world=[&] { return local ? cursor : memory.at(0x114c); };
    auto run=[&] {
        return fo2guest::runMaterialGroup<false>(frame,local ? 0 : 0x1000,read,
            [&](unsigned a,unsigned value){assert(a==0x114c); memory[a]=value;},
            [&](unsigned renderer,unsigned method,std::vector<unsigned> args) {
                assert(renderer==100);
                if (method==0xa8) assert(world()==args.at(0));
                if (method==0xa4) assert(world()==0);
                args.insert(args.begin(),method);
                trace.push_back(args);
                return passes;
            },local ? &cursor : nullptr);
    };
    assert(!run() && trace.empty());
    memory[200+0xc8]=0xc8;
    assert(run());
    std::vector<std::vector<unsigned>> expected={
        {0x74,55},{0x7c,0},{0xc8,1,1},{0xc8,2,0x10000},{0xa4},{0xc8,3,0},
        {0x7c,1},{0xa8,7},{0xc8,1,1},{0xc8,2,0x10000},{0xa4},{0xc8,3,0},{0x78}};
    assert(trace==expected && memory[0x114c]==0);
    trace.clear();
    local=true;
    memory.erase(0x114c);
    assert(run() && trace==expected && cursor==0 && !memory.count(0x14c));
    local=false;
    memory[0x114c]=0;
    trace.clear();
    frame.batches.back().bucket=0;
    assert(!run() && trace.empty());
    local=true;
    cursor=7;
    assert(run() && trace==expected && cursor==0);
    local=false;
    frame.batches.back().bucket=4;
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
        return fo2guest::runMaterialGroup<true>(frame,local ? 0 : 0x1000,read,
            [&](unsigned a,unsigned value){memory[a]=value;},
            [&](unsigned renderer,unsigned method,std::vector<unsigned> args) {
                assert(renderer==100);
                if (method==0x68) mode=args.at(1);
                if (mode==4) {
                    assert(memory[0x2014]==0 && memory[0x2018]==192 && memory[0x2068]==0x41);
                    if (method==0x78) {
                        assert(world()==7);
                        memory[0x2068]|=0x100;
                    } else assert(world()==99);
                } else {
                    assert(mode==2 && memory[0x2014]==1 && memory[0x2018]==13);
                    assert(memory[0x2068]==0x143);
                    if (method==0xa4) assert(world()==0);
                }
                args.insert(args.begin(),method);
                trace.push_back(args);
                return 1u;
            },local ? &cursor : nullptr);
    };
    assert(!both() && trace.empty() && memory[0x2068]==3);
    memory[200+0x68]=0x68;
    using Order=fo2scene::MaterialTraversal;
    struct Traversals {
        Order order=Order::Ordinary;
        unsigned draws=0,ends=0;
        void traversal(Order next,unsigned count) {
            assert(count==3 && draws==3*ends);
            assert(next==(ends ? Order::Forward : Order::Reverse));
            order=next;
        }
        void depth(unsigned mode) {
            assert(order!=Order::Ordinary && mode==(order==Order::Reverse ? 4u : 2u));
        }
        unsigned begin(unsigned) { return 1; }
        void pass(unsigned index) { assert(index==0); }
        void world(unsigned) {}
        void draw(unsigned index,const fo2scene::Instance&) {
            assert(index==(order==Order::Reverse ? 2-draws : draws-3));
            ++draws;
        }
        void end() { ++ends; }
    };
    {
        struct FailSecond : Traversals {
            void draw(unsigned index,const fo2scene::Instance& item) {
                if (draws==1) throw std::runtime_error("draw refused");
                Traversals::draw(index,item);
            }
        } sink;
        auto saved=memory;
        try {
            fo2guest::visitMaterialGroup<true>(frame,0x1000,read,
                [&](unsigned a,unsigned value){memory[a]=value;},sink);
            assert(false);
        } catch (const std::runtime_error&) {
            assert(sink.draws==1 && !sink.ends && sink.order==Order::Reverse);
        }
        memory=saved;
    }
    for (unsigned missing:{0x2014,0x2018,0x2068}) {
        auto saved=memory;
        memory.erase(missing);
        Traversals sink;
        assert(!fo2guest::visitMaterialGroup<true>(frame,0x1000,read,
            [](unsigned,unsigned){assert(false);},sink));
        assert(sink.order==Order::Ordinary && !sink.draws);
        memory=saved;
    }
    for (unsigned slot:{6,19}) {
        frame.batches.back().bucket=slot;
        Traversals sink;
        assert(fo2guest::visitMaterialGroup<true>(frame,0x1000,read,
            [&](unsigned a,unsigned value){memory[a]=value;},sink));
        assert(sink.draws==6 && sink.ends==2 && sink.order==Order::Forward);
        memory[0x114c]=99;
        memory[0x2068]=3;
        trace.clear();
        assert(both());
        expected={{0x68,3,4},{0x74,0x2000},{0x7c,0},{0xa4},{0xc8,3,0},
                  {0xa8,7},{0xc8,2,0x10000},{0xc8,1,1},{0x78},
                  {0x68,3,2},{0x74,0x2000},{0x7c,0},{0xc8,1,1},{0xc8,2,0x10000},
                  {0xa4},{0xc8,3,0},{0x78}};
        assert(trace==expected && memory[0x114c]==0);
        local=true;
        cursor=99;
        memory[0x2068]=3;
        trace.clear();
        assert(both() && trace==expected && cursor==0 && !memory.count(0x14c));
        local=false;
    }
    frame.batches.back().bucket=7;
    assert(!both());

    // A palette descriptor must not reset or replace the cached world.
    frame.batches.back()={17,55,0,2};
    frame.instances[1].transformKey=99;
    memory[0x114c]=1234;
    passes=1;
    trace.clear();
    assert(run());
    expected={{0x74,55},{0x7c,0},{0xc8,1,1},{0xc8,2,0x10000},{0x78}};
    assert(trace==expected && memory[0x114c]==1234);
}
'''
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/'groups'
            subprocess.run(['c++', '-std=c++17', '-I', ROOT, '-x', 'c++', '-', '-o', exe],
                           input=source, text=True, check=True)
            subprocess.run([exe], check=True)
