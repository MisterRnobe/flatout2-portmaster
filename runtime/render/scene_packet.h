#pragma once
#include "raster_pass.h"
#include "resolved_object.h"
#include <variant>

namespace fo2scene {
struct Submission;
struct PreparedGeometry;
}

namespace fo2render {
// Both mesh submissions and material objects reach the same scene endpoint.
// Frame storage owns the payloads until the Present fence.
struct MeshPacket {
    const fo2scene::Submission* submission;
    const fo2scene::PreparedGeometry* prepared;
    const RasterPass& pass;
};

// The scene call is synchronous. Defaults and resolved singles are
// borrowed for this call only. Each caller supplies its audit sink.
template<class Group,class Checks>
struct ScenePackets {
    struct Objects {
        const Group& group;
        const MaterialDefaults& defaults;
        Checks* checks=nullptr;
    };
    struct Single {
        const Group& group;
        const ResolvedObject& object;
        Checks* checks=nullptr;
    };
    using Packet=std::variant<MeshPacket,Objects,Single>;
};
}
