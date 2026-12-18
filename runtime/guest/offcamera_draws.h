#pragma once
#include <algorithm>
#include "node_mirror.h"
#include "offcamera_car_scene.h"
#include "../scene/primary_queues.h"
#include "../scene/frame.h"

namespace fo2offcamera {
// Separate view-local handles and storage. No raster limits, cursors or
// previously captured poses are reused when building the ray-only list.
struct Draws {
    fo2guest::NodeMirror mirror;
    fo2scene::PrimaryQueues plan;
    std::vector<fo2scene::PrimaryQueues::Visit> order;

    template<class Read>
    void build(const Selection& selection,uint32_t camera,Read read) {
        mirror.reset(0,camera);
        order.clear();

        for (const auto& node:selection.nodes) {
            if (!mirror.capture(read,node.address))
                throw std::runtime_error("Offcamera node capture failed");
        }
        for (uint32_t i=0;i<mirror.view.nodes.size();++i)
            order.push_back({fo2scene::PrimaryQueues::Visit::Node,i});
        fo2scene::PrimaryQueues::Limits limits;
        limits.fill(65536);
        if (!plan.build(mirror.view,order,limits,{},{}) || plan.dropped)
            throw std::runtime_error("Offcamera draw planning failed");
    }

    // Only the ray collector sees these groups. Use a private transform
    // cursor instead of the renderer's shared list and world cache.
    template<class Sink>
    unsigned submit(Sink& sink) {
        unsigned submitted=0;
        for (auto& bucket:plan.buckets) {
            std::stable_sort(bucket.begin(),bucket.end(),[](const auto& a,const auto& b){
                return a.material<b.material;
            });
            for (size_t first=0,end;first<bucket.size();first=end) {
                const auto material=bucket[first].material;
                end=first+1;
                while (end<bucket.size() && bucket[end].material==material) ++end;
                const auto passes=int32_t(sink.begin(mirror.addresses.at(material-1)));
                for (int32_t pass=0;pass<passes;++pass) {
                    sink.pass(uint32_t(pass));
                    uint32_t current=0;
                    for (auto i=first;i<end;++i) {
                        const auto& d=bucket[i];
                        if (current!=d.transform) {
                            current=d.transform;
                            sink.world(mirror.addresses.at(current-1));
                        }
                        fo2scene::Instance item{};
                        item.object=mirror.addresses.at(d.mesh-1);
                        item.flags=d.flags&0xffff0001u;
                        sink.draw(uint32_t(i-first),item);
                        ++submitted;
                    }
                }
                sink.end();
            }
        }
        return submitted;
    }
};
}
