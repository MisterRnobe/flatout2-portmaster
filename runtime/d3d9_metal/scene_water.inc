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
        constexpr auto source=
#include "scene_pool_msl.inc"
        ;
        auto shader=sceneProgram::program(false,"poolFS",source,fo2scene::waterInputs.sampled);
        shader->cubeSamplerMask=fo2scene::waterInputs.cubes;
        shader->waterVariant=sceneProgram::program(false,"poolFS",std::string("#define FO2_POOL_NORMAL 1\n")+source,WaterDraw::waveMask);
        return shader;
    }();
    d.attributes={{0,0,0,Element::Float3}};
    d.vs=vs;
    d.ps=ps;
    d.material=worldWaterMaterial();
    storeParameters(d.vsConstants,parameters);
}
