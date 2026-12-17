#pragma once
#include "frame.h"
#include <cmath>
#include <cstring>

namespace fo2scene {
struct TreeSource {
    struct Part { uint32_t mesh=0,material=0; };
    uint32_t id=0,category=0;
    Matrix world=identity;
    Part trunk,leaves,detail,distant;
};

struct TreeLod {
    struct Band { float limit=0,end=0,start=0,rate=0; };
    std::array<Band,2> bands{};
    enum class Rounding { Nearest, Down, Up, TowardZero };
    Rounding rounding=Rounding::Nearest;
    std::vector<TreeSource> trees;
};

// Stable order within each tree pass. The transition uses signed view depth,
// retaining double precision until the depth key is stored.
struct TreePlan {
    struct Draw {
        uint32_t tree,mesh,material,transform,key,flags;
    };
    static constexpr unsigned first=10;
    std::array<std::vector<Draw>,7> buckets;
    uint32_t rejected=0,nearOnly=0,blended=0,farOnly=0;

    bool build(const TreeLod& input,const Matrix& camera,float scale) {
        for (auto& bucket:buckets) bucket.clear();
        rejected=nearOnly=blended=farOnly=0;
        for (size_t i=0;i<input.trees.size();++i) {
            const auto& tree=input.trees[i];
            unsigned group=tree.category;
            if (group>=input.bands.size()) return false;
            const auto& band=input.bands[group];
            if (!std::isfinite(band.limit) || !std::isfinite(band.start) || !std::isfinite(band.end) ||
                !std::isfinite(band.rate) || band.start>band.end || band.rate<0) return false;
            double depth=(double(tree.world[14])-camera[14])*camera[10];
            depth+=(double(tree.world[13])-camera[13])*camera[9];
            depth+=(double(tree.world[12])-camera[12])*camera[8];
            depth*=scale;
            if (!std::isfinite(depth)) return false;
            if (depth>band.limit) { ++rejected; continue; }
            uint32_t fade=0;
            if (tree.distant.mesh && depth>band.start) {
                if (depth>band.end) fade=255;
                else {
                    double alpha=(depth-band.start)*band.rate;
                    if (!(alpha>=0 && alpha<=255.5)) return false;
                    switch (input.rounding) {
                    case TreeLod::Rounding::Nearest: alpha=std::nearbyint(alpha); break;
                    case TreeLod::Rounding::Up: alpha=std::ceil(alpha); break;
                    default: alpha=std::floor(alpha); break;
                    }
                    if (alpha>255) return false;
                    fade=uint32_t(alpha);
                }
            }
            if (!fade) ++nearOnly;
            else if (fade==255) ++farOnly;
            else ++blended;
            float stored=float(depth);
            uint32_t key;
            std::memcpy(&key,&stored,sizeof key);
            auto emit=[&](unsigned slot,TreeSource::Part part,uint32_t transform,uint32_t sort,uint32_t flags) {
                if (part.mesh) buckets[slot-first].push_back({uint32_t(i),part.mesh,part.material,transform,sort,flags});
            };
            if (fade<255) {
                auto opacity=(255u-fade)<<24;
                emit(10,tree.trunk,0,0,0);
                emit(11+group,tree.leaves,0,key,opacity|0xffffff);
                emit(13+group,tree.detail,tree.id,key,opacity);
            }
            if (fade) emit(15+group,tree.distant,0,key,fade<<24);
        }
        return true;
    }
};
}
