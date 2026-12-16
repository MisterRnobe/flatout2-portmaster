// Included in the Metal adapter. The game still streams these batches through
// the device. Select a native program before any bytecode translation, keeping
// the original draw order, index range, texture sampling and blend state.
static fo2scene::Sprite sceneSprite(const DrawState& state,const float* clip,
                                     fo2scene::Sprite candidate=fo2scene::Sprite::None) {
    using Sprite=fo2scene::Sprite;
    static const bool enabled=[] {
        auto flag=std::getenv("FO2_SCENE_SPRITES");
        return (!flag || std::strcmp(flag,"0")) && reflectionMode()!=ReflectionMode::RT;
    }();
    if (!enabled || !fo2scene::live() || state.strides[0]!=24 || state.layout.size()!=3) return Sprite::None;
    const auto& vb=state.vertices[0];
    const auto& tex=state.sampled[0];
    if (!vb.data || !tex.image || tex.image->faces!=1) return Sprite::None;
    if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) ||
        !state.layout.matches(1,12,Element::Color,VertexSemantic::Color) ||
        !state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return Sprite::None;
    const auto& r=state.pipeline.raster;
    if (candidate!=Sprite::None)
        return fo2scene::validateSprite(candidate,clip,state.strides[0],
            r.depthOn,r.depthWrite,r.blendOn,
            state.pipeline.alphaTest(),vb.dynamic,tex.renderTarget || tex.depthStencil);
    const auto vs=state.vertexProgram,ps=state.pixelProgram;
    return fo2scene::spriteProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
        clip,state.strides[0],r.depthOn,r.depthWrite,
        r.blendOn,state.pipeline.alphaTest(),vb.dynamic,
        tex.renderTarget || tex.depthStencil);
}

static void bindSprite(Draw& draw,fo2scene::Sprite kind,const SpriteParameters& parameters) {
    static thread_local auto vertex=[] {
        auto shader=std::make_shared<Shader>();
        shader->vertex=true;
        shader->entry="sceneSpriteVS";
        shader->inputs={{0,unsigned(VertexSemantic::Position),0},{2,unsigned(VertexSemantic::Color),0},{3,unsigned(VertexSemantic::TexCoord),0}};
        shader->source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct Vertex { float3 p [[attribute(0)]]; float4 bgra [[attribute(2)]]; float2 uv [[attribute(3)]]; };
struct Sprite { float4 position [[position]]; float4 color [[user(color0)]]; float2 uv [[user(texcoord0)]]; };
struct SpriteParameters { float4 clip[4]; float4 tint; };
inline Sprite transformSprite(Vertex v,constant SpriteParameters& material,constant float* fx) {
    float4 p=float4(v.p,1);
    constant float4* m=material.clip;
    float4 q=float4(dot(p,m[0]),dot(p,m[1]),dot(p,m[2]),dot(p,m[3]));
    q.xy+=float2(fx[20],fx[21])*q.w;
    return {q,v.bgra.zyxw*material.tint,v.uv};
}
vertex Sprite sceneSpriteVS(Vertex v [[stage_in]],constant SpriteParameters& material [[buffer(0)]],
                            constant float* fx [[buffer(30)]]) {
    return transformSprite(v,material,fx);
}
struct SpriteQuad { packed_float3 p[4]; uint bgra; packed_float2 uv[2]; };
vertex Sprite sceneQuadVS(uint id [[vertex_id]],device const SpriteQuad* quads [[buffer(1)]],
                          constant SpriteParameters& material [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    device const SpriteQuad& q=quads[id>>2];
    uint corner=id&3;
    float2 uv=float2(q.uv[uint(corner==1 || corner==2)].x,q.uv[corner>>1].y);
    Vertex v={float3(q.p[corner]),float4(as_type<uchar4>(q.bgra))/255.0f,uv};
    return transformSprite(v,material,fx);
}
)MSL";
        shader->hash=shaderHash(shader->source.data(),shader->source.size());
        shader->quadVariant=std::make_shared<Shader>(*shader);
        shader->quadVariant->entry="sceneQuadVS";
        shader->quadVariant->inputs.clear();
        return shader;
    }();
    auto fragment=[](bool twice) {
        auto shader=std::make_shared<Shader>();
        shader->entry=twice ? "sceneStatic2xFS" : "sceneModulateFS";
        shader->samplerMask=1;
        shader->source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct Sprite { float4 color [[user(color0)]]; float2 uv [[user(texcoord0)]]; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output )MSL"+shader->entry+R"MSL((Sprite v [[stage_in]],float4 pos [[position]],
    texture2d<float> map [[texture(0)]],sampler smp [[sampler(0)]],constant float* fo2fx [[buffer(30)]]) {
    fo2_fragment_Output output;
    output.oC0=map.sample(smp,v.uv,bias(fo2fx[32]))*v.color;
)MSL";
        if (twice) shader->source+="output.oC0.rgb=saturate(output.oC0.rgb*2.0f);\n";
        shader->source+=pixelEffects("output.oC0","pos")+"return output;\n}\n";
        shader->hash=shaderHash(shader->source.data(),shader->source.size());
        return shader;
    };
    static thread_local auto bright=fragment(true),normal=fragment(false);
    draw.vs=vertex;
    draw.ps=kind==fo2scene::Sprite::Modulate ? normal : bright;
    storeParameters(draw.vsConstants,parameters);
}
