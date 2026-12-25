#pragma once
#include "../scene/box4.h"
#include "../scene/track_selection.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace fo2guest {
inline void profileBoxes(const std::vector<fo2scene::TrackSurface>& surfaces,
                         const fo2scene::Matrix& camera,const fo2scene::Matrix& p) {
    using namespace fo2scene;
    static const bool enabled=std::getenv("FO2_BOX_PROFILE")!=nullptr;
    if (!enabled || surfaces.empty()) return;
    static thread_local unsigned frame=0, mismatch=0, total=0;
    if (frame>=480) return;
    for (auto& s:surfaces) mismatch+=s.visible!=visibleBoxScalar(s.box,camera,p);
    total+=surfaces.size();
    if (++frame%40) return;
    for (bool packed:{false,true,true,false}) {
        unsigned hits=0;
        auto start=std::chrono::steady_clock::now();
        if (packed) {
            for (auto& s:surfaces) hits+=visibleBox4(s.box,camera,p);
        } else {
            for (auto& s:surfaces) hits+=visibleBoxScalar(s.box,camera,p);
        }
        double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
        std::fprintf(stderr,"[BOX4] frame=%u count=%zu total=%u mismatch=%u packed=%d hits=%u us=%.2f\n",
                     frame,surfaces.size(),total,mismatch,int(packed),hits,us);
    }
}
}
