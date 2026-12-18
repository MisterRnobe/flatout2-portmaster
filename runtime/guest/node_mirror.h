#pragma once
#include "../scene/candidates.h"
#include <cstring>
#include <unordered_map>

namespace fo2guest {
// Read-only adapter for 0054CD20. This method only calls the LOD selector,
// so its entry and return delimit one writer even when slots already contain work.
struct NodeMirror {
    struct Stats {
        uint64_t visits=0, regular=0, hidden=0, local=0, other=0, invalid=0, empty=0;
        uint64_t filtered=0, full=0, predicted=0, actual=0, mismatches=0;
        uint64_t meshes=0, bounded=0, lod[3]{};
        uint64_t views=0, covered=0, draws=0, unmatched[20]{};
    } stats;
    struct Slot { uint32_t begin,end,limit,padding; };
    using Record=std::array<uint32_t,4>;
    using Slots=std::array<Slot,20>;
    fo2scene::CandidateView view;
    uint32_t queues=0,camera=0;
    size_t boundBudget=0;
    Slots before{};
    std::array<std::vector<Record>,20> expected;
    struct Append { uint32_t address,node; Record record; };
    std::array<std::vector<Append>,20> matched;
    bool counted=false;
    uint32_t visibleContext=0;
    struct Visible { uint32_t node,type; };
    std::vector<Visible> traversal;
    std::vector<uint32_t> instanceNodes,treeNodes;
    Slots inventorySlots{};
    std::unordered_map<uint32_t,uint32_t> handles;
    std::vector<uint32_t> addresses;

    void reset(uint32_t q=0,uint32_t cam=0) {
        counted=false;
        visibleContext=0;
        traversal.clear();
        instanceNodes.clear();
        treeNodes.clear();
        for (auto& list:matched) list.clear();
        queues=q;
        camera=cam;
        view.reset();
        boundBudget=16u<<20;
        handles.clear();
        addresses.clear();
    }
    void visit(uint32_t node,uint32_t type) {
        traversal.push_back({node,type});
        if (type==0x67d550) instanceNodes.push_back(node);
        if (type==0x67b190) treeNodes.push_back(node);
    }

    // 004CA1F3 traverses the same list for all primary view producers.
    // Keep addresses inside this adapter and preserve repeated entries.
    template<class Read>
    bool visible(Read read,uint32_t context) {
        if (visibleContext) return visibleContext==context;
        uint32_t range[2];
        float scale;
        if (!context || context>UINT32_MAX-0x1af || !read(context+0x1a8,range,8) ||
            !range[1] || range[0]<range[1] || (range[0]-range[1])%8 || (range[0]-range[1])/8>16384 ||
            !camera || camera>UINT32_MAX-0x11f || !read(camera+0x11c,&scale,4) ||
            !std::isfinite(scale) || (!view.nodes.empty() && scale!=view.scale)) return false;
        traversal.clear();
        instanceNodes.clear();
        treeNodes.clear();
        for (auto p=range[1];p<range[0];p+=8) {
            uint32_t node,type;
            if (!read(p,&node,4) || !node || !read(node,&type,4)) return false;
            visit(node,type);
        }
        view.scale=scale;
        visibleContext=context;
        return true;
    }

    uint32_t handle(uint32_t address) {
        if (!address) return 0;
        auto pair=handles.emplace(address,uint32_t(addresses.size()+1));
        if (pair.second) addresses.push_back(address);
        return pair.first->second;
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
    bool begin(Read read,uint32_t node,uint32_t stack) {
        if (!queues) return false;
        uint32_t args[3];
        if (stack>UINT32_MAX-15 || !read(stack+4,args,12)) { ++stats.invalid; return false; }
        if (args[0]!=camera || args[2]!=queues) { ++stats.visits; ++stats.other; return false; }
        return capture(read,node,true);
    }

    template<class Read>
    bool capture(Read read,uint32_t node,bool predict) {
        ++stats.visits;
        auto first=view.meshes.size();
        auto bones=view.bones.size();
        auto invalid=[&] { view.bones.resize(bones); view.meshes.resize(first); ++stats.invalid; return false; };
        uint32_t flags,local;
        if (!node || node>UINT32_MAX-0x11b || !read(node+0x10,&flags,4)) return invalid();
        if (flags&2) { ++stats.hidden; return false; }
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
        if (predict && !predictAppends(read,level,transform,depth,candidate.flags,local!=0)) return invalid();
        view.nodes.push_back(candidate);
        if (local) ++stats.local;
        else { ++stats.regular; ++stats.lod[lod]; }
        if (!level.count) ++stats.empty;
        return true;
    }

    template<class Read>
    bool predictAppends(Read read,const fo2scene::CandidateModel& level,uint32_t transform,
                        float depth,uint32_t flags,bool local) {
        if (queues>UINT32_MAX-sizeof(before)+1 || !read(queues,before.data(),sizeof(before))) return false;
        uint32_t key;
        std::memcpy(&key,&depth,4);
        for (auto& list:expected) list.clear();
        for (unsigned i=0;i<level.count;++i) {
            const auto& mesh=view.meshes[level.first+i];
            if (!local && mesh.hidden) { ++stats.filtered; continue; }
            const auto bucket=local ? 17u : mesh.bucket;
            if (bucket>=before.size()) return false;
            auto& slot=before[bucket];
            auto& list=expected[bucket];
            if (slot.end<slot.begin || slot.limit<slot.end || (slot.limit-slot.end)%16) return false;
            if (list.size()==(slot.limit-slot.end)/16) { ++stats.full; continue; }
            list.push_back({addresses[mesh.mesh-1],transform,key,flags});
        }
        return true;
    }

    template<class Read>
    void end(Read read) {
        Slots after;
        if (!read(queues,after.data(),sizeof(after))) { ++stats.invalid; return; }
        for (size_t i=0;i<before.size();++i) {
            auto& slot=before[i];
            auto& list=expected[i];
            stats.predicted+=list.size();
            if (after[i].end==slot.end && list.empty()) continue;
            if (after[i].begin!=slot.begin || after[i].limit!=slot.limit ||
                after[i].end<slot.end || after[i].end>slot.limit || (after[i].end-slot.end)%16) {
                ++stats.invalid;
                continue;
            }
            auto count=(after[i].end-slot.end)/16;
            stats.actual+=count;
            if (count!=list.size()) { ++stats.mismatches; continue; }
            for (size_t j=0;j<count;++j) {
                Record record;
                if (!read(slot.end+16*j,record.data(),16)) { ++stats.invalid; break; }
                if (record!=list[j]) ++stats.mismatches;
                else if (!counted) matched[i].push_back({slot.end+16*uint32_t(j),uint32_t(view.nodes.size()-1),record});
            }
        }
    }
    template<class Read>
    bool snapshot(Read read,size_t slot,const Record& words,fo2scene::CandidateDraw& draw) {
        uint32_t material;
        if (!words[0] || !read(words[0],&material,4)) return false;
        draw.mesh=handle(words[0]);
        draw.material=handle(material);
        draw.depthKey=words[2];
        draw.flags=words[3];
        draw.transform=handle(words[1]);
        auto matrix=[&](uint32_t p,fo2scene::Matrix& out) {
            if (!p || p>UINT32_MAX-63 || !read(p,out.data(),64)) return false;
            for (float v:out) if (!std::isfinite(v)) return false;
            return true;
        };
        // 00553A59 stores the tree node itself. Its matrix starts at +0x10.
        if (slot==13 || slot==14) {
            uint32_t type;
            return words[1] && words[1]<=UINT32_MAX-79 && read(words[1],&type,4) &&
                   type==0x67b190 && matrix(words[1]+16,draw.world);
        }
        if (slot!=17) return !words[1] || matrix(words[1],draw.world);
        return palette(read,words[1],draw);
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
    // Inventory once, before the first sorter drains a bucket. Match by
    // slot, address and contents so identical records retain multiplicity.
    template<class Read>
    void inventory(Read read) {
        if (counted || !queues) return;
        counted=true;
        auto& slots=inventorySlots;
        if (!read(queues,slots.data(),sizeof(slots))) { ++stats.invalid; return; }
        ++stats.views;
        size_t total=0;
        for (size_t i=0;i<slots.size();++i) {
            auto& slot=slots[i];
            if (slot.end<slot.begin || slot.end>slot.limit || (slot.end-slot.begin)%16 ||
                (total+=(slot.end-slot.begin)/16)>65536) { ++stats.invalid; return; }
            auto& list=matched[i];
            size_t j=0;
            for (auto p=slot.begin;p<slot.end;p+=16) {
                Record current;
                fo2scene::CandidateDraw draw;
                if (!read(p,current.data(),16) || !snapshot(read,i,current,draw)) { ++stats.invalid; return; }
                while (j<list.size() && list[j].address<p) ++j;
                if (j<list.size() && list[j].address==p && current==list[j].record) {
                    draw.node=list[j++].node;
                    ++stats.covered;
                } else ++stats.unmatched[i];
                view.buckets[i].push_back(draw);
            }
        }
        view.complete=true;
        stats.draws+=total;
    }
};
}
