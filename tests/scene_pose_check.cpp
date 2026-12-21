#include "scene_bucket_fixture.h"
#include "../runtime/guest/scene_pose.h"
#include <cassert>

using namespace fo2scene;

static PosedVertex firstVertex(const Item& item) {
    PosedVertex v;
    std::memcpy(&v,item.vertices().data()+item.first()*item.mesh.stride,sizeof v);
    return v;
}

int main() {
    uint32_t mem[1024]{};
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (a+n>sizeof mem) return false;
        std::memcpy(out,reinterpret_cast<uint8_t*>(mem)+a,n);
        return true;
    };
    constexpr unsigned queues=128,material=640,object=1200;
    auto q=mem+queues/4;
    q[68]=1024;q[69]=1040;
    q[80]=1100;q[81]=1104;
    mem[1100/4]=1024;
    mem[1024/4]=object;mem[1028/4]=1400;
    auto h=mem+object/4;
    h[0]=material;h[3]=0x152;h[4]=36;h[5]=5;h[6]=3|(1<<16);h[7]=3;
    h[11]=1700;h[12]=1900;
    auto mat=mem+material/4;
    mat[0]=2000;mat[1]=2100;mat[35]=26;mat[36]=17;
    mem[2080/4]=1;mem[2180/4]=2;
    mem[1400/4]=2;mem[1404/4]=1500;
    Matrix bones[]={identity,identity};
    bones[0][12]=10;bones[1][12]=13;
    bones[1][0]=bones[1][5]=0;bones[1][1]=1;bones[1][4]=-1;
    std::memcpy(mem+1500/4,bones,sizeof bones);
    struct Vertex {float p[3],n[3];uint8_t skin[4];float uv[2];};
    Vertex v={{1,0,0},{1,0,0},{0,85,1,170},{.25f,.75f}};
    for (unsigned i=0;i<3;i++) std::memcpy(mem+1700/4+i*9,&v,sizeof v);
    uint16_t indices[]={0,1,2};
    std::memcpy(mem+1900/4,indices,sizeof indices);
    Packet result;
    bool accept=false;
    size_t budget=210;
    auto submit=[&](fo2guest::SceneGroup group={}) {
        Packet packet;
        return fo2guest::submitDrivers(read,[](uint32_t a,size_t n){return a==1204 && n==4;},
            [&](Packet&& p){if (!accept) return false;result=std::move(p);return true;},
            [&](uint32_t a,uint32_t b){mem[a/4]=b;},queues,material,packet,budget,group);
    };
    assert(!submit() && !h[1] && budget==210);
    accept=true;
    budget=209;
    assert(!submit() && !h[1] && budget==209);
    budget=210;
    mem[1400/4]=1;
    assert(!submit() && !h[1] && budget==210);
    mem[1400/4]=2;
    h[0]=0;
    assert(!submit() && !h[1]);
    h[0]=material;
    assert(submit() && h[1]==1400 && budget==0);
    q[80]=q[81]=0;
    h[1]=0;
    budget=210;
    fo2guest::SceneSort::Entry entry{0,material};
    assert(submit({&entry,1}) && h[1]==1400 && budget==0);
    fo2guest::SceneRecords pending;
    BucketFixture fixture; fixture.add({object,1400,0,0}); pending[17]=fixture.view();
    entry.source=0;
    q[68]=q[69]=0;
    mem[1024/4]=mem[1028/4]=0;
    budget=210;
    h[1]=0;
    assert(submit({&entry,1,&pending,17}) && h[1]==1400 && budget==0);
    auto& driver=result.items.at(0);
    assert(driver.valid() && driver.mesh.strip && driver.mesh.world[12]==10);
    auto d=firstVertex(driver);
    assert(std::abs(d.p[0]-7.f/3)<1e-5 && std::abs(d.p[1]-2.f/3)<1e-5);
    assert(std::abs(d.n[1]-2/std::sqrt(5.f))<1e-5 && d.uv[1]==.75f);

    Item spring{};
    auto& m=spring.mesh;
    m.vertices=3;m.triangles=1;m.minimum=1;m.base=1;m.vb=7;m.stride=32;m.uvOffset=24;
    m.updatedIndices={1,0,2,0,3,0};
    auto resource=std::make_shared<Resource>();
    resource->bytes.resize(5*32);
    PosedVertex src={{2,3,4},{0,1,0},{.5f,.5f}};
    std::memcpy(resource->bytes.data()+64,&src,sizeof src);
    spring.vertex=resource;
    auto previous=spring;
    budget=96;
    assert(!springPose(spring,VehiclePart::ScaleSpring,NAN,budget) && budget==96);
    float factor=2;
    std::memcpy(mem+1412/4,&factor,4);
    assert(fo2guest::poseSpring(read,object,spring,VehiclePart::ScaleSpring,budget));
    assert(spring.valid() && spring.first()==0 && m.minimum==1 && budget==0);
    assert(firstVertex(spring).p[1]==6 && firstVertex(previous).p[1]==3);
    budget=96;
    assert(springPose(previous,VehiclePart::ShearSpring,2,budget));
    assert(firstVertex(previous).p[1]==7 && firstVertex(previous).n[1]==1);
}
