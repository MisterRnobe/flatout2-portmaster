// The pool mesh spans a frustum patch. The game supplies its four basis
// vectors and the two independent scrolling wave layers for each pass.
static bool sceneWater(const DrawState& state) {
    const auto& r=state.pipeline.raster;
    return state.strides[0]==16 && state.layout.size()==2 &&
        state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) &&
        state.layout.matches(1,12,Element::Color,VertexSemantic::Color) &&
        r.depthOn && !r.depthWrite && !state.pipeline.alphaTest() && !r.stencilOn &&
        r.blendOn && r.src==Blend::One && r.dst==Blend::InvSrcAlpha &&
        r.blend==BlendOp::Add && r.depthCompare==Compare::LessEqual;
}

static void bindWater(Draw& d,const WaterParameters& parameters) {
    static thread_local auto vs=sceneProgram::program(true,"poolVS",std::string(sceneProgram::transform)+R"MSL(
struct In { float3 p [[attribute(0)]]; };
struct Out { float4 q [[position]]; float4 uv [[user(texcoord0)]]; float3 view [[user(texcoord1)]]; float3 encoded [[user(color0)]]; };
struct Water { float4 clip[4],eye,time,waves[2],encoding,frustum[4]; };
vertex Out poolVS(In v [[stage_in]],constant Water& w [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    constant float4* f=w.frustum;
    float3 p=f[3].xyz+v.p.z*f[2].xyz+v.p.x*(f[0].xyz+v.p.z*f[1].xyz);
    float4 uv=p.xzxz*float4(w.waves[0].xy,w.waves[1].xy)+w.time.zwzw*float4(w.waves[0].zw,w.waves[1].zw);
    float3 view=w.eye.xyz-p;
    float3 unit=view*rsqrt(max(dot(view,view),1.e-20f));
    return {transformPoint(float4(p,1),w.clip,fx),uv,view,saturate((unit.xzy+1.0f)*w.encoding.xyz)};
}
)MSL");
    static thread_local auto ps=[] {
        auto shader=sceneProgram::program(false,"poolFS",R"MSL(
#include <metal_stdlib>
using namespace metal;
struct In { float4 uv [[user(texcoord0)]]; float3 view [[user(texcoord1)]]; float3 encoded [[user(color0)]]; };
float3 decode(float3 value) {
    float3 v=value*2.0f-1.0f;
    return v*(1.5f-0.5f*saturate(dot(v,v)));
}
fragment float4 poolFS(In v [[stage_in]],texture2d<float> a [[texture(0)]],texture2d<float> b [[texture(1)]],
    texturecube<float> bottom [[texture(2)]],texturecube<float> sky [[texture(3)]],
    sampler sa [[sampler(0)]],sampler sb [[sampler(1)]],sampler sc [[sampler(2)]],sampler sd [[sampler(3)]],
    constant float* fx [[buffer(30)]]) {
    float3 wave=(a.sample(sa,v.uv.xy,bias(fx[32])).xyz+b.sample(sb,v.uv.zw,bias(fx[33])).xyz)*0.5f;
    float weight=saturate(dot(decode(wave),decode(v.encoded)));
    return mix(bottom.sample(sc,v.view,bias(fx[34])),sky.sample(sd,v.view*float3(1,-1,1),bias(fx[35])),weight);
}
)MSL",15);
        shader->cubeSamplerMask=12;
        return shader;
    }();
    d.attributes={{0,0,0,Element::Float3}};
    d.vs=vs;
    d.ps=ps;
    d.material=worldWaterMaterial();
    storeParameters(d.vsConstants,parameters);
}
