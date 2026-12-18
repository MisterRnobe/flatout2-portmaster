#pragma once
#include "../scene/view_traversal.h"
#include <algorithm>
#include <cstring>

namespace fo2guest {
// Gameplay owns the sphere lists. Stage only the bounds of marked leaves
// so both the primary walk and later cameras see the same spatial index.
struct MovingIndex {
    using Tree=fo2scene::ViewTraversal;
    struct Leaf { uint32_t address; Tree::Cell cell; };
    static_assert(sizeof(Tree::Cell)==32 && offsetof(Tree::Cell,box)==8);
    std::vector<Leaf> leaves;
    std::vector<uint8_t> mask;
    uint32_t flag=0,bits=0;
    bool pending=false;
    unsigned planned=0,published=0,compared=0,dirtyViews=0;
    unsigned long long refitted=0,empty=0,spheres=0;

    template<class Read>
    bool plan(Read read,uint32_t world) {
        leaves.clear();
        mask.clear();
        if (!world || world>UINT32_MAX-0x3f) return false;
        flag=world+0x3c;
        uint32_t dirty;
        if (!read(flag,&dirty,4)) return false;
        pending=dirty!=0;
        ++planned;
        if (!pending) return true;
        ++dirtyViews;
        uint32_t base,levels;
        if (!read(world+0x2c,&base,4) || !read(world+0x30,&bits,4) ||
            !read(world+0x34,&levels,4) || !levels || levels>9) return false;
        const uint32_t count=1u<<(2*(levels-1));
        mask.resize(count/8);
        if (mask.empty()) return true;
        if (!base || !bits || uint64_t(base)+count*sizeof(Tree::Cell)>uint64_t(UINT32_MAX)+1 ||
            !read(bits,mask.data(),mask.size())) return false;
        unsigned visited=0;
        for (unsigned byte=0;byte<mask.size();++byte) {
            for (unsigned set=mask[byte];set;set&=set-1) {
                unsigned i=byte*8+__builtin_ctz(set);
                uint32_t address=base+i*sizeof(Tree::Cell);
                Tree::Cell cell;
                if (!read(address,&cell,sizeof cell) || !(cell.link&2)) return false;
                uint32_t first=cell.link&~3u;
                if (first) {
                    if (!Tree::refit(read,first,cell.box,visited)) return false;
                    ++refitted;
                } else ++empty;
                leaves.push_back({address,cell});
            }
        }
        spheres+=visited;
        return true;
    }

    // Validate the complete write set before changing shared state. Empty
    // leaves keep their old box and are skipped by the visibility walk.
    template<class Writable,class Address>
    bool publish(Writable writable,Address address) {
        if (pending) {
            if (!writable(flag,4) || (!mask.empty() && !writable(bits,mask.size()))) return false;
            for (const auto& leaf:leaves)
                if ((leaf.cell.link&~3u) && !writable(leaf.address+8,sizeof(Tree::Box))) return false;
            for (const auto& leaf:leaves)
                if (leaf.cell.link&~3u)
                    std::memcpy(address(leaf.address+8,sizeof(Tree::Box)),&leaf.cell.box,sizeof(Tree::Box));
            if (!mask.empty()) std::memset(address(bits,mask.size()),0,mask.size());
            std::memset(address(flag,4),0,4);
        }
        ++published;
        return true;
    }
    template<class Read>
    bool compare(Read read) {
        uint32_t dirty;
        if (!read(flag,&dirty,4) || dirty) return false;
        if (!mask.empty() && (!read(bits,mask.data(),mask.size()) ||
            std::any_of(mask.begin(),mask.end(),[](uint8_t v){return v!=0;}))) return false;
        for (const auto& leaf:leaves) {
            Tree::Cell actual;
            if (!read(leaf.address,&actual,sizeof actual) ||
                std::memcmp(&actual,&leaf.cell,sizeof actual)) return false;
        }
        ++compared;
        return true;
    }
};
}
