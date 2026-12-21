#pragma once
#include "material_group.h"
#include "object_graph.h"
#include "scene_packet.h"
#include "../scene/submission.h"
#include <type_traits>

namespace fo2render {
// Backends decide how to report a refusal. Both the target and the
// feedback test use the attachment identities captured for this pass.
inline const char* meshPassError(const MeshPacket& mesh) {
    if (!mesh.submission) return "scene-packet";
    const auto& color=mesh.pass.color;
    const auto& depth=mesh.pass.depth;
    const auto& vp=mesh.pass.viewport;
    if (!color || !depth || vp.x || vp.y || vp.width!=color->width || vp.height!=color->height ||
        depth->width!=color->width || depth->height!=color->height) return "scene-target";
    return mesh.submission->aliases(color) ? "scene-feedback" : nullptr;
}

// One instance per ordered consumer. Only schedules and scratch capacity
// survive submission. Draw callbacks borrow a resolved object until return.
template<class Packets>
class SceneConsumer {
    ObjectGraph graph;
    std::vector<ResolvedObject> inputs;

    template<class Packet,class Resources,class Draw>
    void objects(const Packet& packet,const Resources& resources,Draw& draw,ObjectGraph::Stats* stats) {
        constexpr bool single=std::is_same_v<Packet,typename Packets::Single>;
        const auto& group=packet.group;
        if constexpr (single) {
            if (!group.validSingle() || !packet.object.range.triangles)
                throw std::logic_error("Invalid resolved single");
        } else inputs.reserve(ObjectGraph::capacity);
        struct Release {
            std::vector<ResolvedObject>& inputs;
            ~Release() { inputs.clear(); }
        } release{inputs};
        graph.run(group,[](const GroupUpload& upload) { upload.apply(); },
            [&](unsigned slot,const auto& item) {
                if (slot!=inputs.size()) throw std::logic_error("Unexpected material preparation order");
                if constexpr (!single)
                    inputs.push_back(resolveObject(packet.defaults.bindings,packet.defaults.properties,
                                                   group,item,resources));
            },
            [&](unsigned slot,const auto& item) {
                if constexpr (single) draw(packet,item,packet.object);
                else {
                    draw(packet,item,static_cast<const ResolvedObject&>(inputs.at(slot)));
                    // The next segment may replace the underlying geometry.
                    if (slot+1==inputs.size()) inputs.clear();
                }
            },stats);
    }
public:
    struct Stats : ObjectGraph::Stats {
        unsigned groups=0,singles=0;
    };

    template<class Resources,class Mesh,class Draw>
    bool submit(const typename Packets::Packet& packet,const Resources& resources,
                Mesh&& mesh,Draw&& draw,Stats* stats=nullptr) {
        if (auto* m=std::get_if<MeshPacket>(&packet)) return mesh(*m,meshPassError(*m));
        if (auto* s=std::get_if<typename Packets::Single>(&packet)) {
            if (stats) ++stats->singles;
            objects(*s,resources,draw,stats);
        } else if (auto* group=std::get_if<typename Packets::Objects>(&packet)) {
            if (stats) ++stats->groups;
            objects(*group,resources,draw,stats);
        } else {
            return false;
        }
        return true;
    }
};
}
