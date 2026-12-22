#pragma once
#include "../scene/candidates.h"
#include <algorithm>
#include <cstring>

namespace fo2guest {
// Own input handles and the ordered traversal for a single camera.
struct NodeMirror {
    struct Slot { uint32_t begin,end,limit,padding; };
    using Record=std::array<uint32_t,4>;
    using Slots=std::array<Slot,20>;
    fo2scene::CandidateView view;
    uint32_t queues=0,camera=0;
    bool counted=false;
    uint32_t visibleContext=0;
    struct Visible { uint32_t node,type; };
    std::vector<Visible> traversal;
    std::vector<uint32_t> instanceNodes,treeNodes;
    std::vector<uint32_t> addresses;

private:
    // Slots hold one-based indices into addresses. No deletion until reset,
    // so a zero terminates a probe and growing never changes a guest handle.
    std::vector<uint32_t> slots;
    size_t locate(uint32_t address) const {
        const uint32_t mixed=address*0x9e3779b9u;
        const size_t mask=slots.size()-1;
        size_t slot=(mixed^(mixed>>16))&mask;
        while (slots[slot] && addresses[slots[slot]-1]!=address)
            slot=(slot+1)&mask;
        return slot;
    }

public:
    void reset(uint32_t q=0,uint32_t cam=0) {
        counted=false;
        visibleContext=0;
        traversal.clear();
        instanceNodes.clear();
        treeNodes.clear();
        queues=q;
        camera=cam;
        view.reset();
        if (!addresses.empty()) std::fill(slots.begin(),slots.end(),0);
        addresses.clear();
    }
    void visit(uint32_t node,uint32_t type) {
        traversal.push_back({node,type});
        if (type==0x67d550) instanceNodes.push_back(node);
        if (type==0x67b190) treeNodes.push_back(node);
    }

    uint32_t handle(uint32_t address) {
        if (!address) return 0;
        if (slots.empty()) slots.resize(256);
        auto slot=locate(address);
        if (slots[slot]) return slots[slot];
        if (addresses.size()>=slots.size()/2) {
            slots.assign(slots.size()*2,0);
            for (size_t i=0;i<addresses.size();++i)
                slots[locate(addresses[i])]=uint32_t(i+1);
            slot=locate(address);
        }
        addresses.push_back(address);
        return slots[slot]=uint32_t(addresses.size());
    }
    template<class Read>
    bool model(Read read,uint32_t address,fo2scene::CandidateModel& out) {
        if (!address) return true;
        uint32_t range[2];
        if (address>UINT32_MAX-0x37 || !read(address+0x30,range,8) ||
            range[1]<range[0] || (range[1]-range[0])%4 || (!range[0] && range[1])) return false;
        out.model=handle(address);
        out.first=uint32_t(view.meshes.size());
        out.count=(range[1]-range[0])/4;
        if (out.count>8192 || out.first+out.count>65536) return false;
        for (auto p=range[0];p<range[1];p+=4) {
            uint32_t mesh,header[3];
            if (!read(p,&mesh,4) || !mesh || mesh>UINT32_MAX-11 || !read(mesh,header,12)) return false;
            view.meshes.push_back({handle(mesh),handle(header[0]),header[2]&255,bool(header[2]&0x10000)});
        }
        return true;
    }

    template<class Read>
    bool levels(Read read,uint32_t table,fo2scene::CandidateNode& candidate) {
        if (table>UINT32_MAX-31 || !read(table+24,&candidate.count,4) ||
            candidate.count>candidate.levels.size() || !read(table+28,&candidate.forced,4)) return false;
        for (unsigned i=0;i<candidate.count;++i) {
            auto& level=candidate.levels[i];
            uint32_t address;
            if (!read(table+i*8,&address,4) || !read(table+4+i*8,&level.threshold,4) ||
                (i && !std::isfinite(level.threshold)) || !model(read,address,level)) return false;
        }
        return true;
    }

    template<class Read>
    bool capture(Read read,uint32_t node) {
        auto first=view.meshes.size();
        auto bones=view.bones.size();
        auto invalid=[&] { view.bones.resize(bones); view.meshes.resize(first); return false; };
        uint32_t flags,local;
        if (!node || node>UINT32_MAX-0x11b || !read(node+0x10,&flags,4)) return invalid();
        if (flags&2) return true; // Hidden nodes do not emit a candidate.
        if (!read(node+0x118,&local,4)) return invalid();
        fo2scene::CandidateNode candidate;
        fo2scene::Matrix current;
        float scale;
        if (view.nodes.size()>=16384 || !camera || camera>UINT32_MAX-0x11f ||
            !read(camera+0x80,current.data(),64) || !read(camera+0x11c,&scale,4) ||
            (!view.nodes.empty() && (current!=view.camera || scale!=view.scale)) ||
            !read(node+0x80,candidate.world.data(),64) || !read(node+12,&candidate.flags,4)) return invalid();
        for (auto v:current) if (!std::isfinite(v)) return invalid();
        for (auto v:candidate.world) if (!std::isfinite(v)) return invalid();
        view.camera=current;
        view.scale=scale;
        candidate.id=handle(node);
        const auto transform=node+(local ? 0x114 : 0x80);
        candidate.transform=handle(transform);
        if (!levels(read,node+0xf0,candidate)) return invalid();
        uint32_t lod;
        float depth;
        if (!view.select(candidate,lod,depth)) return invalid();
        auto& level=candidate.levels[lod];
        if (local) {
            candidate.source=fo2scene::CandidateNode::Source::Driver;
            if (level.count && !palette(read,transform,candidate)) return invalid();
        }
        view.nodes.push_back(candidate);
        return true;
    }

    template<class Read,class Target>
    bool palette(Read read,uint32_t address,Target& draw) {
        uint32_t descriptor[2];
        if (!address || address>UINT32_MAX-7 || !read(address,descriptor,8) || !descriptor[0] || descriptor[0]>54 ||
            !descriptor[1] || descriptor[1]>UINT32_MAX-(descriptor[0]*64-1) ||
            view.bones.size()+descriptor[0]>8192) return false;
        draw.firstBone=uint32_t(view.bones.size());
        draw.boneCount=descriptor[0];
        for (unsigned j=0;j<draw.boneCount;++j) {
            fo2scene::Matrix bone;
            if (!read(descriptor[1]+64*j,bone.data(),64)) return false;
            for (float v:bone) if (!std::isfinite(v)) return false;
            view.bones.push_back(bone);
        }
        return true;
    }
};
}
