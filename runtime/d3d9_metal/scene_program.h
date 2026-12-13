#pragma once
#include "../render/commands.h"
#include "../render/shader_capture.h"
namespace fo2render::sceneProgram {
inline std::shared_ptr<Shader> program(bool vertex,const char* entry,std::string source,unsigned mask=0) {
    auto s=std::make_shared<Shader>();
    s->entry=entry;
    s->vertex=vertex;
    s->samplerMask=mask;
    s->source=std::move(source);
    s->hash=shaderHash(s->source.data(),s->source.size());
    return s;
}

inline constexpr char transform[]=R"MSL(
#include <metal_stdlib>
using namespace metal;
float4 transformPoint(float4 p,constant float4* m,constant float* fx) {
    float4 q=float4(dot(p,m[0]),dot(p,m[1]),dot(p,m[2]),dot(p,m[3]));
    q.xy+=float2(fx[20],fx[21])*q.w;
    return q;
}
)MSL";

}
