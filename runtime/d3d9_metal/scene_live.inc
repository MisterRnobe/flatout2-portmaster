// Included in fo2render. Share the existing command buffer, attachments and
// completion-fenced upload pages. No readback, waits or guest pointers here.
bool Renderer::drawScene(const fo2scene::Submission& packet,const std::shared_ptr<Image>& color,
                         const std::shared_ptr<Image>& depth,const fo2scene::PreparedGeometry* prepared) {
  const auto& baseColor=packet.images.base;
  const auto& detail=packet.images.detail;
  const auto& bodyMaps=packet.images.body;
  FO2_GPU_ACTIVITY;
  if (impl->nativeFailed || packet.items.empty()) return false;
  fo2scene::coverage::Timer coverageTimer(fo2scene::coverage::window.native);
  @autoreleasepool {
    auto target=impl->image(color),z=impl->image(depth);
    auto texture=impl->image(baseColor);
    if (prepared) {
        if (!prepared->textured) texture=nil;
    } else for (const auto& item:packet.items)
        if (!fo2scene::PreparedGeometry::validUV(item.mesh)) texture=nil;
    auto tiled=impl->image(detail);
    if (detail && !tiled) texture=nil;
    const bool body=packet.material.surface.layered;
    const bool tire=packet.material.part==fo2scene::VehiclePart::Tire;
    const bool windshield=packet.material.part==fo2scene::VehiclePart::Windshield;
    const bool driver=packet.material.part==fo2scene::VehiclePart::Driver;
    const bool spring=fo2scene::isSpring(packet.material.part);
    const bool part=tire || windshield || spring || driver;
    if (part && (!texture || !bodyMaps[1])) return false;
    const bool puddle=packet.material.puddle;
    if (body && (!texture || !bodyMaps[0] || !bodyMaps[1] || !bodyMaps[2])) return false;
    const bool terrain=texture && tiled;
    const bool useShadow=!packet.material.unlit && !windshield && texture && packet.shadow && !impl->sunFailed;
    static const float debugSun=[] {
        const char* mode=std::getenv("FO2_SCENE_SHADOWS");
        if (mode && !std::strcmp(mode,"cascades")) return 3.f;
        return mode && (!std::strcmp(mode,"mask") || !std::strcmp(mode,"foliage")) ? 2.f : 1.f;
    }();
    static const bool enableHDR=[] {
        auto s=std::getenv("FO2_SCENE_HDR");
        return s && !std::strcmp(s,"1");
    }();
    // Untextured geometry between lit groups can stay in the same scene.
    // The standalone normals preview never starts a linear pass.
    const bool joinUntextured=impl->unifiedActive && impl->hdrOutput==target &&
        impl->passDepth==impl->sceneDepth(z) && impl->hdrProjection==packet.projection;
    const bool hdr=enableHDR && (texture || joinUntextured) && packet.lighting.valid && debugSun==1;
    const bool raceVisible=packet.raceVisible ? *packet.raceVisible : fo2MetalRaceActive();
    const bool masks=texture && debugSun==1 && impl->debugEnabled && impl->debugCaptureMaterials &&
        target.width==impl->width && target.height==impl->height && raceVisible;
    const uint64_t key=(uint64_t(packet.material.part)<<40)|(uint64_t(puddle)<<39)|(uint64_t(masks)<<38)|(uint64_t(body)<<37)|(uint64_t(hdr)<<36)|(uint64_t(terrain)<<35)|(uint64_t(useShadow)<<34)|(uint64_t(texture!=nil)<<33)|uint64_t(target.pixelFormat)|(uint64_t(z.pixelFormat)<<16)|
                       (uint64_t(depth->stencil)<<32);
    auto& pipeline=impl->nativePipelines[key];
    if (!pipeline) {
      const char* text=R"(
#include <metal_stdlib>
using namespace metal;
struct SunParams {float4x4 world; uint stride,minimum;};
vertex float4 sunVS(uint id [[vertex_id]],device const uint* data [[buffer(0)]],
                    constant SunParams* instances [[buffer(1)]],constant float4x4& sun [[buffer(2)]],
                    uint instance [[instance_id]]) {
    constant SunParams& u=instances[instance];
    uint i=(id-u.minimum)*u.stride;
    float3 p=as_type<float3>(uint3(data[i],data[i+1],data[i+2]));
    return sun*(u.world*float4(p,1));
}
struct LeafDepth {float4 position [[position]];float2 uv;float alpha;};
vertex LeafDepth leafVS(uint id [[vertex_id]],device const uint* data [[buffer(0)]],
                    constant SunParams* instances [[buffer(1)]],constant float4x4& sun [[buffer(2)]],
                    uint instance [[instance_id]]) {
    constant SunParams& u=instances[instance];
    uint i=(id-u.minimum)*u.stride;
    float3 p=as_type<float3>(uint3(data[i],data[i+1],data[i+2]));
    float2 uv=as_type<float2>(uint2(data[i+4],data[i+5]));
    return {sun*(u.world*float4(p,1)),uv,float(data[i+3]>>24)/255.f};
}
fragment void leafDepthFS(LeafDepth v [[stage_in]],texture2d<float> leaf [[texture(0)]]) {
    constexpr sampler tile(address::repeat,filter::linear,mip_filter::linear);
    if (leaf.sample(tile,v.uv).a*v.alpha<=.5f) discard_fragment();
}
struct Params {float4x4 world,camera,projection; uint stride,minimum,uv,attributes;};
struct V {float4 position [[position,invariant]];float3 view;float2 uv,uv1;float3 delta,normal,tint,worldPos;float alpha;};
float4 sceneClip(float3 p,constant Params& u) {
    float3 delta=(u.world*float4(p,1)).xyz-u.camera[3].xyz;
    float3 view=transpose(float3x3(u.camera[0].xyz,u.camera[1].xyz,u.camera[2].xyz))*delta;
    view.z*=u.projection[2].w;
    return u.projection*float4(view,1);
}
vertex V nativeVS(uint id [[vertex_id]],device const uint* data [[buffer(0)]],
                  constant Params* instances [[buffer(1)]],uint instance [[instance_id]]) {
    constant Params& u=instances[instance];
    uint i=(id-u.minimum)*u.stride;
    float3 p=as_type<float3>(uint3(data[i],data[i+1],data[i+2]));
    float3 worldPos=(u.world*float4(p,1)).xyz;
    float3 delta=worldPos-u.camera[3].xyz;
    float3 view=transpose(float3x3(u.camera[0].xyz,u.camera[1].xyz,u.camera[2].xyz))*delta;
    view.z*=u.projection[2].w;
    float2 uv=as_type<float2>(uint2(data[i+u.uv],data[i+u.uv+1]));
    float3 n=0, tint=1;
    if (u.attributes&1) {
        float3 local=as_type<float3>(uint3(data[i+3],data[i+4],data[i+5]));
        float3 a=u.world[0].xyz,b=u.world[1].xyz,c=u.world[2].xyz;
        float3x3 cofactors(cross(b,c),cross(c,a),cross(a,b));
        n=(cofactors*local)*sign(dot(a,cofactors[0]));
    }
    float alpha=(u.attributes&2) ? float(data[i+3]>>24)/255.f : 1.f;
    if (u.attributes&24) alpha=float(data[i+6]>>24)/255.f;
    if (u.attributes&2) tint=float3(as_type<uchar4>(data[i+3]).zyx)/255.0;
    float2 uv1=0;
    if (u.attributes&4) uv1=as_type<float2>(uint2(data[i+u.uv+2],data[i+u.uv+3]));
    if (u.attributes&8) {
        // Reuse the body layout's unused tint and secondary UV interpolators.
        tint=transpose(float3x3(u.camera[0].xyz,u.camera[1].xyz,u.camera[2].xyz))*n;
        tint.z=-tint.z;
        uv1.x=float(u.attributes>>8)/255.f;
    }
    return {sceneClip(p,u),view,uv,uv1,delta,n,tint,worldPos,alpha};
}
struct Lighting {float4 sunDir, sun, ambient, surface, finish;};
float3 unitVector(float3 x) {return x*rsqrt(max(dot(x,x),1e-12f));}
float3 linearRGB(float3 s) {
    return select(pow((s+.055f)/1.055f,float3(2.4f)),s/12.92f,s<=.04045f);
}
float3 encodeRGB(float3 x) {
    return select(1.055f*pow(x,float3(1.f/2.4f))-.055f,x*12.92f,x<=.0031308f);
}
)"
#include "scene_resolve_msl.inc"
#include "scene_motion_msl.inc"
R"(
float3 displayRGB(float3 x) {
    // Smooth highlight rolloff before composing with the shared LDR target.
    float peak=max(x.r,max(x.g,x.b));
    if (peak>.65f) x*=(1.f-.35f/(1.f+(peak-.65f)/.35f))/peak;
    return encodeRGB(x);
}
float3 outputRGB(float3 rgb,constant Lighting& light) {
    return light.surface.z>0 ? rgb : displayRGB(rgb);
}
// Ambient tint approximates cool sky and warm light reflected by the ground.
float3 hemisphere(float3 normal,constant Lighting& light) {
    if (light.surface.z==0) return light.ambient.rgb;
    float sky=saturate(.5f+.5f*normal.y);
    return light.ambient.rgb*mix(float3(.78f,.68f,.57f),float3(1.02f,1.11f,1.24f),sky);
}
// Keep alpha zero for uncovered pixels. Store the indirect luminance share
// in the remaining range so the resolve can preserve direct highlights.
float4 litSurface(float3 ambient,float3 direct,constant Lighting& light) {
    float3 rgb=ambient+direct;
    float3 weights=float3(.2126f,.7152f,.0722f);
    float share=saturate(dot(ambient,weights)/max(.0001f,dot(rgb,weights)));
    return float4(outputRGB(rgb,light),light.surface.z>0 ? .0625f+.9375f*share : 1.f);
}
)"
#include "scene_environment_msl.inc"
R"(
float4 shade(V v,texture2d<float> base,constant Lighting& light,float sunlight) {
    constexpr sampler repeatUV(address::repeat,filter::linear,mip_filter::linear);
    float4 sampleColor=base.sample(repeatUV,v.uv);
    if (light.surface.y>0 && sampleColor.a*v.alpha<=.5f) discard_fragment();
    if (light.surface.x>0) {
        float3 prelit=saturate(2.f*sampleColor.rgb*v.tint);
        if (light.surface.z>0) {
            float3 sky=linearRGB(sampleColor.rgb)*(.09f+.25f*light.ambient.rgb);
            float3 direct=.62f*linearRGB(prelit);
            if (light.finish.w>0) {
                // Thin leaves transmit colored sunlight towards the viewer.
                float back=saturate(dot(unitVector(v.delta),light.sunDir.xyz));
                float transmission=light.finish.w*(.14f+.86f*back*back*back*back);
                direct+=linearRGB(sampleColor.rgb)*light.sun.rgb*transmission;
            } else if (light.finish.z>0) {
                float3 n=unitVector(cross(dfdx(v.delta),dfdy(v.delta)));
                if (dot(n,v.delta)>0) n=-n;
                float3 relief=reliefNormal(v,n,sampleColor.rgb,light.finish.z);
                direct*=1+dot(relief-n,light.sunDir.xyz);
            }
            return litSurface(.38f*linearRGB(prelit)+sky,direct*sunlight,light);
        }
        return float4(prelit*mix(.48f,1.f,sunlight),1);
    }
    float3 texel=sampleColor.rgb;
    // Keep texture-only displays independent of sunlight and ambient occlusion.
    if (light.sunDir.w==0) return light.surface.z>0 ? float4(linearRGB(texel),.0625f) : float4(texel,1);
    float3 albedo=linearRGB(texel*v.tint);
    float3 eye=unitVector(-v.delta);
    float3 face=cross(dfdx(v.delta),dfdy(v.delta));
    float3 n=unitVector(dot(v.normal,v.normal)>1e-8f ? v.normal : face);
    if (dot(n,eye)<0) n=-n;
    if (light.finish.z>0) n=reliefNormal(v,n,texel,light.finish.z);
    float3 l=light.sunDir.xyz,h=unitVector(l+eye);
    float nl=saturate(dot(n,l)),nv=max(dot(n,eye),.001f);
    float nh=saturate(dot(n,h)),vh=saturate(dot(eye,h));
    float rough=light.finish.x>0 ? light.finish.x : light.sun.w;
    float metal=light.finish.x>0 ? light.finish.y : light.ambient.w;
    // GGX distribution, Schlick Fresnel and Smith visibility.
    float a=rough*rough,a2=a*a,d=nh*nh*(a2-1)+1;
    // Broaden glossy highlights when curved body panels span less than a pixel.
    if (light.surface.z>0 && rough<.5f) {
        float3 dx=dfdx(n),dy=dfdy(n);
        a2+=min(.08f,.25f*(dot(dx,dx)+dot(dy,dy)));
        d=nh*nh*(a2-1)+1;
    }
    float k=(rough+1)*(rough+1)*.125f;
    float visibility=.25f/((nl*(1-k)+k)*(nv*(1-k)+k));
    float3 f0=mix(float3(.04f),albedo,metal);
    float3 f=f0+(1-f0)*powr(1-vh,5.f);
    float3 diffuse=albedo*(1-metal)*(1-f);
    float3 specular=f*(a2/(d*d))*visibility;
    // Sun expressed as irradiance divided by pi. Ambient remains unshadowed.
    float3 ambient=albedo*hemisphere(n,light);
    if (metal>0) {
        float3 reflected=reflect(-eye,n);
        float3 sky=hemisphere(reflected,light)*(.65f+.85f*saturate(reflected.y));
        ambient=mix(ambient,sky*(albedo+(1-albedo)*powr(1-saturate(nv),5.f)),metal);
    }
    return litSurface(ambient,(diffuse+specular)*light.sun.rgb*(nl*sunlight),light);

}
fragment float4 baseFS(V v [[stage_in]],texture2d<float> base [[texture(0)]],
                       constant Lighting& light [[buffer(0)]]) {
    return shade(v,base,light,1);
}
struct Cascades {float4x4 projection[2];};
float filterSun(float3 p,uint tile,depth2d<float> shadow) {
    constexpr sampler compare(coord::normalized,address::clamp_to_edge,filter::nearest,
                              compare_func::less_equal);
    float2 uv=p.xy*float2(.5f,-.5f)+.5f;
    float texel=1.f/float(shadow.get_height());
    // Bilinearly interpolate four adjacent 3x3 PCF footprints. Nearest
    // comparison sampling works on older GPUs and never crosses atlas tiles.
    float2 grid=uv/texel-.5f, f=fract(grid);
    float2 corner=floor(grid)-.5f;
    float sum=0;
    for (int y=0;y<4;++y) {
        float wy=y==0 ? 1-f.y : y==3 ? f.y : 1.f;
        for (int x=0;x<4;++x) {
            float wx=x==0 ? 1-f.x : x==3 ? f.x : 1.f;
            float2 tap=clamp((corner+float2(x,y))*texel,.5f*texel,1.f-.5f*texel);
            tap.x=(tap.x+float(tile))*.5f;
            sum+=wx*wy*shadow.sample_compare(compare,tap,p.z-(tile==0 ? .00004f : .00016f));
        }
    }
    return sum/9.f;
}
float sunVisibility(V v,constant Cascades& sun,depth2d<float> shadow) {
    float4 world=float4(v.worldPos,1);
    float3 close=(sun.projection[0]*world).xyz;
    if (close.z<=0 || close.z>=1) return 1;
    float edge=max(abs(close.x),abs(close.y));
    if (edge<=.82f) return filterSun(close,0,shadow);
    float3 outer=(sun.projection[1]*world).xyz;
    float outerEdge=max(abs(outer.x),abs(outer.y));
    if (outerEdge>=1) return 1;
    float distant=mix(filterSun(outer,1,shadow),1.f,smoothstep(.82f,1.f,outerEdge));
    if (edge>=1) return distant;
    return mix(filterSun(close,0,shadow),distant,smoothstep(.82f,1.f,edge));
}
float4 cascadeDebug(V v,constant Cascades& sun,float visibility) {
    float2 inner=abs((sun.projection[0]*float4(v.worldPos,1)).xy);
    float2 outer=abs((sun.projection[1]*float4(v.worldPos,1)).xy);
    float3 color=mix(float3(.04f,.65f,.24f),float3(.08f,.23f,.95f),
                     smoothstep(.82f,1.f,max(inner.x,inner.y)));
    color=mix(color,float3(.3f),smoothstep(.82f,1.f,max(outer.x,outer.y)));
    return float4(color*(.12f+.88f*visibility),1);
}
fragment float4 shadowFS(V v [[stage_in]],texture2d<float> base [[texture(0)]],
                         constant Lighting& light [[buffer(0)]],
                         constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]) {
    float visibility=sunVisibility(v,sun,shadow);
    float4 result=shade(v,base,light,visibility);
    if (light.sunDir.w==3) return cascadeDebug(v,sun,visibility);
    if (light.sunDir.w==2) return float4(float3(visibility),1);
    return result;
}
float4 terrainColor(V v,texture2d<float> baked,texture2d<float> detail,
                    constant Lighting& light,float visibility) {
    constexpr sampler atlas(address::clamp_to_edge,filter::linear,mip_filter::linear);
    constexpr sampler tile(address::repeat,filter::linear,mip_filter::linear);
    float4 bakedColor=baked.sample(atlas,v.uv),surface=detail.sample(tile,v.uv1);
    float4 color=bakedColor*surface;
    if (light.sunDir.w==0) return float4(color.rgb,1);
    if (light.sunDir.w==2) return float4(float3(visibility),1);
    bool glossy=dot(v.normal,v.normal)>1e-8f;
    float3 face=unitVector(cross(dfdx(v.delta),dfdy(v.delta)));
    if (dot(face,v.delta)>0) face=-face;
    float3 n=glossy ? unitVector(v.normal) : face,l=light.sunDir.xyz;
    float3 h=unitVector(l-unitVector(v.delta));
    float spec=glossy ? powr(saturate(dot(n,h)),8.f)*color.a*step(0.f,dot(n,l)) : 0.f;
    // Preserve baked diffuse illumination. Estimate its ambient share in shadow.
    float3 direct=light.sun.rgb*saturate(dot(n,l));
    float3 weight=direct/max(direct+hemisphere(n,light),float3(.001f));
    float3 rgb=light.surface.z>0 ? linearRGB(bakedColor.rgb)*linearRGB(surface.rgb) : linearRGB(color.rgb);
    if (light.finish.x>0) {
        // The atlas already includes illumination. Modulate only its direct
        // part by the change in slope, keeping the baked large-scale shading.
        float3 relief=reliefNormal(v,n,surface.rgb,light.finish.z);
        float change=clamp(dot(relief-n,l),-.22f,.22f);
        float mask=glossy ? color.a : 0.f;
        float3 sunSpec=terrainLight(relief,unitVector(-v.delta),l,light.finish.x,mask);
        return litSurface(rgb*(1-weight),(rgb*weight*(1+change)+sunSpec*light.sun.rgb)*visibility,light);
    }
    if (light.surface.z>0) spec*=.45f;
    return litSurface(rgb*(1-weight),(rgb*weight+spec*light.sun.rgb)*visibility,light);
}
fragment float4 terrainFS(V v [[stage_in]],texture2d<float> base [[texture(0)]],
                          texture2d<float> detail [[texture(2)]],constant Lighting& light [[buffer(0)]]) {
    return terrainColor(v,base,detail,light,1);
}
fragment float4 terrainShadowFS(V v [[stage_in]],texture2d<float> base [[texture(0)]],
                          texture2d<float> detail [[texture(2)]],constant Lighting& light [[buffer(0)]],
                          constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]) {
    float visibility=sunVisibility(v,sun,shadow);
    if (light.sunDir.w==3) return cascadeDebug(v,sun,visibility);
    return terrainColor(v,base,detail,light,visibility);
}
)"
#include "scene_material_msl.inc"
#include "scene_body_msl.inc"
#include "scene_vehicle_parts_msl.inc"
#include "scene_puddle_msl.inc"
R"(
float3 normalPreview(float3 view) {
    float3 n=abs(normalize(cross(dfdx(view),dfdy(view))));
    return (.15+.85*n)*(.3+.7*exp(-abs(view.z)*.01));
}
fragment float4 nativeFS(V v [[stage_in]]) {
    return float4(normalPreview(v.view),1);
}
fragment float4 nativeLinearFS(V v [[stage_in]]) {
    return float4(linearRGB(normalPreview(v.view)),.0625f);
})";
      NSError* error=nil;
      if (!impl->nativeLibrary)
        impl->nativeLibrary=[impl->device newLibraryWithSource:[NSString stringWithUTF8String:text]
                                                     options:nil error:&error];
      if (impl->nativeLibrary) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[impl->nativeLibrary newFunctionWithName:@"nativeVS"];
        desc.fragmentFunction=[impl->nativeLibrary newFunctionWithName:(body ? (useShadow ? @"sceneBodyShadowFS" : @"sceneBodyFS") : terrain ? (useShadow ? @"terrainShadowFS" : @"terrainFS") :
            useShadow ? @"shadowFS" : texture ? @"baseFS" : hdr ? @"nativeLinearFS" : @"nativeFS")];
        if (masks) {
            NSString* name=body ? (useShadow ? @"bodyShadowMaskFS" : @"bodyMaskFS") :
                terrain ? (useShadow ? @"terrainShadowMaskFS" : @"terrainMaskFS") :
                (useShadow ? @"opaqueShadowMaskFS" : @"opaqueMaskFS");
            desc.fragmentFunction=[impl->nativeLibrary newFunctionWithName:name];
            desc.colorAttachments[1].pixelFormat=MTLPixelFormatRGBA8Unorm;
            desc.colorAttachments[2].pixelFormat=MTLPixelFormatRGBA8Unorm;
        }
        if (part) {
            NSString* name=driver ?
                (masks ? (useShadow ? @"driverShadowMaskFS" : @"driverMaskFS") :
                         (useShadow ? @"driverShadowFS" : @"driverFS")) :
                windshield ? (masks ? @"windshieldMaskFS" : @"windshieldFS") :
                masks ? (useShadow ? @"tireShadowMaskFS" : @"tireMaskFS") :
                        (useShadow ? @"tireShadowFS" : @"tireFS");
            desc.fragmentFunction=[impl->nativeLibrary newFunctionWithName:name];
            auto a=desc.colorAttachments[0];
            a.blendingEnabled=!driver;
            a.sourceRGBBlendFactor=windshield ? MTLBlendFactorOne : MTLBlendFactorSourceAlpha;
            a.destinationRGBBlendFactor=windshield ? MTLBlendFactorSourceAlpha : MTLBlendFactorOneMinusSourceAlpha;
            // Keep the HDR ambient light fraction behind translucent parts.
            if (!driver) a.writeMask=MTLColorWriteMaskRed|MTLColorWriteMaskGreen|MTLColorWriteMaskBlue;
        }
        if (puddle) {
            NSString* name=masks ? (useShadow ? @"puddleShadowMaskFS" : @"puddleMaskFS") :
                (useShadow ? @"puddleShadowFS" : @"puddleFS");
            desc.fragmentFunction=[impl->nativeLibrary newFunctionWithName:name];
            auto a=desc.colorAttachments[0];
            a.blendingEnabled=YES;
            a.sourceRGBBlendFactor=MTLBlendFactorOne;
            a.destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
            a.writeMask=MTLColorWriteMaskRed|MTLColorWriteMaskGreen|MTLColorWriteMaskBlue;
        }
        desc.colorAttachments[0].pixelFormat=hdr ? MTLPixelFormatRGBA16Float : target.pixelFormat;
        if (!puddle) desc.depthAttachmentPixelFormat=z.pixelFormat;
        if (!puddle && depth->stencil) desc.stencilAttachmentPixelFormat=z.pixelFormat;
        pipeline=[impl->device newRenderPipelineStateWithDescriptor:desc error:&error];
        auto ds=[MTLDepthStencilDescriptor new];
        ds.depthCompareFunction=MTLCompareFunctionLessEqual;
        ds.depthWriteEnabled=YES;
        impl->nativeDepth=[impl->device newDepthStencilStateWithDescriptor:ds];
      }
      if (!pipeline || !impl->nativeDepth) {
        NSLog(@"Native scene disabled: %@",error);
        impl->nativeFailed=true;
        return false;
      }
    }
    using Slice=Impl::UniformSlice;
    auto bind=[&](const fo2scene::Snapshot& source,const std::vector<uint8_t>& bytes,
                  size_t offset,size_t size)->Slice {
      if (!source || source->dynamic || (offset&3)) {
        return impl->stream(source,source ? source->revision : 0,bytes,offset,size,true);
      }
      auto& entry=impl->nativeBuffers[source.get()];
      if (!entry.data || entry.owner.expired() || entry.revision!=source->revision) {
        entry.data=[impl->device newBufferWithBytes:bytes.data() length:bytes.size()
                                           options:MTLResourceStorageModeShared];
        impl->copiedBuffer(entry.data);
        entry.owner=source;
        entry.revision=source->revision;
        ++impl->nativeCreates;
        if (impl->measureBuffers) { ++impl->uploads.creates;impl->uploads.bytes+=bytes.size(); }
      }
      return {entry.data,offset};
    };
    if (impl->cullEnabled && !impl->visibility.matches(packet.camera,packet.projection))
        impl->visibility.reset(packet.camera,packet.projection);
#include "scene_shadow.inc"
    const bool combine=impl->batchEnabled && !part && !puddle;
    const bool join=combine && impl->joinStatic && !body;
    struct Pair { Slice vb,ib; size_t run=0,count=0; Slice merged{}; };
    size_t runEnd=0;
    std::vector<Pair> resources;
    size_t visibleItems=packet.items.size();
    auto prepareGeometry=[&]()->bool {
        resources.reserve(visibleItems);
        for (size_t i=0;i<packet.items.size();++i) {
          auto& item=packet.items[i];
          auto& m=item.mesh;
          // Identity geometry can also be read by the reflection probe.
          // Keep item indices stable for instancing and motion bookkeeping.
          if (m.world!=fo2scene::identity && !puddle) {
              if (impl->measureBuffers) ++impl->culling.objects;
              if (impl->cullEnabled && (prepared ? prepared->hidden.at(i) : !impl->visibility.visible(item))) {
                  if (impl->measureBuffers) {
                      ++impl->culling.hidden;
                      impl->culling.triangles+=m.triangles;
                  }
                  --visibleItems;
                  resources.push_back({});
                  continue;
              }
          }
          auto vb=bind(item.vertex,item.vertices(),size_t(item.first())*m.stride,size_t(m.vertices)*m.stride);
          if (!vb.buffer) return false;
          Pair pair{vb,{}};
          if (join && i>=runEnd) {
              auto run=fo2scene::staticRun(packet.items,i);
              if (run.length>1) {
                  runEnd=i+run.length;
                  pair.run=run.length;
                  pair.count=run.count;
                  size_t bytes=run.count*sizeof(uint16_t);
                  auto slot=impl->cacheStatic ? impl->staticCache.find(&item,run) : nullptr;
                  if (slot && *slot) {
                      pair.merged={*slot,0};
                      if (impl->measureBuffers) {
                          ++impl->batches.indexHits;
                          impl->batches.indexSaved+=bytes;
                      }
                  } else {
                      fo2scene::assembleIndices(packet.items,i,run,impl->staticIndices);
                      auto data=impl->staticIndices.data();
                      if (slot) {
                          // Encoded command buffers retain their immutable resources
                          // even if the cache evicts this entry before completion.
                          *slot=[impl->device newBufferWithBytes:data length:bytes options:MTLResourceStorageModeShared];
                          if (*slot) {
                              impl->copiedBuffer(*slot);
                              ++impl->nativeCreates;
                              if (impl->measureBuffers) ++impl->uploads.creates;
                          }
                      }
                      pair.merged=slot && *slot ? Slice{*slot,0} : impl->uniforms(data,bytes);
                      impl->nativeBytes+=bytes;
                      if (impl->measureBuffers) {
                          impl->uploads.bytes+=bytes;
                          impl->batches.indexBytes+=bytes;
                      }
                  }
                  if (impl->measureBuffers) {
                      impl->batches.joined+=run.length;
                      ++impl->batches.runs;
                  }
              }
          }
          // Only the probe still needs individual aligned index slices in a run.
          if (i>=runEnd || (impl->captureCube() && !(m.start&1))) {
              pair.ib=bind(item.index,item.indices(),size_t(m.start)*2,size_t(item.count())*2);
              if (!pair.ib.buffer) return false;
          }
          resources.push_back(pair);
        }
        return true;
    };
    auto raster=[&](const FramePlan::Pass& pass)->bool {
        bool sampleDepth=false,writeMasks=false,readProbe=false,readSun=false;
        for (auto read:pass.reads) {
            if (read.version.resource==GeometryGraph::Depth) sampleDepth=read.sampled;
            if (read.version.resource==GeometryGraph::Atlas) readSun=true;
            if (read.version.resource==GeometryGraph::Probe) readProbe=true;
        }
        for (auto write:pass.writes)
            if (write.resource==GeometryGraph::Material) writeMasks=true;
        id<MTLTexture> material=nil;
        if (writeMasks) {
            if (impl->debugSource && (impl->debugSource!=depth || impl->debugColorSource!=color))
                impl->saveDebugDepth();
            if (!impl->materialLive || impl->materialLive->width!=impl->width || impl->materialLive->height!=impl->height)
                impl->materialLive=impl->colorImage();
            if (!impl->debugSource) {
                float zero[4]{};
                clear(impl->materialLive,{},1,zero,1,0);
                impl->debugSource=depth;
                impl->debugColorSource=color;
            }
            auto& m=packet.projection;
            impl->pendingProjection={{std::abs(m[0]),std::abs(m[5]),m[10]/m[11],m[14]},true};
            impl->pendingShift={m[8]/m[11],m[9]/m[11]};
            for (auto& item:packet.items) impl->pendingWeight+=item.count();
            impl->materialDraws[unsigned(body ? MaterialCue::CarPaint :
                terrain ? MaterialCue::TerrainSpecular : MaterialCue::Unknown)]+=visibleItems;
            material=impl->image(impl->materialLive);
        }
        id<MTLTexture> vehicle=nil;
        if (writeMasks) {
            if (!impl->vehicleLive || impl->vehicleLive->width!=impl->width || impl->vehicleLive->height!=impl->height)
                impl->vehicleLive=impl->colorImage();
            vehicle=impl->image(impl->vehicleLive);
        }
        if (hdr && !impl->prepareLayer(target,z,packet.projection)) return false;
        if (hdr && !impl->hdrOutput && impl->unifiedEnabled() && raceVisible &&
            target.width==impl->width && target.height==impl->height && (impl->seedFX(target,z) || impl->seedScene(target))) {
            impl->unifiedActive=true;
            impl->scenePost.scene=color;
            fo2scene::seededPost=true;
        }
        if (hdr && impl->fxActive) {
            z=impl->sceneDepth(z);
            if (material && vehicle) {
                impl->fxFullMaterial=material;
                impl->fxFullVehicle=vehicle;
                material=impl->fxMaterial;
                vehicle=impl->fxVehicle;
            }
        }
        bool restart=hdr && !impl->unifiedActive && (!impl->hdrOutput || impl->passMaterial!=material || impl->passVehicle!=vehicle);
        auto e=impl->pass(hdr ? impl->hdrLayer : target,z,depth->stencil,material,restart,vehicle,sampleDepth);
        impl->frameSun|=readSun;
        impl->frameProbe|=readProbe;
        impl->inventory.tag(puddle ? "puddle" : body ? "body" : "mesh");
        if (hdr && e) impl->hdrOutput=target;
        if (!e) return false;
        if (fo2scene::directLDR() && !enableHDR && raceVisible && texture &&
            target.width==impl->width && target.height==impl->height)
            fo2scene::seededPost=true;
        static const bool atmosphere=[] {
            auto s=std::getenv("FO2_SCENE_ATMOSPHERE");
            return !s || std::strcmp(s,"0");
        }();
        if (hdr && atmosphere && !impl->atmosphereDone && target.width==impl->width && target.height==impl->height &&
            raceVisible && !impl->atmosphereDepth) {
            static const bool sky=[] {
                auto s=std::getenv("FO2_SCENE_SKY");
                return !s || std::strcmp(s,"0");
            }();
            impl->atmosphereDepth=z;
            static const float density=[] {
                auto value=std::getenv("FO2_SCENE_HAZE");
                if (!value) return 1.f;
                char* end=nullptr;
                float d=std::strtof(value,&end);
                return end!=value && !*end && d>=0 && d<=4 ? d : 1.f;
            }();
            impl->atmosphereView=fo2scene::skyView(packet.camera,packet.projection,packet.lighting,density);
            if (!sky) impl->atmosphereView.sun[3]=0;
        }
        impl->setPipeline(pipeline);
        if (texture) {
          auto& l=packet.lighting;
          auto& surface=packet.material.surface;
          static const bool environment=[] {
              auto mode=std::getenv("FO2_SCENE_ENVIRONMENT");
              return !mode || std::strcmp(mode,"0");
          }();
          auto finish=hdr && environment && !body && !packet.material.unlit ? fo2scene::finish(surface.environment) : fo2scene::Finish{};
          if (puddle) {
              impl->setTexture(0,z);
              impl->inventory.constants();
              [e setFragmentBytes:packet.camera.data() length:64 atIndex:2];
              impl->puddleDraws+=visibleItems;
          } else if (finish.roughness>0) impl->environmentDraws[unsigned(surface.environment)]+=visibleItems;
          // Preserve lighting metadata for vehicle and driver submission.
          // Only switch off the shader's lighting term in the A8 baseline.
#ifdef FO2_COMPACT_GUEST_MEMORY
          static const bool diffuseOnly=[] {
              const auto flag=std::getenv("FO2_TEST_DIFFUSE_ONLY");
              return flag && !std::strcmp(flag,"1");
          }();
#else
          constexpr bool diffuseOnly=false;
#endif
          const float lighting[20]={
              l.toSun[0],l.toSun[1],l.toSun[2],readSun ? debugSun : float(!diffuseOnly && l.valid && !packet.material.unlit),
              l.sun[0],l.sun[1],l.sun[2],surface.roughness,
              l.ambient[0],l.ambient[1],l.ambient[2],surface.metallic,
              float(packet.material.tree),float(packet.material.cutout),float(hdr),float(readProbe),
              puddle ? float(std::fmod(CACurrentMediaTime(),6.283185307179586)) : finish.roughness,
              puddle ? packet.projection[10]/packet.projection[11] : finish.metallic,
              puddle ? packet.projection[14] : finish.height,finish.transmission};
          static_assert(sizeof(lighting)==80);
          impl->setMaterialBytes(impl->bindings.lighting,lighting,0);
          if (!puddle) impl->setTexture(0,texture);
          if (part) impl->setTexture(3,impl->image(bodyMaps[1]));
          if (body) for (unsigned j=0;j<3;j++)
              impl->setTexture(j+2,impl->image(bodyMaps[j]));
          if (readProbe) impl->inventory.history(impl->trackCube);
          if (body) impl->setTexture(5,readProbe ? impl->trackCube : impl->image(bodyMaps[1]));
          if (terrain) impl->setTexture(2,tiled);
          if (readSun) {
            impl->setTexture(1,impl->sunMap);
            static_assert(sizeof(packet.shadow->projections)==128);
            impl->setMaterialBytes(impl->bindings.cascades,packet.shadow->projections.data(),1);
          }
        }
        if (!sampleDepth) impl->setDepth(impl->nativeDepth);
        [e setFrontFacingWinding:MTLWindingClockwise];
        [e setCullMode:part ? MTLCullModeBack : MTLCullModeNone];
        [e setTriangleFillMode:MTLTriangleFillModeFill];
        [e setDepthBias:0 slopeScale:0 clamp:0];
        const bool motion=hdr && impl->beginMotion(packet);
        auto rasterTarget=hdr ? impl->hdrLayer : target;
        [e setViewport:MTLViewport{impl->jitterX,impl->jitterY,double(rasterTarget.width),double(rasterTarget.height),0,1}];
        [e setScissorRect:MTLScissorRect{0,0,rasterTarget.width,rasterTarget.height}];
        static_assert(sizeof(Impl::SceneParams)==208);
        InstanceBatch<Impl::SceneParams> sceneBatch(impl->caps.limits);
        size_t contiguous=0;
        runEnd=0;
        for (size_t i=0;i<packet.items.size();++i) {
          const auto& item=packet.items[i];
          auto& m=item.mesh;
          if (!resources[i].vb.buffer) {
              if (motion && item.motionKey) impl->history.record(item,baseColor);
              continue;
          }
          if (impl->waterTraceScene.collecting() && !windshield && !packet.material.unlit &&
              !packet.material.cutout && target.width==impl->width && target.height==impl->height)
              impl->waterTraceScene.recordScene(packet,item,color,depth);
          Impl::SceneParams params{m.world,packet.camera,packet.projection,m.stride/4,m.minimum,texture ? m.uvOffset/4 : 0,
                   part ? 1u : puddle ? 17u : body ? (9u | (uint32_t(item.vehicle)<<8)) : terrain ? (m.uvOffset==12 ? 4u : 5u) :
                   texture && (packet.lighting.valid || packet.material.tree) ?
                   (m.uvOffset==16 ? 2u : m.uvOffset>=24 ? 1u : 0u) : 0u};
          auto& buffers=resources[i];
          if (motion && item.motionKey) {
              auto old=impl->history.record(item,baseColor);
              ++impl->motionObjects;
              Slice previous=buffers.vb;
              if (old && (old->vertex!=item.vertex || old->vertexOffset!=size_t(item.first())*m.stride)) {
                  previous=bind(old->vertex,old->vertex->bytes,old->vertexOffset,size_t(m.vertices)*m.stride);
                  if (!previous.buffer) {old=nullptr;previous=buffers.vb;}
                  else if ((body || driver || spring) && fo2scene::coverage::enabled() && old->positionsChanged(item)) {
                      if (driver) ++impl->driverPoses;
                      else if (spring) ++impl->springPoses;
                      else ++impl->motionChanged;
                  }
              }
              if (old) {
                  ++impl->motionMatched;
                  if (body) ++impl->motionBodies;
                  if (item.rim) ++impl->motionRims;
              }
              // Camera reprojection already covers unchanged geometry.
              if (!old || old->world!=m.world || old->vertex!=item.vertex ||
                  old->vertexOffset!=size_t(item.first())*m.stride) {
                  ++impl->motionReplays;
                  auto geometry=params;
                  geometry.attributes=old ? 1 : 0;
                  impl->moving.push_back({geometry,old ? old->world : m.world,buffers.vb,buffers.ib,previous,
                                          item.motionKey,item.count(),m.strip});
              }
          }
          if (!body && !part && !puddle && texture && impl->captureCube() && target.width==impl->width && target.height==impl->height &&
              item.vertex && !item.vertex->dynamic && item.index && !item.index->dynamic && !(m.start&1) &&
              m.world==fo2scene::identity && impl->cubeDraws.size()<1024) {
              impl->cubeDraws.push_back({params,buffers.vb,buffers.ib,texture,tiled,item.count(),m.strip,
                                         packet.material.tree,packet.material.cutout,item.bounded,item.staticBox});
          }
          if (buffers.run) {
              runEnd=i+buffers.run;
              params.minimum=0;
              Pair merged{{buffers.vb.buffer,0},buffers.merged};
              auto key=Impl::geometryKey(merged,item);
              key.count=buffers.count;
              sceneBatch.append(params,false,key,nullptr);
              impl->drawBatch(e,merged,key,sceneBatch,false);
              if (impl->measureBuffers) {
                  impl->batches.scene+=buffers.run-1;
                  ++impl->batches.contiguousCalls;
              }
          } else if (i>=runEnd) {
              const auto key=Impl::geometryKey(buffers,item);
              const auto j=combine ? fo2render::nextVisible(i,resources.size(),
                  [&](size_t k){return resources[k].vb.buffer!=nil;}) : resources.size();
              const bool more=j<resources.size() && !resources[j].run;
              const auto next=more ? Impl::geometryKey(resources[j],packet.items[j]) : InstanceGeometry{};
              if (impl->measureBuffers) {
                  // Count calls the previous contiguous-only grouping would issue.
                  ++contiguous;
                  if (!more || j!=i+1 || !(key==next) || contiguous==sceneBatch.limit) {
                      ++impl->batches.contiguousCalls;
                      contiguous=0;
                  }
              }
              if (!sceneBatch.append(params,combine,key,more ? &next : nullptr))
                  impl->drawBatch(e,buffers,key,sceneBatch,false);
          }
          if (fo2scene::coverage::enabled()) fo2scene::coverage::window.recordNative(m.triangles,terrain);
        }
        if (impl->inventory.enabled) {
            auto& trace=impl->inventory;
            trace.composition("graph-geometry",{},rasterTarget);
            if (sampleDepth) trace.composition("graph-water",{z});
            if (readSun) trace.composition("graph-receiver",{impl->sunMap});
            if (readProbe) trace.composition("graph-probe",{impl->trackCube});
            if (!sampleDepth && z && !trace.events.back().writes.count(trace.key(z)))
                throw std::logic_error("Missing scene depth");
            if (writeMasks) {
                trace.composition("graph-material",{},material);
                trace.composition("graph-vehicle",{},vehicle);
            }
        }
        if (driver) impl->driverDraws+=visibleItems;
        if (spring) impl->springDraws+=visibleItems;
        if (tire) impl->directTireDraws+=visibleItems;
        if (windshield) impl->directGlassDraws+=visibleItems;
        if (body) impl->directBodyDraws+=visibleItems;
        ++impl->nativeGroups;
        impl->nativeDraws+=visibleItems;
        return true;
    };
    using Sun=GeometryGraph::Sun;
    using Step=GeometryGraph::Step;
    const bool refresh=useShadow && (impl->sunView.lock()!=packet.shadow ||
        (impl->cullEnabled && !impl->sunVisibility.matches(packet.camera,packet.projection)));
    const auto sun=refresh ? Sun::Refresh : useShadow ? Sun::Reuse : Sun::Off;
    const auto& graph=impl->geometryGraphs.get({sun,puddle,masks,body && impl->cubeReady==6});
    const bool ok=graph.run([&](Step step,const FramePlan::Pass& pass) {
        switch (step) {
        case Step::Shadows: return refreshSun();
        case Step::Prepare: return prepareGeometry();
        case Step::Raster: return raster(pass);
        }
        return false;
    });
    if (!ok && refresh && impl->sunFailed) return drawScene(packet,color,depth,prepared);
    return ok;
  }
}
