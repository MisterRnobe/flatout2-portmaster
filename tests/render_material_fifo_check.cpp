#include "../runtime/render/command_queue.h"
#include <cassert>
#include <vector>

using namespace fo2render;
using namespace fo2render::fifo;

int main() {
    CommandContext device,other;
    Cmd cmd{};
    cmd.context=&device;
    for (unsigned op=0;op<OpCount;++op) {
        cmd.op=op;
        bool legal=op==OpDraw || op==OpScene || op==OpStateUpdate;
        assert(canPrefix(cmd,&device,0,0)==legal);
        assert(canPrefix(cmd,&device,1,1)==legal);
        assert(!canPrefix(cmd,&other,0,0));
        assert(!canPrefix(cmd,&device,1,0));
        assert(!canPrefix(cmd,nullptr,0,0));
    }
    cmd.op=OpDraw;
    cmd.materialCount=1;
    assert(!canPrefix(cmd,&device,0,0));

    MaterialPages frames[2];
    MaterialPass scratch{};
    assert(!frames[0].store(scratch).count);
    assert(!scratch.append({StateField::Stream}));
    assert(!scratch.append({StateField::Raster,0,256}));
    assert(!scratch.append({StateField::VertexFloat,0,0,1}));
    assert(!scratch.append({StateField::Texture,16}));
    std::vector<Cmd> queue;
    const unsigned vertices=10,indices=20;
    DrawPacket draw{};
    draw.start=42;
    draw.elements=17;
    // Force page boundaries and owner vector growth. Preserve the inline
    // vertex/index payload and all previous fields while scratch is reused.
    for (unsigned packet=0;packet<4096;++packet) {
        scratch.count=0;
        unsigned n=packet%16+1;
        for (unsigned j=0;j<n;++j)
            assert(scratch.append({StateField::Raster,0,j,packet*16+j}));
        if (n==16) assert(!scratch.append({StateField::Raster}));
        auto run=frames[0].store(scratch);
        cmd.material=run.fields;
        cmd.materialCount=uint8_t(run.count);
        cmd.p0=&vertices;
        cmd.p1=&indices;
        cmd.store(draw);
        queue.push_back(cmd);
    }
    auto retained=frames[1].store(scratch);
    for (unsigned packet=0;packet<queue.size();++packet) {
        auto& next=queue[packet];
        assert(next.materialCount==packet%16+1);
        assert(next.p0==&vertices && next.p1==&indices);
        auto data=next.load<DrawPacket>();
        assert(data.start==42 && data.elements==17);
        for (unsigned j=0;j<next.materialCount;++j)
            assert(next.material[j].value==packet*16+j);
    }
    frames[0].reset();
    scratch.fields[0].value=73;
    assert(frames[0].store(scratch).fields==queue.front().material);
    assert(retained.fields[0].value==4095*16);
    SyncSlot sync;
    Cmd callback{};
    callback.op=OpFunction;
    callback.sync=&sync;
    cmd=callback;
    assert(!cmd.materialCount && cmd.sync==&sync);
}
