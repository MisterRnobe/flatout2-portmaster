#pragma once
#include <algorithm>
#include "scene_records.h"
#include <cstdint>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace fo2guest {
enum class SortOrder { Material, TwoPass, Depth };

struct SceneSort {
    struct Entry {
        uint32_t source, material, depth, buffer, flags, key;
    };
    std::vector<Entry> entries;
    std::unordered_map<uint32_t,uint32_t> keys;

    // 5513B0 orders the raw float representation, including signed zeros.
    static uint32_t depthKey(uint32_t bits) {
        return bits ^ (bits>>31 ? UINT32_MAX : 0x80000000u);
    }

    template<class Read>
    bool prepare(Read read,uint32_t begin,uint32_t end,SortOrder order) {
        if (!begin || end<=begin || (end-begin)%16) return false;
        return sort(read,(end-begin)/16,order,[&](uint32_t i,SceneRecord& record) {
            return read(begin+i*16,record.data(),16);
        });
    }
    template<class Read>
    bool prepare(Read read,const SceneBucket& bucket,SortOrder order) {
        return sort(read,bucket.size(),order,[&](uint32_t i,SceneRecord& record) {
            record=bucket[i];
            return true;
        });
    }
    template<class Read,class Fetch>
    bool sort(Read read,size_t count,SortOrder order,Fetch fetch) {
        entries.clear();
        keys.clear();
        if (!count || count>65536) return false;
        entries.reserve(count);
        for (uint32_t i=0;i<count;++i) {
            SceneRecord record;
            uint32_t m=0,vb=0;
            if (!fetch(i,record)) return false;
            if (!record[0] || record[0]>UINT32_MAX-0x27 ||
                !read(record[0],&m,4) || !m || m>UINT32_MAX-0x97) return false;
            if (order==SortOrder::Material && !read(record[0]+0x24,&vb,4)) return false;
            auto depth=depthKey(record[2]);
            entries.push_back({i,m,order==SortOrder::Material ? depth : ~depth,vb,
                               record[3]&0xffff0001u,0});
        }
        std::stable_sort(entries.begin(),entries.end(),[](auto& a,auto& b){return a.depth<b.depth;});
        if (order==SortOrder::Depth) return true;

        // Number transient materials in depth order without touching guest scratch fields.
        uint32_t sequence=0;
        for (auto& e:entries) {
            const auto m=e.material;
            auto result=keys.emplace(m,0);
            auto& key=result.first->second;
            if (result.second) {
                if (!read(m+0x94,&key,4)) return false;
                if (!key) {
                    if (++sequence>1023) return false;
                    uint32_t program=2,texture=0;
                    if (order==SortOrder::TwoPass) {
                        if (!read(m+0x88,&program,4)) return false;
                    } else {
                        uint32_t t=0,effect=0;
                        if (!read(m,&t,4) || !read(m+16,&effect,4) ||
                            (t && (t>UINT32_MAX-27 || !read(t+24,&texture,4))) ||
                            (effect && (effect>UINT32_MAX-11 || !read(effect+8,&program,4)))) return false;
                    }
                    key=(program<<24)|(texture<<10)|sequence;
                }
            }
            e.key=key;
            if (order==SortOrder::TwoPass) e.flags=0;
        }
        // Equivalent to stable passes over flags, vertex buffer and finally material.
        std::stable_sort(entries.begin(),entries.end(),[](auto& a,auto& b){
            return std::tie(a.key,a.buffer,a.flags)<std::tie(b.key,b.buffer,b.flags);
        });
        return true;
    }

    size_t groupEnd(size_t start) const {
        auto end=start+1;
        while (end<entries.size() && entries[end].material==entries[start].material) ++end;
        return end;
    }
};
}
