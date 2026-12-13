// Both stages consume the existing GPU vertex streams, including deformation.
// Material routing is independent of model, skin, player and vehicle ID.
std::shared_ptr<Shader> bodyVS,bodyPS,glassPS;
uint64_t bodyDraws=0,paintDraws=0,glassDraws=0;
void prepareBody() {
    if (bodyVS) return;
    const char* common=R"(
#include <metal_stdlib>
using namespace metal;
struct Body {
    float4 position [[position]];
    float3 normal;
    float3 view;
    float2 uv;
    float damage;
    float3 world;
};
)";
    auto make=[&](bool vertex,const char* code) {
        auto s=std::make_shared<Shader>();
        s->vertex=vertex;
        s->entry=vertex?"bodyVertex":"bodyFragment";
        s->source=std::string(vehicleFinishMSL)+vehicleParametersMSL+common+code;
        s->hash=shaderHash(s->source.data(),s->source.size());
        return s;
    };
    bodyVS=make(true,R"(
struct BodyInput {
    float3 position [[attribute(0)]];
    float3 normal [[attribute(1)]];
    float4 damage [[attribute(2)]];
    float2 uv [[attribute(3)]];
};
vertex Body bodyVertex(BodyInput v [[stage_in]],constant VehicleParameters& m [[buffer(0)]],
                       constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.position,1);
    float4 clip=float4(dot(m.clip[0],p),dot(m.clip[1],p),dot(m.clip[2],p),dot(m.clip[3],p));
    clip.xy+=float2(fx[20],fx[21])*clip.w;
    float3 world=float3(dot(m.world[0],p),dot(m.world[1],p),dot(m.world[2],p));
    float3 normal=v.normal*float3x3(m.world[0].xyz,m.world[1].xyz,m.world[2].xyz);
    return {clip,normal,m.eye.xyz-world,v.uv,v.damage.a,world};
}
)");
    bodyPS=make(false,R"(
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output bodyFragment(Body v [[stage_in]],
    constant VehicleLighting& light [[buffer(0)]],constant VehicleParameters& env [[buffer(29)]],
    constant float* fo2fx [[buffer(30)]],
    texture2d<float> paint [[texture(0)]],texturecube<float> reflections [[texture(1)]],
    texture2d<float> damage [[texture(2)]],texturecube<float> sky [[texture(3)]],
    texture2d<float> normals [[texture(4)]],texture2d<float> parameters [[texture(5)]],
    constant uint& maps [[buffer(28)]],
    sampler a [[sampler(0)]],sampler b [[sampler(1)]],sampler c [[sampler(2)]],sampler d [[sampler(3)]]) {
    float3 n=v.normal*rsqrt(max(dot(v.normal,v.normal),1e-8f));
    float3 eye=v.view*rsqrt(max(dot(v.view,v.view),1e-8f));
    float4 base=mix(paint.sample(a,v.uv,bias(fo2fx[32])),
                    damage.sample(c,v.uv,bias(fo2fx[34])),saturate(v.damage));
    if (maps&1u) {
        float3 x=dfdx(v.world),y=dfdy(v.world);
        float2 u=dfdx(v.uv),w=dfdy(v.uv);
        float3 t=cross(y,n)*u.x+cross(n,x)*w.x;
        float3 bit=cross(y,n)*u.y+cross(n,x)*w.y;
        float scale=max(dot(t,t),dot(bit,bit));
        float3 local=normals.sample(a,v.uv).xyz*2-1;
        float3 perturbed=(t*local.x+bit*local.y)*rsqrt(max(scale,1e-16f))+n*local.z;
        if (scale>1e-16f && dot(perturbed,perturbed)>1e-6f) n=normalize(perturbed);
    }
    float4 cube=reflections.sample(b,reflect(-eye,n),bias(fo2fx[33]));
    float4 dir=float4(n,1);
    float3 ambient=sqrt(abs(float3(dot(dir,env.ambient[0]),dot(dir,env.ambient[1]),dot(dir,env.ambient[2]))));
    float3 illumination=ambient+light.sunlight.rgb*sky.sample(d,n,bias(fo2fx[35])).a;
    float3 pigment=base.rgb*illumination*light.modulation.rgb*light.modulation.w;
    float grazing=powr(saturate(1-abs(dot(eye,n))),5.f);
    float gloss=saturate(base.a);
    float fresnel=saturate(env.fresnel.x+env.fresnel.y*grazing);
    float coat=gloss*(.012f+.82f*fresnel);
    float3 reflected=cube.rgb;
    if (maps&2u) {
        float3 surface=saturate(parameters.sample(a,v.uv).rgb);
        float roughness=surface.r,metal=surface.g;
        reflected*=mix(float3(1),base.rgb,metal);
        pigment*=1-metal;
        coat=mix(coat*surface.b,1.f,metal)*(1-.8f*roughness);
        gloss*=1-roughness;
    }
    float3 color=mix(pigment,reflected,coat)+env.highlight.rgb*cube.a*gloss*(.16f+.60f*gloss);
    float peak=max(color.r,max(color.g,color.b));
    if (peak>.65f) color*=(1.f-.35f/(1.f+(peak-.65f)/.35f))/peak;
    color=vehicleFog(color,v.position.w,fo2fx);
    float4 r0=float4(color,base.a);
    fo2_fragment_Output output;
    output.oC0=r0;
    return output;
}
)");
    bodyPS->samplerMask=15;
    bodyPS->cubeSamplerMask=10;
    bodyPS->rtSurface=MaterialCue::CarPaint;
}

void prepareGlass() {
    if (glassPS) return;
    glassPS=makeVehicleGlassShader();
}
