#include "../runtime/scene/puddle.h"
#include "../runtime/guest/scene_reader.h"
#include <cassert>
using namespace fo2scene;

int main() {
    uint32_t mem[64]{};
    auto read=[&](uint32_t a,void* dst,size_t n) {
        if (uint64_t(a)+n>sizeof mem) return false;
        std::memcpy(dst,reinterpret_cast<char*>(mem)+a,n);
        return true;
    };
    constexpr unsigned mat=4;
    mem[6]=1;
    mem[36]=34;mem[37]=8;
    std::memcpy(mem+29,"window_fresnel",15);
    mem[33]=14;mem[34]=15;
    assert(fo2guest::puddleMaterial(read,mat));
    mem[36]=6;
    assert(!fo2guest::puddleMaterial(read,mat));
    assert(!fo2guest::puddleMaterial(read,UINT32_MAX));

    Item item{};
    auto& m=item.mesh;
    m.vb=1;m.ib=2;m.world=identity;m.minimum=2;m.vertices=6;
    m.stride=36;m.uvOffset=28;m.triangles=4;
    auto vb=std::make_shared<Resource>(),ib=std::make_shared<Resource>();
    vb->bytes.resize(8*36);
    // Duplicate the central vertex at a UV seam.
    float p[][3]={{0,0,0},{4,0,0},{4,0,4},{0,0,4},{2,0,2},{2,0,2}};
    for (unsigned i=0;i<6;i++) {
        auto dst=vb->bytes.data()+(2+i)*36;
        float up=1;
        std::memcpy(dst,p[i],12);
        std::memcpy(dst+16,&up,4);
    }
    uint16_t indices[]={2,3,6,3,4,6,4,5,7,5,2,7};
    ib->bytes.resize(sizeof indices);
    std::memcpy(ib->bytes.data(),indices,sizeof indices);
    item.vertex=vb;item.index=ib;
    PuddleCache cache;
    auto a=item,b=item;
    assert(cache.prepare(a,1) && a.valid() && a.first()==0);
    assert(a.vertices()[27]==0 && a.vertices()[4*36+27]==255 && a.vertices()[5*36+27]==255);
    assert(item.vertices()[6*36+27]==0);
    assert(cache.prepare(b,1) && a.vertex==b.vertex);
    ++vb->revision;
    float height=1;
    std::memcpy(vb->bytes.data()+2*36+4,&height,4);
    assert(!cache.prepare(item,1));
    m.world[12]=1;
    assert(!cache.prepare(item,1));
}
