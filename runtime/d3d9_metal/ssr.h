#pragma once
namespace fo2render {
// Appended to debugViewSource to share depth/projection reconstruction.
inline const char* ssrSource=R"MSL(
float3 ssrNormal(uint2 p,depth2d<float,access::read> image,constant float4* c){
    uint2 size=uint2(image.get_width(),image.get_height());
    float3 center=debugPosition(p,image,c);
    float3 l=center-debugPosition(uint2(p.x?p.x-1:0,p.y),image,c);
    float3 r=debugPosition(uint2(min(p.x+1,size.x-1),p.y),image,c)-center;
    float3 u=center-debugPosition(uint2(p.x,p.y?p.y-1:0),image,c);
    float3 d=debugPosition(uint2(p.x,min(p.y+1,size.y-1)),image,c)-center;
    float3 dx=p.x==0?r:(p.x+1==size.x?l:(abs(l.z)<abs(r.z)?l:r));
    float3 dy=p.y==0?d:(p.y+1==size.y?u:(abs(u.z)<abs(d.z)?u:d));
    float3 n=cross(dx,dy);float length2=dot(n,n);
    if(!isfinite(length2)||length2<1e-20)return float3(0);
    n*=rsqrt(length2);return dot(n,center)>0?-n:n;
}
float2 ssrUV(float3 q,constant float4* c){
    return (q.xy/(-q.z)*c[0].xy+c[1].zw)*float2(.5,-.5)+.5;
}
// Bounded spatial radiance filter, not another ray march. Reject depth
// discontinuities so rough reflections do not bleed across foreground edges.
float3 ssrRoughRadiance(texture2d<float> scene,depth2d<float,access::read> depth,
                        float2 uv,float roughness,constant float4* c){
    constexpr sampler linearClamp(coord::normalized,address::clamp_to_edge,filter::linear);
    float3 sum=scene.sample(linearClamp,uv).rgb;
    float radius=8*roughness*roughness;
    if(radius<.5)return sum;
    uint2 size=uint2(depth.get_width(),depth.get_height());
    uint2 center=min(uint2(clamp(uv,0.0,.999999)*float2(size)),size-1);
    float centerDistance=c[0].w/(depth.read(center)-c[0].z);
    float weight=1;
    const float2 offsets[4]={float2(-1,0),float2(1,0),float2(0,-1),float2(0,1)};
    for(uint i=0;i<4;++i){
        float2 tap=uv+offsets[i]*radius/float2(size);
        if(any(tap<=0)||any(tap>=1))continue;
        uint2 p=min(uint2(tap*float2(size)),size-1);
        float z=depth.read(p),distance=c[0].w/(z-c[0].z);
        if(z>=.9999999||!isfinite(distance)||abs(distance-centerDistance)>.05+.01*centerDistance)continue;
        sum+=scene.sample(linearClamp,tap).rgb*.5;weight+=.5;
    }
    return sum/weight;
}
fragment float4 ssrPS(float4 pixel [[position]],depth2d<float,access::read> depth [[texture(0)]],
                      texture2d<float> scene [[texture(1)]],texture2d<float> materials [[texture(2)]],texture2d<float> waterNormals [[texture(3)]],
                      depth2d<float,access::read> waterDepth [[texture(4)]],texture2d<float> probe [[texture(5)]],
                      texture2d<float> vehicles [[texture(6)]],
                      constant float4* c [[buffer(0)]]){
    uint2 size=uint2(depth.get_width(),depth.get_height());
    float2 uv=pixel.xy/c[2].xy;
    uint2 p=min(uint2(uv*float2(size)),size-1);
    float4 wave=c[3].x>.5?waterNormals.read(p):float4(0);
    bool water=wave.a>.001&&waterDepth.read(p)<=depth.read(p)+2e-6;
    float z=water?waterDepth.read(p):depth.read(p);
    if(!isfinite(z)||z>=.9999999)return float4(0);
    float4 material=water?float4(c[3].y,c[3].z,c[3].w/255.0,1):(c[2].w>.5?materials.read(p):float4(0));
    if(!water && c[2].w>.5 && abs(material.b*255-c[3].w)<.5)material.r=0;
    bool inspectCars=c[2].z>1.5;
    bool paint=!water && abs(material.b*255-5)<.5 && vehicles.get_width()==size.x && vehicles.get_height()==size.y;
    bool puddle=!water && abs(material.b*255-14)<.5 && vehicles.get_width()==size.x && vehicles.get_height()==size.y;
    if(inspectCars && !paint)return float4(0);
    if(c[2].w>.5 && (inspectCars || c[2].z<.5) && material.r<=0)return float4(0);
    float3 center=water?debugPosition(p,waterDepth,c):debugPosition(p,depth,c);
    float4 body=(paint||puddle)?vehicles.read(p):float4(0);
    float3 smoothNormal=body.rgb*2-1;
    paint=paint && abs(dot(smoothNormal,smoothNormal)-1)<.04;
    float3 n=(paint||puddle)?normalize(smoothNormal):(water?normalize(wave.rgb*2-1):ssrNormal(p,depth,c));
    if(dot(n,center)>0)n=-n;
    if(dot(n,n)<.5)return float4(0);
    float receiver=(c[2].w>.5?(material.r>0?1.0:0.0)*clamp(material.a,0.0,1.0)*(1-.7*material.g):smoothstep(.45,.8,n.y))*(1-smoothstep(100.0,150.0,-center.z));
    if(!inspectCars && c[2].z>.5){
        if(water || (puddle && material.r>0))return float4(0,.6,.8,1);float mask=c[2].w>.5?material.r:receiver;return float4(mask,mask,mask,1);}
    if(water)receiver*=wave.a;
    if(receiver<.001)return float4(0);
    float3 incident=normalize(center),ray=reflect(incident,n);
    // More samples in the first few metres on paint. Long rays retain the
    // existing 48-step budget. A miss keeps the cube-lit base color.
    float3 origin=center+n*(paint?.025:.06);
    float start=paint?.09:.25;
    float previousT=start,previousDelta=-1;
    constexpr sampler linearClamp(coord::normalized,address::clamp_to_edge,filter::linear);
    for(uint i=1;i<=48;++i){
        float f=float(i)/48.0,t=start+60*f*f*(paint?(.40+.60*f):1.0);
        float3 q=origin+ray*t;
        if(q.z>=-.1)break;
        float2 hitUV=ssrUV(q,c);
        if(any(hitUV<=.001)||any(hitUV>=.999))break;
        uint2 hitPixel=min(uint2(hitUV*float2(size)),size-1);
        float sampleDepth=depth.read(hitPixel);
        if(sampleDepth>=.9999999){previousT=t;previousDelta=-1;continue;}
        float distance=c[0].w/(sampleDepth-c[0].z);
        float delta=-q.z-distance;
        // A sample in front of the surface and a masked sample both
        // advance previousT and leave the crossing test on its negative side.
        if(delta<0){previousT=t;previousDelta=delta;continue;}
        if(paint && body.a>0 && abs(materials.read(hitPixel).b*255-5)<.5 &&
           vehicles.read(hitPixel).a==body.a){previousT=t;previousDelta=-1;continue;}
        // Water is a receiver here; do not reflect an opaque surface hidden by it.
        if(c[3].x>.5&&waterNormals.read(hitPixel).a>.001&&waterDepth.read(hitPixel)<=sampleDepth+2e-6){previousT=t;previousDelta=-1;continue;}
        if(delta>=0 && previousDelta<0 && delta<.15+.02*distance){
            float lo=previousT,hi=t;
            for(uint j=0;j<5;++j){
                float mid=(lo+hi)*.5;float3 test=origin+ray*mid;
                float2 testUV=ssrUV(test,c);
                uint2 testPixel=min(uint2(clamp(testUV,0.0,.999999)*float2(size)),size-1);
                float testDistance=c[0].w/(depth.read(testPixel)-c[0].z);
                if(-test.z>=testDistance)hi=mid;else lo=mid;
            }
            hitUV=ssrUV(origin+ray*hi,c);
            uint2 refined=min(uint2(clamp(hitUV,0.0,.999999)*float2(size)),size-1);
            if(c[3].x>.5&&waterNormals.read(refined).a>.001&&waterDepth.read(refined)<=depth.read(refined)+2e-6)return float4(0);
            float edge=min(min(hitUV.x,1-hitUV.x),min(hitUV.y,1-hitUV.y));
            float confidence=receiver*smoothstep(0.0,.08,edge)*(1-hi/61.0);
            if(paint){
                float hitZ=depth.read(refined);
                if(hitZ>=.9999999)return float4(0);
                float surfaceZ=c[0].w/(hitZ-c[0].z);
                float gap=abs(surfaceZ+origin.z+ray.z*hi);
                float tolerance=.045+.008*surfaceZ;
                confidence*=1-smoothstep(tolerance,2*tolerance,gap);
                float other=abs(materials.read(refined).b*255-5)<.5 ? vehicles.read(refined).a : 0;
                if(body.a>0 && other==body.a)return float4(0);
                if(inspectCars)return float4(body.a,other,0,other>0 && body.a>0 ? confidence : 0);
            }
            if(inspectCars)return float4(0);
            float grazing=pow(1-clamp(dot(-incident,n),0.0,1.0),5.0);
            // Recover F0 before Fresnel; coverage already attenuates receiver.
            float f0=clamp(material.r/max(material.a,1e-6),0.0,1.0);
            float fresnel=c[2].w>.5?f0+(1-f0)*grazing:.08+.45*grazing;
            return float4(ssrRoughRadiance(scene,depth,hitUV,c[2].w>.5?material.g:0.0,c),confidence*fresnel);
        }
        previousT=t;previousDelta=delta;
    }
    if(inspectCars)return float4(0);
    if(c[4].w>0&&!water&&abs(material.b*255-kCarProbeBodyCue)<.5){
        constexpr sampler panorama(coord::normalized,address::repeat,filter::linear);
        float4 cached=probe.sample(panorama,clamp(probeUV(normalize(probeDirection(ray,c))),float2(0,.006),float2(1,.994)));
        if(cached.a>.01){
            float grazing=pow(1-clamp(dot(-incident,n),0.0,1.0),5.0);
            return float4(cached.rgb/cached.a,receiver*cached.a*(.30+.42*grazing));
        }
    }
    return float4(0);
}
// Reconstruct straight radiance using confidence-premultiplied taps. Ordinary
// RGBA bilinear filtering darkens hit/miss boundaries twice (RGB and alpha).
// Match the receiving surface as well: half-resolution neighbors can belong to
// pool walls, foreground objects or a different reflective material.
float4 ssrResolve(uint2 p,texture2d<float> reflection,texture2d<float> materials,
                  texture2d<float> waterNormals,depth2d<float,access::read> opaqueDepth,
                  depth2d<float,access::read> waterDepth,constant float4* c,bool softenWaterEdge=false){
    uint2 size=uint2(opaqueDepth.get_width(),opaqueDepth.get_height());
    uint2 halfSize=uint2(reflection.get_width(),reflection.get_height());
    float2 q=(float2(p)+.5)*float2(halfSize)/float2(size)-.5;
    int2 first=int2(floor(q));float2 f=fract(q);
    // A footprint with zero confidence cannot contribute, regardless of
    // depth or material rejection. Gather at the exact four-tap junction.
    constexpr sampler footprint(coord::normalized,address::clamp_to_edge,filter::nearest);
    float4 alpha=reflection.gather(footprint,(float2(first)+1.0)/float2(halfSize),int2(0),component::w);
    if(all(alpha==0))return float4(0);
    bool water=c[3].x>.5&&waterNormals.read(p).a>.001&&waterDepth.read(p)<=opaqueDepth.read(p)+2e-6;
    float4 material=c[2].w>.5?materials.read(p):float4(0);
    if(!water&&c[2].w>.5&&(material.r<=0||abs(material.b*255-c[3].w)<.5))return float4(0);
    float z=water?waterDepth.read(p):opaqueDepth.read(p);
    if(!isfinite(z)||z>=.9999999)return float4(0);
    float3 center=water?debugPosition(p,waterDepth,c):debugPosition(p,opaqueDepth,c);
    float3 normal=water?normalize(waterNormals.read(p).rgb*2-1):ssrNormal(p,opaqueDepth,c);
    float3 radiance=0;float confidence=0,support=0,waterFootprint=0;
    for(uint y=0;y<2;++y)for(uint x=0;x<2;++x){
        uint2 h=uint2(clamp(first+int2(x,y),int2(0),int2(halfSize)-1));
        // This is the same full-resolution receiver selected by ssrPS.
        uint2 tap=min(uint2((float2(h)+.5)*float2(size)/float2(halfSize)),size-1);
        bool tapWater=c[3].x>.5&&waterNormals.read(tap).a>.001&&waterDepth.read(tap)<=opaqueDepth.read(tap)+2e-6;
        if(water!=tapWater)continue;
        float bilinear=(x?f.x:1-f.x)*(y?f.y:1-f.y);
        waterFootprint+=bilinear;
        if(!water&&c[2].w>.5){float4 m=materials.read(tap);if(m.r<=0||abs(m.b-material.b)>.5/255.0)continue;}
        float tapZ=water?waterDepth.read(tap):opaqueDepth.read(tap);
        if(!isfinite(tapZ)||tapZ>=.9999999)continue;
        float3 position=water?debugPosition(tap,waterDepth,c):debugPosition(tap,opaqueDepth,c);
        // A tangent-plane test accepts sloped receivers but rejects depth steps.
        float tolerance=.025+.005*abs(center.z);
        float weight=bilinear;
        weight*=1-smoothstep(tolerance,tolerance*2,abs(dot(position-center,normal)));
        if(water)weight*=smoothstep(.75,.95,dot(normal,normalize(waterNormals.read(tap).rgb*2-1)));
        float4 hit=reflection.read(h);
        support+=weight;confidence+=weight*hit.a;radiance+=weight*hit.a*hit.rgb;
    }
    if(confidence<1e-6||support<1e-6)return float4(0);
    // Preserve hit color while fading partial RT footprints at the shoreline.
    // Otherwise even a tiny surviving tap inherits full reflection confidence.
    float coverage=water&&softenWaterEdge?waterFootprint:1.0;
    return float4(radiance/confidence,(confidence/support)*coverage);
}
// Explicit raster conversion for inspecting RGBA16Float RT outputs. Never
// treat their backing bytes as the renderer's ordinary RGBA8 readback layout.
fragment float4 reflectionCopyPS(float4 pixel [[position]],texture2d<float> source [[texture(0)]]){
    return source.read(uint2(pixel.xy));
}
// The game's visible surface includes decals, particle blends and lighting
// applied after the opaque draw. Keep those full-resolution contributions.
float3 rtVisibleSurfaceDelta(float3 authored,float3 direct,float4 reflected){
    // An overlay of unknown color in [0,1] changes direct into authored.
    // Bound how much of the underlying surface can still show through each
    // channel. Saturated flames and opaque decals must retain their colors.
    float3 difference=authored-direct;
    float3 room=select(direct,1-direct,difference>0);
    float3 covered=abs(difference)/max(room,float3(1e-5));
    float transmission=1-saturate(max(covered.r,max(covered.g,covered.b)));
    return (reflected.rgb-direct)*(saturate(reflected.a)*transmission);
}
// Large screen-space offsets expose missing radiance at the edge of the pool
// and move high-contrast tile lines by whole tiles between visibility samples.
float2 poolPixelOffset(float2 uv,float2 size){
    float2 px=uv*size;
    float limit=max(2.5f,size.y/320.0f);
    return px*rsqrt(1.0f+dot(px,px)/(limit*limit));
}
fragment float4 ssrCompositePS(float4 pixel [[position]],texture2d<float> base [[texture(0)]],
                               texture2d<float> scene [[texture(1)]],texture2d<float> reflection [[texture(2)]],
                               texture2d<float> materials [[texture(3)]],texture2d<float> waterNormals [[texture(4)]],
                               texture2d<float> waterScene [[texture(5)]],depth2d<float,access::read> opaqueDepth [[texture(6)]],
                               depth2d<float,access::read> waterDepth [[texture(7)]],texture2d<float> rtWater [[texture(8)]],
                               texture2d<float> legacyWater [[texture(9)]],texture2d<float> authoredWater [[texture(10)]],
                               texture2d<float> primary [[texture(11)]],texture2d<float> surface [[texture(12)]],
                               texture2d<float> submergedTiles [[texture(13)]],texture2d<float> refractionUV [[texture(14)]],
                               constant float4* c [[buffer(0)]],constant float* fx [[buffer(30)]]){
    uint2 p=uint2(pixel.xy);float4 original=base.read(p);
    bool water=c[3].x>.5&&waterNormals.read(p).a>.001&&waterDepth.read(p)<=opaqueDepth.read(p)+2e-6;
    bool sceneMode=c[1].x>=4;
    float waterMode=sceneMode?c[1].x-3:c[1].x;
    if(sceneMode&&!water){
        uint2 size=uint2(base.get_width(),base.get_height());
        int2 grid=int2(primary.get_width(),primary.get_height());
        float2 at=pixel.xy*float2(grid)/float2(size)-.5,f=fract(at);
        int2 first=int2(floor(at));
        float depth=opaqueDepth.read(p),viewZ=c[0].w/(depth-c[0].z);
        float4 material=c[2].w>.5?materials.read(p):float4(0);
        float3 authored=scene.read(p).rgb;
        float3 adjustment=0;
        for(int y=0;y<2;++y)for(int x=0;x<2;++x){
            uint2 q=uint2(clamp(first+int2(x,y),int2(0),grid-1));
            float z=surface.read(q).w;
            if(z<=0 || (depth<.9999999 && viewZ+.04+.012*z<z))continue;
            uint2 center=min(uint2((float2(q)+.5)*float2(size)/float2(grid)),size-1);
            float centerDepth=opaqueDepth.read(center);
            float centerZ=c[0].w/(centerDepth-c[0].z);
            if((depth<.9999999)!=(centerDepth<.9999999) ||
               (depth<.9999999 && abs(viewZ-centerZ)>.06+.025*viewZ))continue;
            if(c[3].x>.5 && waterNormals.read(center).a>.001 && waterDepth.read(center)<=centerDepth+2e-6)continue;
            float4 reflected=rtWater.read(q);
            float w=(x?f.x:1-f.x)*(y?f.y:1-f.y);
            float3 direct=primary.read(q).rgb;
            // Match the camera-ray acceptance tolerance, including the small
            // rounding error from storing its view distance in RGBA16Float.
            bool sameSurface=centerDepth<.9999999 && abs(centerZ-z)<=.04+.013*z;
            if(sameSurface){
                if(c[2].w>.5){
                    float4 tap=materials.read(center);
                    if(tap.b!=material.b || (material.b>0 && material.r==0))continue;
                    // Keep masks sharper than the RT grid, e.g. rubber or
                    // unpainted pixels bordering a glossy body panel.
                    if(material.b>0)reflected.a*=min(1.0,material.a/max(tap.a,1.0/255.0));
                }
                adjustment+=w*rtVisibleSurfaceDelta(authored,direct,reflected);
            }else{
                // A nearer ray-only surface has no authored counterpart.
                adjustment+=w*(mix(direct,reflected.rgb,saturate(reflected.a))-original.rgb);
            }
        }
        float3 delta=abs(original.rgb-authored);
        float overlay=1-smoothstep(.01,.10,max(max(delta.r,delta.g),delta.b));
        return float4(original.rgb+overlay*adjustment,original.a);
    }
    float4 hit=ssrResolve(p,reflection,materials,waterNormals,opaqueDepth,waterDepth,c);
    bool tracedValid=false;
    if(water&&c[1].x>.5){
        float4 traced=ssrResolve(p,rtWater,materials,waterNormals,opaqueDepth,waterDepth,c,true);
        if(traced.a>0){hit=traced;tracedValid=true;}
    }
    if(c[2].z>.5){
        if(water)return float4(0,.6,.8,1);
        if(c[2].w>.5){float4 m=materials.read(p);
            if(abs(m.b*255-14)<.5 && m.r>0)return float4(0,.6,.8,1);
            return float4(float3(abs(m.b*255-c[3].w)<.5?0:m.r),1);}
        return float4(hit.rgb,1);
    }
    // Shoreline filtering and refraction still run on water misses.
    if(!water && hit.a==0)return original;
    // Preserve HUD/overlays where final color differs substantially from scene color.
    float3 reference=water?waterScene.read(p).rgb:scene.read(p).rgb;
    float3 delta=abs(original.rgb-reference);
    float difference=max(max(delta.r,delta.g),delta.b);
    float gain=water&&isfinite(c[1].y)&&c[1].y>=1?clamp(c[1].y,1.0,8.0):1.0;
    float overlay=1-smoothstep(.08,.25,difference);
    float weight=clamp(hit.a*gain,0.0,1.0)*overlay;
    if(c[2].w>.5 && !water){float4 m=materials.read(p);if(m.r==0||abs(m.b*255-c[3].w)<.5)weight=0;}
    float3 result=mix(original.rgb,hit.rgb,weight);
    if(water&&tracedValid){
        float4 legacy=legacyWater.read(p);
        if(legacy.a>1.0/255.0){
            float3 authored=authoredWater.read(p).rgb;
            float3 neutral=clamp(authored-(legacy.rgb*2-1),0.0,1.0);
            float3 position=debugPosition(p,waterDepth,c),normal=waterNormals.read(p).rgb*2-1;
            float n2=dot(normal,normal),p2=dot(position,position);
            if(isfinite(n2)&&n2>.25&&isfinite(p2)&&p2>1e-6){
                normal*=rsqrt(n2);if(dot(normal,position)>0)normal=-normal;
                float cosine=clamp(dot(-position*rsqrt(p2),normal),0.0,1.0);
                float fresnel=c[3].y+(1-c[3].y)*pow(1-cosine,5.0);
                float distanceFade=1-smoothstep(100.0,150.0,-position.z);
                float receiver=waterNormals.read(p).a*(1-.7*c[3].z)*distanceFade;
                // RT alpha contains Fresnel/coverage and confidence. The
                // original shader's authored cube blend already supplies its
                // own reflectance, so retain only confidence here.
                float confidence=clamp(hit.a/max(receiver*fresnel,1e-6),0.0,1.0);
                float3 change=abs(reference-authored);
                float agreement=1-smoothstep(.08,.25,max(max(change.r,change.g),change.b));
                float3 desired=clamp(neutral+hit.rgb*legacy.a,0.0,1.0);
                // The clean puddle draw already removed environment RGB before
                // lighting. Add only the new environment term to that base.
                if(waterMode>1.5){
                    // Do not undo the tracer's distant-water fade when dividing
                    // out the authored coverage and Fresnel above.
                    confidence*=distanceFade;
                    authored=float3(0);
                    desired=hit.rgb*legacy.a;
                    agreement=1;
                }
                // This is an alternative to the Fresnel overlay above, not a
                // second layer over it. Partial agreement/confidence must
                // retain the original water, never a dark radiance overlay.
                result=original.rgb+(desired-authored)*(confidence*agreement*overlay);
            }
        }
    }
    // The native alpha-tested pool outline is still visible on an RT miss.
    // Filter the wet side of that silhouette against the pre-HUD dry color.
    // Never borrow foreground pixels (e.g. the driver passing over the rim).
    if(water && waterMode>2.5 && overlay>0){
        int2 last=int2(waterNormals.get_width(),waterNormals.get_height())-1;
        const int2 offsets[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
        float3 adjustment=0;
        for(uint i=0;i<4;++i){
            uint2 q=uint2(clamp(int2(p)+offsets[i],int2(0),last));
            if(waterNormals.read(q).a>.001 || opaqueDepth.read(q)+2e-6<waterDepth.read(p))continue;
            adjustment+=waterScene.read(q).rgb-result;
        }
        result+=adjustment*(overlay*.125);
    }
    bool poolPlane=fx[58]>.5;
    if(water && overlay>0 && (poolPlane || (sceneMode && (refractionUV.get_width()>1 || submergedTiles.get_width()>1)))){
        float3 waterPos=debugPosition(p,waterDepth,c),wn=waterNormals.read(p).rgb*2-1;
        if(dot(wn,wn)>.25 && dot(waterPos,waterPos)>1e-8){
            float cosine=saturate(abs(dot(normalize(waterPos),normalize(wn))));
            float transmission=(1-c[3].y)*(1-pow(1-cosine,5.0));
            float3 bottom=reference;
            if(poolPlane || refractionUV.get_width()>1){
                uint2 size=uint2(waterScene.get_width(),waterScene.get_height());
                float2 offset=0;
                if(poolPlane && c[2].w>.5){
                    uint cue=uint(round(materials.read(p).b*255));
                    float3 normal=float3(fx[48],fx[49],fx[50]),incident=normalize(waterPos);
                    if((cue==3u||cue==6u) && dot(normal,incident)<0){
                        // A one-unit transmitted segment keeps the same direction
                        // across local RT misses without borrowing a previous frame.
                        float3 end=waterPos+refract(incident,normalize(normal),1.0f/1.333f);
                        if(end.z<0)offset=poolPixelOffset(ssrUV(end,c)-pixel.xy/float2(size),float2(size));
                    }
                }
                if(refractionUV.get_width()>1){
                    float4 shift=ssrResolve(p,refractionUV,materials,waterNormals,opaqueDepth,waterDepth,c,true);
                    offset=mix(offset,poolPixelOffset(shift.xy,float2(size)),saturate(shift.a));
                }
                float2 src=pixel.xy+offset;
                if(any(offset!=0) && all(src>=.5) && all(src<=float2(size)-.5)){
                    // Keep bilinear taps on wet pixels behind the interface.
                    // waterScene is captured before the HUD.
                    int2 first=int2(floor(src-.5));float2 f=fract(src-.5);
                    float3 deltaColor=0;
                    for(int y=0;y<2;++y)for(int x=0;x<2;++x){
                        uint2 q=min(uint2(first+int2(x,y)),size-1);
                        if(waterNormals.read(q).a<=.001 || waterDepth.read(q)>opaqueDepth.read(q)+2e-6)continue;
                        float w=(x?f.x:1-f.x)*(y?f.y:1-f.y);
                        deltaColor+=w*(waterScene.read(q).rgb-reference);
                    }
                    bottom+=deltaColor;
                    result+=overlay*transmission*(bottom-reference);
                }
            }
            if(submergedTiles.get_width()>1){
                float4 tile=ssrResolve(p,submergedTiles,materials,waterNormals,opaqueDepth,waterDepth,c,true);
                result+=overlay*transmission*tile.a*(tile.rgb-bottom);
            }
        }
    }
    return float4(result,original.a);
}
)MSL";
}
