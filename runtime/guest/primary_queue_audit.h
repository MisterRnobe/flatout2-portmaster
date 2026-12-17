#pragma once
#include "node_mirror.h"
#include "scene_records.h"
#include "../scene/primary_queues.h"
#include <cstdio>

namespace fo2guest {
struct PrimaryQueueAudit {
    using Plan=fo2scene::PrimaryQueues;
    using Visit=Plan::Visit;
    Plan plan;
    std::vector<Visit> order;
    SceneRecords records;
    uint64_t views=0,invalid=0,predicted=0,matched=0,sorted=0,declined=0,consumed=0,shadowViews=0;
    std::array<uint64_t,7> treeReads{};
    bool ready=false,owned=false;
    uint64_t bypassed[5]{},produced=0;

    // Project host counts into the address domain used for sorting. Guest
    // storage remains empty, including while a bucket is being consumed.
    uint32_t limit(unsigned slot,uint32_t guestEnd) const {
        if (!owned || !ready || slot>=records.size() || records[slot].empty()) return guestEnd;
        return guestEnd+uint32_t(records[slot].size()*16);
    }

    bool emptyInput(const NodeMirror::Slots& slots) const {
        for (auto& s:slots)
            if (s.begin!=s.end || s.limit<s.begin || (s.limit-s.begin)%16 || (!s.begin && s.limit)) return false;
        return true;
    }

    bool publish(const NodeMirror& mirror) {
        if (!emptyInput(mirror.inventorySlots) || treeInput.records) return false;
        ranges=mirror.inventorySlots;
        for (unsigned i=0;i<records.size();++i) {
            auto& out=records[i];
            out.clear();
            auto& span=ranges[i];
            if (plan.buckets[i].size()>(span.limit-span.begin)/16) return false;
            for (auto& d:plan.buckets[i]) {
                if (!d.mesh || d.mesh>mirror.addresses.size() || d.transform>mirror.addresses.size()) return false;
                out.push_back({mirror.addresses[d.mesh-1],d.transform ? mirror.addresses[d.transform-1] : 0,
                               d.key,d.flags});
            }
            span.end+=uint32_t(out.size()*16);
            produced+=out.size();
        }
        ++views;
        ready=true;
        return true;
    }

    void reportOwned() const {
        std::fprintf(stderr,"[FO2 PRODUCER] views=%llu invalid=%llu nodes=%llu surfaces=%llu instances=%llu trees=%llu "
            "projectors=%llu produced=%llu sorted=%llu consumed=%llu declined=%llu shadowViews=%llu",
            views,invalid,bypassed[0],bypassed[1],bypassed[2],bypassed[3],bypassed[4],
            produced,sorted,consumed,declined,shadowViews);
        for (unsigned i=0;i<treeReads.size();++i) std::fprintf(stderr," slot%u=%llu",10+i,treeReads[i]);
        std::fprintf(stderr,"\n");
    }

    // The two lifted foliage loops sort 32-bit record addresses. Treat
    // them as offsets into the bound host sequence, even after sorting.
    struct TreeInput {
        const std::vector<SceneRecord>* records=nullptr;
        uint32_t slot=0,base=0;
        size_t depths=0,alphas=0;
        bool word(uint32_t address,uint32_t& value) {
            auto offset=address-base;
            if (!records || address<base || offset%4 || offset/16>=records->size()) return false;
            value=(*records)[offset/16][(offset%16)/4];
            depths+=offset%16==8;
            alphas+=offset%16==12;
            return true;
        }
    } treeInput;
    TreeInput* bindTree(uint32_t slot,uint32_t begin,uint32_t end) {
        if (slot<13 || slot>16 || treeInput.records) return nullptr;
        auto bucket=take(slot,begin,end);
        if (!bucket) return nullptr;
        treeInput={bucket,slot,begin};
        return &treeInput;
    }
    void finishTree() {
        auto slot=treeInput.slot;
        auto count=records[slot].size();
        if (treeInput.depths!=count || treeInput.alphas!=count) ++invalid;
        else treeReads[slot-10]+=count;
        records[slot].clear();
        treeInput={};
    }
    NodeMirror::Slots ranges{};

    // Guest addresses remain available for verification and declined groups.
    // Bind each verified sequence only once and only to its original span.
    const std::vector<NodeMirror::Record>* take(unsigned slot,uint32_t begin,uint32_t end) {
        if (!ready || slot>=ranges.size() || begin>=end || ranges[slot].begin!=begin ||
            ranges[slot].end!=end || end-begin!=records[slot].size()*16) {
            ++declined;
            return nullptr;
        }
        ranges[slot]={};
        return &records[slot];
    }

    bool assemble(const NodeMirror& mirror,uint32_t base,uint32_t count,
                  const fo2scene::TreePlan& trees,const fo2scene::VehicleDraws& vehicles) {
        const auto& view=mirror.view;
        order.clear();
        uint32_t regular=0,instance=0;
        using Source=fo2scene::CandidateNode::Source;
        while (instance<view.nodes.size() && view.nodes[instance].source!=Source::TrackInstance) ++instance;
        const auto regularEnd=instance;
        for (auto v:mirror.traversal) {
            if (v.type==0x67d558) {
                if (v.node<base || (v.node-base)%36 || (v.node-base)/36>=count) return false;
                order.push_back({Visit::Surface,(v.node-base)/36});
            } else if (v.type==0x67d550) {
                if (instance>=view.nodes.size() || mirror.addresses[view.nodes[instance].id-1]!=v.node) return false;
                order.push_back({Visit::Node,instance++});
            } else if (regular<regularEnd && mirror.addresses[view.nodes[regular].id-1]==v.node) {
                order.push_back({Visit::Node,regular++});
            }
        }
        if (regular!=regularEnd || instance!=view.nodes.size()) return false;
        Plan::Limits limits;
        for (unsigned i=0;i<limits.size();++i) {
            auto& s=mirror.inventorySlots[i];
            if (s.limit<s.begin || (s.limit-s.begin)%16) return false;
            limits[i]=(s.limit-s.begin)/16;
        }
        return plan.build(view,order,limits,trees,vehicles);
    }

    void compare(const NodeMirror& mirror,uint32_t base,uint32_t count,
                 const fo2scene::TreePlan& trees,const fo2scene::VehicleDraws& vehicles,bool valid) {
        ready=false;
        if (treeInput.records) { treeInput={}; ++invalid; }
        ++views;
        if (!valid || !assemble(mirror,base,count,trees,vehicles)) {
            ++invalid;
            return;
        }
        bool equal=true;
        for (unsigned i=0;i<records.size();++i) {
            records[i].clear();
            const auto& actual=mirror.view.buckets[i];
            const auto& built=plan.buckets[i];
            predicted+=built.size();
            if (actual.size()!=built.size()) equal=false;
            for (size_t j=0;j<built.size();++j) {
                const auto& d=built[j];
                if (j>=actual.size()) break;
                const auto& a=actual[j];
                if (a.mesh!=d.mesh || a.material!=d.material || a.transform!=d.transform ||
                    a.depthKey!=d.key || a.flags!=d.flags) {
                    equal=false;
                    continue;
                }
                records[i].push_back({mirror.addresses[d.mesh-1],d.transform ? mirror.addresses[d.transform-1] : 0,
                                      d.key,d.flags});
                ++matched;
            }
        }
        if (equal) ranges=mirror.inventorySlots;
        ready=equal;
        if (!equal) ++invalid;
    }
    void report() const {
        for (unsigned i=0;i<treeReads.size();++i)
            std::fprintf(stderr,"[FO2 TREE INPUT] slot=%u records=%llu\n",10+i,treeReads[i]);
        std::fprintf(stderr,"[FO2 PRIMARY] views=%llu invalid=%llu predicted=%llu matched=%llu sorted=%llu declined=%llu consumed=%llu shadowViews=%llu\n",
                     views,invalid,predicted,matched,sorted,declined,consumed,shadowViews);
    }
};
}
