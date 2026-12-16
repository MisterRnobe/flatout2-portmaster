#include "../runtime/render/command_queue.h"
#include "../runtime/guest/group_builder.h"
#include <cassert>
#include <vector>

using namespace fo2render;
using namespace fo2render::fifo;

static void checkGroupPackets() {
    fo2guest::GroupBuilder builder;
    assert(!builder.seal());
    using F=StateField;
    using namespace fo2guest::gfx;
    auto* saved=reinterpret_cast<MaterialBindings*>(&builder); // identity only
    builder.append(GroupBindings{saved,false});
    StateUpdate keys[]={{F::Raster,0,D3DRS_ZWRITEENABLE,1},
                        {F::Raster,0,D3DRS_ZWRITEENABLE,0},
                        {F::Sampler,1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP},
                        {F::Texture,14,0,0,nullptr}};
    builder.append(MaterialRun{keys,4});
    unsigned char vertices[]={1,2,3};
    builder.append(GroupUpload{nullptr,vertices,4,3,true});
    const float matrix[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const float row[4]={30,31,32,33};
    builder.append(StateUpdate{F::VertexFloat,0,0,4,nullptr,matrix});
    fo2scene::MaterialBatch batch{};
    batch.program=fo2scene::GroupProgram::Glass;
    batch.triangles=1;
    for (unsigned index:{2,1,0,0,1,2}) {
        if (index==1) builder.append(StateUpdate{F::VertexFloat,1,0,1,nullptr,row});
        batch.start=index;
        builder.append(batch);
    }
    builder.append(GroupBindings{saved,true});
    const auto* packet=builder.seal();
    assert(packet && !builder.seal() && packet->objects.size()==7);
    assert(packet->objects.front().boundary.bindings==saved && !packet->objects.front().range.triangles);
    assert(packet->objects.back().boundary.restore);
    assert(packet->uploads.size()==1 && packet->uploads[0].data==vertices);
    assert(packet->objects[1].endUpload==1);
    auto& style=packet->materials.at(packet->objects[1].material);
    assert(style.raster.size()==1 && style.textures[14] && !*style.textures[14] && !style.textures[0]);
    PipelineState pipe;
    pipe.raster.depthWrite=true;
    style.pipeline.resolve(pipe);
    assert(!pipe.raster.depthWrite && pipe.samplers[1].address[0]==D3DTADDRESS_CLAMP);
    std::vector<unsigned> order;
    for (const auto& object:packet->objects) if (object.range.triangles) {
        order.push_back(object.range.start);
        assert(object.range.program==batch.program);
        assert(object.material==packet->objects[1].material);
        MaterialState properties{};
        for (auto k=object.firstSlice;k<object.endSlice;++k) packet->slices[k].apply(properties);
        assert(properties.clip()[0]==1 && properties.clip()[15]==16);
        assert(properties.clip()[4]==(order.size()==1 ? 5 : 30));
        unsigned rows=0;
        for (auto k=object.firstSpan;k<object.endSpan;++k) rows+=packet->parameters[k].count;
        assert(rows==4);
    }
    assert((order==std::vector<unsigned>{2,1,0,0,1,2}));
    for (unsigned i=0;i<10000;++i) {
        builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,i});
        if (i%37==0 || i==9999) {
            auto* p=builder.seal();
            assert(p->objects.size()==1 && !p->objects[0].range.triangles);
            assert(p->materials[0].raster.size()==1 && p->materials[0].raster[0].value==i);
        }
    }
    assert(packet->objects.size()==7 && packet->uploads[0].data==vertices);
    builder.reset();
    builder.append(batch);
    assert(builder.seal()==packet && packet->objects.size()==1 && packet->parameters.empty());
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
