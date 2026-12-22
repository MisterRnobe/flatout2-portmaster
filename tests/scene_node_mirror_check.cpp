#include "../runtime/guest/vehicle_audit.h"
#include <cassert>

int main() {
    using namespace fo2guest;
    NodeMirror mirror;
    // Aligned resources, duplicates and address reuse across camera resets.
    for (unsigned pass=0;pass<3;++pass) {
        mirror.reset();
        assert(mirror.handle(0)==0 && mirror.addresses.empty());
        assert(mirror.handle(UINT32_MAX)==1);
        const uint32_t base=0x10000+pass*64;
        for (unsigned i=0;i<10000;++i) {
            assert(mirror.handle(base+i*64)==i+2);
            assert(mirror.handle(base)==2);
        }
        for (int i=9999;i>=0;--i) {
            const auto address=base+i*64;
            assert(mirror.handle(address)==uint32_t(i+2));
            assert(mirror.addresses[i+1]==address);
        }
        assert(mirror.addresses.size()==10001);
    }
    constexpr uint32_t node=0x100,cam=0x300,q=0x500;
    uint8_t bytes[4096]{};
    auto put=[&](uint32_t p,auto value) { std::memcpy(bytes+p,&value,sizeof value); };
    auto read=[&](uint32_t p,void* out,size_t n) {
        if (p==0x8dc890) p=0x830;
        if (uint64_t(p)+n>sizeof bytes) return false;
        std::memcpy(out,bytes+p,n);
        return true;
    };
    put(cam+0x80,fo2scene::identity);
    put(cam+0x11c,2.f);
    put(node+0x80,fo2scene::identity);
    put(node+0xb8,5.f);
    put(node+0xc,0x10001u);
    put(node+0x108,2u);
    put(node+0x10c,UINT32_MAX);
    put(node+0xf0,0x900u);
    put(node+0xfc,10.f);
    put(0x930,0xa00u);
    put(0x934,0xa10u);
    put(0xa00,0xb00u);
    put(0xa04,0xb40u);
    put(0xa08,0xb00u);
    put(0xa0c,0xb80u);
    put(0xb00,0x890u);
    put(0xb08,1u);
    put(0xb48,0x10001u);
    put(0xb88,1u);
    put(0xf00,fo2scene::identity);
    auto capture=[&]{ return mirror.capture(read,node); };
    mirror.reset(q,cam);
    auto generation=mirror.view.generation;
    auto original=std::array<uint8_t,sizeof bytes>{};
    std::memcpy(original.data(),bytes,sizeof bytes);
    NodeMirror host;
    host.reset(q,cam);
    auto inputsOnly=[&](uint32_t a,void* out,size_t n) {
        assert(a<q || a>=q+sizeof(NodeMirror::Slots));
        return read(a,out,n);
    };
    assert(host.capture(inputsOnly,node));
    assert(host.view.nodes.size()==1 && host.view.meshes.size()==4);
    assert(capture());
    assert(!std::memcmp(bytes,original.data(),sizeof bytes));
    auto& view=mirror.view;
    assert(view.nodes.size()==1 && view.meshes.size()==4 && view.nodes[0].id!=node);
    assert(view.meshes[0].material && view.meshes[0].mesh==view.meshes[2].mesh);
    uint32_t level;
    float depth;
    assert(view.select(view.nodes[0],level,depth) && level==0);
    put(node+0xb0,1.f);
    assert(capture() && view.select(view.nodes.back(),level,depth) && level==1);
    put(node+0x10c,0u);
    put(node+0x10,2u);
    assert(capture() && view.nodes.size()==2);
    put(node+0x10,0u);
    mirror.reset(q,cam);
    put(node+0x114,1u);
    put(node+0x118,0xf00u);
    put(q+17*16,NodeMirror::Slot{0xe00,0xe00,0xe30,0});
    assert(capture() && view.nodes[0].boneCount==1 && view.bones[0]==fo2scene::identity);
    put(0xf00,99.f);
    assert(view.bones[0][0]==1);
    put(0x830,0x840u);
    put(0x834,0x844u);
    put(0x840,0x10u);
    put(0x10,0x673ba4u);
    put(0x50,0x890u);
    put(0x68,uint16_t(3));
    put(q+64,NodeMirror::Slot{0xd40,0xd50,0xd60,0});
    VehicleAudit audit;
    assert(audit.gather(read,mirror));
    assert(audit.plan.projections.size()==1 && audit.plan.empty[1]==1);
    assert(audit.plan.drivers.size()==3);
    auto& projection=view.projections[0];
    projection.parts[1]={3,4,5};
    projection.box.lo[2]=projection.box.hi[2]=-1;
    auto& plan=audit.plan;
    assert(plan.build(view,1,1) && plan.projections.size()==1 && plan.drivers.size()==1);
    assert(plan.projections[0].key==0 && plan.projections[0].mesh==projection.parts[0].mesh);
    projection.parts[0].vertices=0;
    projection.box.hi[2]=11;
    assert(plan.build(view,2,0) && plan.empty[0]==1 && plan.projections.size()==1);
    assert(plan.projections[0].key==0x40a00000 && plan.projections[0].mesh==3 && plan.drivers.empty());
    projection.box.hi[2]=NAN;
    assert(!plan.build(view,2,0));
    put(node+0x118,0u);
    auto size=view.meshes.size();
    put(node+0x10c,2u);
    assert(!capture() && view.meshes.size()==size);
    put(node+0x10c,0u);
    put(0xa0c,UINT32_MAX);
    assert(!capture() && view.meshes.size()==size);
    mirror.reset(q,cam);
    put(0xa0c,0xb80u);
    put(node+0x114,55u);
    put(node+0x118,0xf00u);
    assert(!capture() && view.bones.empty());
    mirror.reset();
    assert(view.generation!=generation && view.nodes.empty() && view.meshes.empty() && mirror.addresses.empty());
}
