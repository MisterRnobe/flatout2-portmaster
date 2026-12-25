#pragma once
#include "scene_reader.h"
#include "../scene/pose.h"

#ifdef FO2_OBSERVE_AB
namespace sceneab {
bool driver(uint32_t,uint32_t,fo2scene::Item&,const fo2scene::Matrix*,unsigned,size_t&);
}
#endif
namespace fo2guest {
// 5B10C0 uploads the four floats at *(object+4) to vertex constant 32.
template<class Read> bool poseSpring(Read read,uint32_t object,fo2scene::Item& item,
                                     fo2scene::VehiclePart part,size_t& budget) {
    uint32_t params=0;
    float value;
    return object && object<=UINT32_MAX-7 && read(object+4,&params,4) &&
        params && params<=UINT32_MAX-15 && read(params+12,&value,4) &&
        fo2scene::springPose(item,part,value,budget);
}

// 555DC0 sorts slot 17 before calling 557140. Unlike rigid groups, the
// second entry word is a palette descriptor, not a world matrix. 5B1690
// passes its count and matrix array to 5AB090 for transposition.
template<class Read,class Writable,class Submit,class Write>
bool submitDrivers(Read read,Writable writable,Submit submit,Write write,
                   uint32_t queues,uint32_t material,fo2scene::Packet& packet,size_t& remaining,SceneGroup group={}) {
    using namespace fo2scene;
    if (!packet.items.empty() ||
        vehiclePart(read,17,material)!=VehiclePart::Driver) return false;
    if (!group.bind(read,queues,17) || group.count>128) return false;
    const auto count=group.count;
    packet.material.part=VehiclePart::Driver;
    packet.material.baseColor=baseColor(read,material);
    packet.material.cubes[0]=baseColor(read,material+4);
    if (!packet.material.baseColor || !packet.material.cubes[0]) return false;
    size_t budget=remaining;
    std::array<std::array<uint32_t,2>,128> updates;
    for (unsigned i=0;i<count;++i) {
        uint32_t words[4],owner,descriptor[2];
        if (!group.record(read,i,words)) return false;
        uint32_t object=words[0],pose=words[1];
        if (!object || object>UINT32_MAX-51 || !read(object,&owner,4) || owner!=material ||
            !writable(object+4,4) || !pose || pose>UINT32_MAX-7 || !read(pose,descriptor,8)) return false;
        // c37..c252 fit 54 complete bone matrices.
        std::array<Matrix,54> bones;
        auto n=descriptor[0],data=descriptor[1];
        if (!n || n>bones.size() || !data || data>UINT32_MAX-(64*n-1)) return false;
        for (unsigned j=0;j<n;++j) if (!transform(read,data+64*j,bones[j])) return false;
        Mesh mesh;
        if (!readMesh(read,{object,0,0,identity},i,mesh,budget)) return false;
        budget-=mesh.updatedVertices.size()+mesh.updatedIndices.size();
        if (!packet.add(std::move(mesh))) return false;
        auto& item=packet.items.back();
#ifdef FO2_OBSERVE_AB
        if (!sceneab::driver(object,pose,item,bones.data(),n,budget)) return false;
#else
        if (!skinDriver(item,bones.data(),n,budget)) return false;
#endif
        item.motionKey=(uint64_t(object)<<32)|pose;
        updates[i]={object+4,pose};
    }
    if (!submit(std::move(packet))) return false;
    // Preserve the original loop's descriptor assignment only on success.
    for (unsigned i=0;i<count;++i) write(updates[i][0],updates[i][1]);
    remaining=budget;
    return true;
}
}
