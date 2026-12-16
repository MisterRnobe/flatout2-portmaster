#include "../runtime/render/command_queue.h"
#include "../runtime/render/group_packet.h"
#include <cassert>
#include <vector>

using namespace fo2render;
using namespace fo2render::fifo;

static void checkGroupPackets() {
    GroupPages pages;
    assert(!pages.seal().count);
    StateUpdate value{StateField::Raster,0,27,1};
    unsigned char vertices[]={1,2,3};
    pages.append(GroupBindings{nullptr,false});
    pages.append(MaterialRun{&value,1});
    pages.append(GroupUpload{nullptr,vertices,4,3,true});
    // A depth prepass traverses back to front, then color reverses it.
    for (unsigned index:{2,1,0,0,1,2}) {
        if (index==0) pages.append(StateUpdate{StateField::Raster,0,14,index});
        fo2scene::MaterialBatch batch{};
        batch.start=index;
        batch.program=fo2scene::GroupProgram::Glass;
        pages.append(DrawPacket(batch));
    }
    pages.append(GroupBindings{nullptr,true});
    Cmd command{};
    command.op=OpGroup;
    const auto first=pages.seal();
    command.store(first);
    assert(first.count==12 && !pages.seal().count);
    std::vector<GroupPacket> more;
    for (unsigned i=0;i<10000;++i) {
        pages.append(StateUpdate{StateField::Raster,0,14,i});
        if (pages.full() || i%37==0) more.push_back(pages.seal());
    }
    if (auto tail=pages.seal();tail.count) more.push_back(tail);
    auto packet=command.load<GroupPacket>();
    assert(!std::get<GroupBindings>(packet.steps[0]).restore);
    assert(std::get<MaterialRun>(packet.steps[1]).fields->value==1);
    auto upload=std::get<GroupUpload>(packet.steps[2]);
    assert(upload.data==vertices && upload.bytes==3 && upload.offset==4 && upload.discard);
    assert(std::get<GroupBindings>(packet.steps[11]).restore);
    std::vector<unsigned> order;
    packet.execute([&](const auto& step) {
        if constexpr (std::is_same_v<std::decay_t<decltype(step)>,DrawPacket>) {
            assert(step.batch().program==fo2scene::GroupProgram::Glass);
            order.push_back(step.start);
        }
    });
    assert((order==std::vector<unsigned>{2,1,0,0,1,2}));
    unsigned next=0;
    for (auto part:more)
        for (unsigned i=0;i<part.count;++i)
            assert(std::get<StateUpdate>(part.steps[i]).value==next++);
    assert(next==10000);
    pages.reset();
    pages.append(value);
    assert(pages.seal().steps==first.steps);
}

int main() {
    checkGroupPackets();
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
