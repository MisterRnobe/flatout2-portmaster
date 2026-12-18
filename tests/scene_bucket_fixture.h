#pragma once
#include "../runtime/guest/scene_records.h"

struct BucketFixture {
    std::vector<fo2guest::SceneBucket::Draw> draws;
    std::vector<uint32_t> handles;
    void add(fo2guest::SceneRecord record) {
        handles.push_back(record[0]);
        auto mesh=uint32_t(handles.size());
        if (record[1]) handles.push_back(record[1]);
        draws.push_back({mesh,0,record[1] ? uint32_t(handles.size()) : 0,record[2],record[3]});
    }
    fo2guest::SceneBucket view() const { return {&draws,&handles}; }
};
