// Consume the current pass in order. The guest binds a different light map
// as lights switch on, brake or break. Never cache textures per car.
static fo2scene::LitMaterial sceneLitMaterial(const DrawState& state,
                                               fo2scene::LitMaterial candidate=fo2scene::LitMaterial::None) {
    using Kind=fo2scene::LitMaterial;
    const auto& rs=state.pipeline.raster;
    static const bool rt=reflectionRTEnabled();
    if (rt || !rs.depthOn) return Kind::None;
    Kind kind;
    if (candidate!=Kind::None) {
        kind=fo2scene::validateLighting(candidate,rs.depthWrite,
            rs.blendOn,state.pipeline.alphaTest());
    } else {
        const auto vs=state.vertexProgram,ps=state.pixelProgram;
        kind=fo2scene::litProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
            rs.depthWrite,rs.blendOn,state.pipeline.alphaTest());
    }
    if (kind==Kind::None) return kind;
    const bool driver=kind==Kind::Driver;

    if (kind==Kind::Texture)
        return state.strides[0]==20 && state.layout.size()==2 &&
               state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) &&
               state.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ? kind : Kind::None;
    if (state.strides[0]!=(driver ? 36u : 32u) || state.layout.size()!=(driver ? 4u : 3u)) return Kind::None;
    if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) ||
        !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
        (driver && !state.layout.matches(2,24,Element::Color,VertexSemantic::Color)) ||
        !state.layout.matches(driver ? 3 : 2,driver ? 28 : 24,Element::Float2,VertexSemantic::TexCoord)) return Kind::None;
    return kind;
}

static void bindLitTexture(Draw& d,const SpriteParameters& parameters) {
    static thread_local auto plain=sceneProgram::program(true,"textureVS",std::string(sceneProgram::transform)+R"MSL(
struct In { float3 p [[attribute(0)]]; float2 uv [[attribute(3)]]; };
struct Out { float4 q [[position]]; float4 color [[user(color0)]]; float2 uv [[user(texcoord0)]]; };
vertex Out textureVS(In v [[stage_in]],constant float4* m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    return {transformPoint(float4(v.p,1),m,fx),float4(1),v.uv};
}
)MSL");
    bindSprite(d,fo2scene::Sprite::Modulate,parameters);
    d.vs=plain;
    d.attributes={{0,0,0,Element::Float3},{3,0,12,Element::Float2}};
}

static void selectLitShaders(Draw& d,fo2scene::LitMaterial kind) {
    using Kind=fo2scene::LitMaterial;
    auto vertex=[](Kind mode) {
        auto s=std::make_shared<Shader>();
        s->vertex=true;
        s->entry="litVS";
        s->inputs={{0,unsigned(VertexSemantic::Position),0},{1,unsigned(VertexSemantic::Normal),0},{3,unsigned(VertexSemantic::TexCoord),0}};
        if (mode==Kind::Specular) s->source="#define SPECULAR 1\n";
        if (mode==Kind::Scaled) s->source="#define SCALED 1\n";
        if (mode==Kind::Driver) {
            s->driverSkin=true;
            s->nativeDriverParameters=true;
            s->uniforms={{0,0,4}}; // Clip matrix for the trace mesh.
            s->inputs.push_back({2,unsigned(VertexSemantic::Color),0});
            s->source=std::string("#define DRIVER 1\n")+sceneProgram::transform+vehiclePass::skinMSL;
        }
        if (mode==Kind::Sheared) s->source="#define SHEARED 1\n";
        if (mode==Kind::Directional) s->source="#define DIRECTIONAL 1\n";
        s->source+=R"MSL(#include <metal_stdlib>
using namespace metal;
struct LitIn { float3 p [[attribute(0)]]; float3 n [[attribute(1)]]; float2 uv [[attribute(3)]];
#ifdef DRIVER
    float4 bgra [[attribute(2)]];
#endif
};
struct LitOut {
    float4 position [[position]];
    float2 uv [[user(texcoord0)]];
    float3 normal [[user(texcoord1)]];
    float3 ambient [[user(color0)]];
    float3 highlight [[user(color1)]];
};
float3 unitVector(float3 v) { return v*rsqrt(max(dot(v,v),1.e-20f)); }
struct LitVertexParameters {
    float4 clip[4], world[3], ambient[3];
    float4 eye, direction, sunlight, highlight;
    float ambientW, diffuseFloor, verticalFactor, specularCutoff;
};
vertex LitOut litVS(LitIn v [[stage_in]],
#ifdef DRIVER
    constant DriverParameters& m [[buffer(0)]],
#else
    constant LitVertexParameters& material [[buffer(0)]],
#endif
    constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.p,1);
#ifdef DRIVER
    float4 pair=v.bgra.zyxw*m.boneScale;
    float4 clip=transformPoint(driverPosition(m,pair,p),m.clip,fx);
    float3 n=unitVector(float3(dot(v.n,driverRow(m,pair,0).xyz),dot(v.n,driverRow(m,pair,1).xyz),
                               dot(v.n,driverRow(m,pair,2).xyz)));
#else
#ifdef SCALED
    p.y*=material.verticalFactor;
#elif defined(SHEARED)
    p.y+=p.x*material.verticalFactor;
#endif
    float4 clip=float4(dot(p,material.clip[0]),dot(p,material.clip[1]),dot(p,material.clip[2]),dot(p,material.clip[3]));
    clip.xy+=float2(fx[20],fx[21])*clip.w;
    float3 n=float3(dot(v.n,material.world[0].xyz),dot(v.n,material.world[1].xyz),dot(v.n,material.world[2].xyz));
#endif
#ifdef DRIVER
    float4 basis=float4(n,m.ambientW);
    constant float4* lighting=m.ambient;
#else
    float4 basis=float4(n,material.ambientW);
    constant float4* lighting=material.ambient;
#endif
    float3 ambient=sqrt(abs(float3(dot(basis,lighting[0]),dot(basis,lighting[1]),dot(basis,lighting[2]))));
    float3 highlight=0;
#ifdef DIRECTIONAL
    ambient+=material.sunlight.rgb*max(dot(n,material.direction.xyz),material.diffuseFloor);
    highlight.x=material.ambientW;
#endif
#ifdef SPECULAR
    float3 world=float3(dot(p,material.world[0]),dot(p,material.world[1]),dot(p,material.world[2]));
    float3 halfDir=unitVector(unitVector(material.eye.xyz-world)+material.direction.xyz);
    float h=dot(n,halfDir);
    if (h>=material.specularCutoff && dot(n,material.direction.xyz)>=material.specularCutoff) {
        h*=h; h*=h; h*=h;
        highlight=material.highlight.rgb*h;
    }
#endif
    return {clip,v.uv,n,ambient,highlight};
}
)MSL";
        s->hash=shaderHash(s->source.data(),s->source.size());
        return s;
    };
    auto fragment=[](Kind mode) {
        auto s=std::make_shared<Shader>();
        s->entry="litFS";
        if (mode==Kind::Directional) s->source="#define DIRECTIONAL 1\n";
        s->samplerMask=mode==Kind::Directional ? 1 : mode==Kind::Lamp ? 7 : 3;
        s->cubeSamplerMask=mode==Kind::Directional ? 0 : 2;
        s->rtSurface=mode==Kind::Specular ? MaterialCue::MaskedSpecular : MaterialCue::DiffuseLighting;
        if (mode==Kind::Lamp) s->source="#define LAMP 1\n";
        if (mode==Kind::Specular) s->source="#define SPECULAR 1\n";
        s->source+=R"MSL(#include <metal_stdlib>
using namespace metal;
struct LitIn {
    float2 uv [[user(texcoord0)]];
    float3 normal [[user(texcoord1)]];
    float3 ambient [[user(color0)]];
    float3 highlight [[user(color1)]];
};
struct LitPixelParameters { float4 modulation, sunlight; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output litFS(LitIn v [[stage_in]],float4 pos [[position]],
    texture2d<float> base [[texture(0)]],sampler smp [[sampler(0)]],
#ifndef DIRECTIONAL
    texturecube<float> diffuse [[texture(1)]],sampler cubeSmp [[sampler(1)]],
#ifdef LAMP
    texture2d<float> emissive [[texture(2)]],sampler emissionSmp [[sampler(2)]],
#endif
    constant LitPixelParameters& material [[buffer(0)]],
#endif
    constant float* fo2fx [[buffer(30)]]) {
    fo2_fragment_Output output;
    float4 t0=base.sample(smp,v.uv,bias(fo2fx[32]));
#ifdef DIRECTIONAL
    output.oC0=t0*float4(v.ambient,v.highlight.x);
#else
    float sun=diffuse.sample(cubeSmp,v.normal,bias(fo2fx[33])).a;
    float3 lighting=saturate((sun*material.sunlight.rgb+v.ambient)*0.5f*material.modulation.rgb);
    float3 rgb=saturate(saturate(lighting*material.modulation.a)*t0.rgb*2.0f);
#ifdef SPECULAR
    rgb=saturate(rgb+t0.a*v.highlight);
#elif defined(LAMP)
    rgb=saturate(rgb*t0.a+emissive.sample(emissionSmp,v.uv,bias(fo2fx[34])).rgb);
#endif
    output.oC0=float4(rgb,t0.a);
#endif
)MSL";
        s->source+=pixelEffects("output.oC0","pos")+"return output;\n}\n";
        s->hash=shaderHash(s->source.data(),s->source.size());
        return s;
    };
    static thread_local auto common=vertex(Kind::Diffuse),gloss=vertex(Kind::Specular);
    static thread_local auto shear=vertex(Kind::Sheared),directional=vertex(Kind::Directional);
    static thread_local auto modulate=fragment(Kind::Directional);
    static thread_local auto diffuse=fragment(Kind::Diffuse),spec=fragment(Kind::Specular),lamp=fragment(Kind::Lamp);
    if (kind==Kind::Directional) {
        d.vs=directional;
        d.ps=modulate;
        d.psConstants.clear();
        return;
    }
    static thread_local auto driver=vertex(Kind::Driver),scaled=vertex(Kind::Scaled);
    d.vs=kind==Kind::Specular ? gloss : kind==Kind::Sheared ? shear :
         kind==Kind::Scaled ? scaled : kind==Kind::Driver ? driver : common;
    if (kind==Kind::Driver)
        d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{2,0,24,Element::Color},{3,0,28,Element::Float2}};
    d.ps=kind==Kind::Specular ? spec : kind==Kind::Lamp ? lamp : diffuse;
    static const bool ssr=reflectionMode()==ReflectionMode::SSR;
    d.material=classifyMaterial(2,true,false,0,0,0,0,
        ssr ? d.ps->rtSurface : MaterialCue::EnvironmentCube);
}

static void bindLitMaterial(Draw& d,fo2scene::LitMaterial kind,const LitVertexParameters& vertex,
                            const LitPixelParameters& pixel) {
    selectLitShaders(d,kind);
    storeParameters(d.vsConstants,vertex);
    if (kind!=fo2scene::LitMaterial::Directional) storeParameters(d.psConstants,pixel);
}

static void bindDriver(Draw& d,const DriverParameters& pose,const LitPixelParameters& pixel) {
    selectLitShaders(d,fo2scene::LitMaterial::Driver);
    storeParameters(d.vsConstants,pose);
    storeParameters(d.psConstants,pixel);
}
