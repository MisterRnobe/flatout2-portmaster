#pragma once
#include "live.h"

namespace fo2scene {
struct MotionView {
    Matrix camera,projection;
    unsigned width,height;
    uint64_t frame;
};
inline bool consecutive(const MotionView& a,const MotionView& b) {
    if (!a.width || !a.height || a.width!=b.width || a.height!=b.height || a.frame+1!=b.frame ||
        a.projection[11]!=b.projection[11] || std::abs(b.projection[14])<1e-6f) return false;
    float distance=0,forward=0,up=0;
    for (unsigned i=0;i<3;i++) {
        float d=a.camera[12+i]-b.camera[12+i];
        distance+=d*d;
        forward+=a.camera[8+i]*b.camera[8+i];
        up+=a.camera[4+i]*b.camera[4+i];
    }
    return distance<144 && forward>.8f && up>.8f;
}
// Previous positions must outlive the upload pages of the last command
// buffer. Pin immutable snapshots, copy only the active range of CPU streams.
struct MotionPose {
    Matrix world;
    Snapshot vertex,index;
    size_t vertexOffset,indexOffset;
    unsigned stride,count,minimum,vertices;
    std::weak_ptr<fo2render::Image> texture;
    bool strip,ambiguous;
    // Called only for a matching mesh. Ignore normals, UVs and padding.
    bool positionsChanged(const Item& item) const {
        auto a=vertex->bytes.data()+vertexOffset;
        auto b=item.vertices().data()+size_t(item.first())*stride;
        for (size_t i=0;i<vertices;i++)
            if (std::memcmp(a+i*stride,b+i*stride,3*sizeof(float))) return true;
        return false;
    }
    bool matches(const Item& item,const std::shared_ptr<fo2render::Image>& color) const {
        auto& m=item.mesh;
        // Compare control blocks, including expired images. An allocator
        // can reuse both the game handle and the raw image address.
        if (ambiguous || texture.owner_before(color) || color.owner_before(texture) ||
            vertices!=m.vertices || stride!=m.stride ||
            count!=item.count() || strip!=m.strip || minimum!=m.minimum) return false;
        for (unsigned i=12;i<15;i++) if (std::abs(world[i]-m.world[i])>12) return false;
        size_t offset=2ull*m.start;
        return (index==item.index && offset==indexOffset) ||
            !std::memcmp(index->bytes.data()+indexOffset,item.indices().data()+offset,2ull*count);
    }
};
struct MotionHistory {
    MotionView current{},previous{};
    bool valid=false;
    std::unordered_map<uint64_t,MotionPose> old,now;
    size_t copied=0;
    void begin(const MotionView& view) {
        previous=current;
        current=view;
        valid=consecutive(previous,current);
        old.swap(now);
        now.clear();
        if (!valid) old.clear();
        copied=0;
    }
    const MotionPose* record(const Item& item,const std::shared_ptr<fo2render::Image>& color) {
        const auto& m=item.mesh;
        if (!item.motionKey) return nullptr;
        auto found=now.find(item.motionKey);
        if (found!=now.end()) {
            found->second.ambiguous=true;
            return nullptr;
        }
        size_t bytes=size_t(m.vertices)*m.stride,indices=2ull*item.count();
        if (now.size()>=8192 || copied+(!item.vertex?bytes:0)+(!item.index?indices:0)>(16u<<20)) return nullptr;
        MotionPose pose{m.world,item.vertex,item.index,size_t(item.first())*m.stride,2ull*m.start,
                        m.stride,item.count(),m.minimum,m.vertices,color,m.strip,false};
        auto pin=[&](Snapshot& snapshot,size_t& offset,size_t size,const std::vector<uint8_t>& data){
            if (snapshot) return;
            auto owned=std::make_shared<Resource>();
            owned->dynamic=true;
            owned->bytes.assign(data.begin()+offset,data.begin()+offset+size);
            snapshot=owned;
            offset=0;
            copied+=size;
            if (auto* s=fo2render::geometryMetrics()) s->motion+=size;
        };
        pin(pose.vertex,pose.vertexOffset,bytes,item.vertices());
        pin(pose.index,pose.indexOffset,indices,item.indices());
        now.emplace(item.motionKey,std::move(pose));
        auto it=old.find(item.motionKey);
        return it!=old.end() && it->second.matches(item,color) ? &it->second : nullptr;
    }
};
}
