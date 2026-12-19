#pragma once
#include "backend.h"
#include "../render/material_group.h"
#include "../render/scene_packet.h"

namespace fo2render {
struct BackendHandles {
    using Texture=BackendTexture;
    using Pipeline=BackendPipelineResource;
    using Geometry=BackendGeometry;
};
using ObjectMaterial=MaterialOverrides<BackendHandles>;
using ObjectGeometry=GeometryOverrides<BackendGeometry>;

struct UnmappedSpan {
    bool vertex;
    unsigned offset,count;
    const float* rows;
};
struct SceneObject : MaterialObject<BackendHandles> {
    unsigned firstGap=0,endGap=0;
};
struct GroupPacket : MaterialGroup<BackendHandles,SceneObject> {
    // Final exact values for compatibility queries only. Material objects
    // use typed pipeline fields and never carry numeric raster/sampler keys.
    struct Key { uint32_t slot,key,value; };
    std::vector<Key> raster,samplers;
    std::vector<UnmappedSpan> gaps;
    unsigned inputs=0;
};

struct MaterialChecks {
    unsigned grouped=0,groupFallbacks=0,publications=0,rasterKeys=0,samplerKeys=0;
    unsigned singles=0,singleFallbacks=0;
    unsigned water=0,pools=0,bases=0;
    unsigned candidates=0,sprites=0,additive=0,alpha=0,strips=0;
    unsigned frontend=0,hud=0,overlays=0,visibility=0;
    unsigned shadow=0,modulate=0,reverse=0,forward=0;
    unsigned drivers=0,masks=0,poses=0,bones=0;
};
using BackendPackets=ScenePackets<GroupPacket,MaterialChecks>;
using ObjectPacket=BackendPackets::Objects;
using SinglePacket=BackendPackets::Single;
using ScenePacket=BackendPackets::Packet;
}

fo2render::ResolvedObject backendResolveSingle(fo2render::CommandContext*,const fo2render::GroupPacket&);
fo2render::MaterialDefaults backendMaterialDefaults(fo2render::CommandContext*);
bool fo2DrawScene(fo2render::CommandContext*,const fo2render::ScenePacket&);
