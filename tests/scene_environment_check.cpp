#include "../runtime/guest/scene_reader.h"
#include <cassert>
using namespace fo2scene;

int main() {
    using E=Environment;
    assert(classifyEnvironment("sdm_fence_mud_concrete",true)==E::Concrete);
    assert(classifyEnvironment("dm_terrain_forest",true)==E::Soil);
    assert(classifyEnvironment("sdm_side_forest",true)==E::Soil);
    assert(classifyEnvironment("powerline_metal",false)==E::Metal);
    assert(classifyEnvironment("metallic_sign",false)==E::Unknown);
    assert(classifyEnvironment("sdm_road_medium",true)==E::Unknown);
    assert(finish(E::Asphalt).roughness<finish(E::Soil).roughness);
    assert(finish(E::Metal).metallic>0 && finish(E::Unknown).height==0);
    assert(finish(E::Leaf).transmission>0 && finish(E::Bark).transmission==0);

    uint32_t mem[128]{};
    auto read=[&](uint32_t a,void* dst,size_t n) {
        if (uint64_t(a)+n>sizeof mem) return false;
        std::memcpy(dst,reinterpret_cast<char*>(mem)+a,n);
        return true;
    };
    auto name=mem+(4+112)/4;
    fo2guest::EnvironmentCache cache;
    auto classify=[&](bool tiled=true) {
        auto expected=fo2guest::environmentMaterial(read,4,tiled);
        for (int i=0;i<2;++i)
            assert(fo2guest::environmentMaterial(read,4,tiled,&cache)==expected);
        return expected;
    };
    std::memcpy(name,"SDM_ROAD_TARMAC",16);
    name[4]=name[5]=15;
    assert(classify()==E::Asphalt);
    assert(classify(false)==E::Unknown);
    assert(classify()==E::Asphalt);
    std::memcpy(name,"SDM_ROAD_GRAVEL",16);
    assert(classify()==E::Soil);
    reinterpret_cast<char*>(name)[0]=1;
    assert(classify()==E::Unknown);
    name[0]=256;
    name[4]=17;
    assert(classify()==E::Unknown);
    name[5]=31;
    std::memcpy(mem+64,"sdm_road_mud_tile",18);
    assert(classify()==E::Mud);
    std::memcpy(mem+64,"sdm_road_xyz_tile",18);
    assert(classify()==E::Unknown);
    std::memcpy(mem+64,"sdm_road_mud_tile",18);
    assert(classify()==E::Mud);
    name[4]=12;
    assert(classify()==E::Unknown);
    name[0]=UINT32_MAX-1;
    assert(classify()==E::Unknown);
    name[0]=508;
    assert(classify()==E::Unknown);
    assert(fo2guest::environmentMaterial(read,UINT32_MAX,true)==E::Unknown);
}
