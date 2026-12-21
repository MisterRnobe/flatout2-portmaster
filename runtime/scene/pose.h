#pragma once
#include "live.h"
#include <cmath>

namespace fo2scene {
// A posed stream uses the same position, normal, UV layout for raster,
// previous-frame reprojection and geometry consumers on other backends.
struct PosedVertex { float p[3],n[3],uv[2]; };
static_assert(sizeof(PosedVertex)==32);

template<class Pose> bool poseVertices(Item& item,size_t& budget,Pose pose) {
    auto& m=item.mesh;
    size_t bytes=size_t(m.vertices)*sizeof(PosedVertex);
    if (!item.valid() || bytes>budget) return false;
    auto stream=std::make_shared<Resource>();
    stream->dynamic=true;
    stream->bytes.resize(bytes);
    if (auto* s=fo2render::geometryMetrics()) s->pose+=bytes;
    auto src=item.vertices().data()+size_t(item.first())*m.stride;
    for (unsigned i=0;i<m.vertices;++i,src+=m.stride) {
        PosedVertex v;
        if (!pose(src,v)) return false;
        for (auto x:v.p) if (!std::isfinite(x)) return false;
        for (auto x:v.n) if (!std::isfinite(x)) return false;
        std::memcpy(stream->bytes.data()+i*sizeof(v),&v,sizeof(v));
    }
    item.vertex=std::move(stream);
    m.updatedVertices={};
    m.base=m.vb=0;
    m.stride=sizeof(PosedVertex);
    m.uvOffset=24;
    item.bounded=false;
    budget-=bytes;
    return true;
}

inline bool springPose(Item& item,VehiclePart part,float value,size_t& budget) {
    if (!isSpring(part) || !vehiclePartLayout(item.mesh) || !std::isfinite(value)) return false;
    return poseVertices(item,budget,[&](const uint8_t* src,PosedVertex& v) {
        std::memcpy(&v,src,sizeof v);
        // Both spring programs leave the authored normals unchanged.
        if (part==VehiclePart::ScaleSpring) v.p[1]*=value;
        else v.p[1]+=v.p[0]*value;
        return true;
    });
}

// Two influences per vertex. Store the posed coordinates relative to the
// root translation so motion history can also detect discontinuous jumps.
struct Influence { unsigned bone; float weight; };
inline bool skinDriver(Item& item,const Matrix* bones,unsigned count,size_t& budget) {
    if (!count || count>54 || !bones || item.mesh.stride!=36 || item.mesh.uvOffset!=28) return false;
    Matrix world=identity;
    for (unsigned j=0;j<3;j++) world[12+j]=bones[0][12+j];
    if (!poseVertices(item,budget,[&](const uint8_t* src,PosedVertex& v) {
        float raw[6];
        std::memcpy(raw,src,sizeof raw);
        std::memcpy(v.uv,src+28,sizeof v.uv);
        const auto* bgra=src+24;
        // pro_skin uses c32=(1021.8,1,1021.8,1) and truncates byte/255*c32
        // to a row address. For the supported palette this is 4*bone.
        Influence pair[]={{bgra[0],bgra[1]/255.f},{bgra[2],bgra[3]/255.f}};
        float q[4]{},n[3]{};
        for (auto influence:pair) {
            if (!influence.weight) continue;
            if (influence.bone>=count) return false;
            auto& b=bones[influence.bone];
            for (unsigned j=0;j<4;j++) {
                q[j]+=influence.weight*(raw[0]*b[j]+raw[1]*b[4+j]+raw[2]*b[8+j]+b[12+j]);
                if (j<3) n[j]+=influence.weight*(raw[3]*b[j]+raw[4]*b[4+j]+raw[5]*b[8+j]);
            }
        }
        float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if (!(q[3]>1e-6f) || !(length>1e-8f)) return false;
        for (unsigned j=0;j<3;j++) {
            v.p[j]=q[j]/q[3]-world[12+j];
            v.n[j]=n[j]/length;
        }
        return true;
    })) return false;
    item.mesh.world=world;
    return true;
}
}
