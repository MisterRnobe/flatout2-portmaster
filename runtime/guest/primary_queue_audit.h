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
    uint64_t views=0,invalid=0,sorted=0,declined=0,consumed=0,shadowViews=0;
    std::array<uint64_t,7> treeReads{};
    bool ready=false,owned=false;
    uint64_t bypassed[5]{},produced=0;

    std::array<bool,20> bound{};
    bool publish(const NodeMirror& mirror) {
        if (treeInput.records || plan.dropped) return false;
        for (const auto& bucket:plan.buckets)
            for (const auto& d:bucket)
                if (!d.mesh || d.mesh>mirror.addresses.size() || d.transform>mirror.addresses.size()) return false;
        bound.fill(false);
        for (unsigned i=0;i<records.size();++i) {
            records[i]={&plan.buckets[i],&mirror.addresses};
            produced+=records[i].size();
        }
        ++views;
        ready=true;
        return true;
    }

    void reportOwned() const {
        std::fprintf(stderr,"[FO2 PRODUCER] views=%llu invalid=%llu nodes=%llu surfaces=%llu instances=%llu trees=%llu "
            "projectors=%llu produced=%llu sorted=%llu consumed=%llu declined=%llu shadowViews=%llu"
            " slot10=%llu slot11=%llu slot12=%llu slot13=%llu slot14=%llu slot15=%llu slot16=%llu\n",
            views,invalid,bypassed[0],bypassed[1],bypassed[2],bypassed[3],bypassed[4],
            produced,sorted,consumed,declined,shadowViews,
            treeReads[0],treeReads[1],treeReads[2],treeReads[3],treeReads[4],treeReads[5],treeReads[6]);
    }

    // A detail record can expand to several quads. Retire records only
    // after both passes of their batch have reached the native queue.
    struct TreeInput {
        const SceneBucket* records=nullptr;
        uint32_t slot=0;
        size_t submitted=0;
    } treeInput;
    TreeInput* bindTree(uint32_t slot) {
        if (slot<13 || slot>16 || treeInput.records) return nullptr;
        auto bucket=take(slot);
        if (!bucket) return nullptr;
        treeInput={bucket,slot};
        return &treeInput;
    }
    void finishTree() {
        auto slot=treeInput.slot;
        auto count=records[slot].size();
        if (treeInput.submitted!=count) ++invalid;
        else treeReads[slot-10]+=count;
        records[slot].clear();
        treeInput={};
    }
    const SceneBucket* take(unsigned slot) {
        if (!ready || slot>=records.size() || bound[slot] || records[slot].empty()) {
            ++declined;
            return nullptr;
        }
        bound[slot]=true;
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
        // The plan already enforces a 65536-draw budget for the entire view.
        limits.fill(65536);
        return plan.build(view,order,limits,trees,vehicles);
    }
};
}
