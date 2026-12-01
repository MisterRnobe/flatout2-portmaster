#pragma once
namespace fo2render {
inline const char* propTraceSource=R"MSL(
struct PropVertex {float2 uv;uint color,binding;};
float3 propColor(uint word){
    return float3(word&255u,(word>>8)&255u,(word>>16)&255u)*(float((word>>24)&3u)/255.0);
}
kernel void shadeWaterProps(device CarHit* hits [[buffer(0)]],device const uint* indices [[buffer(1)]],
    device const PropVertex* vertices [[buffer(2)]],constant uint& first [[buffer(3)]],
    device atomic_uint* shaded [[buffer(4)]],texture2d<float,access::write> output [[texture(0)]],
    array<texture2d<float>,16> textures [[texture(1)]],array<sampler,16> samplers [[sampler(0)]],
    uint2 p [[thread_position_in_grid]]){
    if(p.x>=output.get_width()||p.y>=output.get_height())return;
    uint pixel=p.y*output.get_width()+p.x;
    auto h=hits[pixel];
    float screenWeight=h.baryConfidence.w;
    if(!h.identity.x||h.baryConfidence.z<=0||screenWeight>=1)return;
    uint triangle=(h.identity.x-1)*3;
    auto a=vertices[indices[triangle]];
    if(a.binding<first||a.binding-first>=16u)return;
    auto b=vertices[indices[triangle+1]],c=vertices[indices[triangle+2]];
    float3 w=float3(1-h.baryConfidence.x-h.baryConfidence.y,h.baryConfidence.xy);
    float2 uv=a.uv*w.x+b.uv*w.y+c.uv*w.z;
    float3 light=propColor(a.color)*w.x+propColor(b.color)*w.y+propColor(c.color)*w.z;
    uint slot=a.binding-first;
    float3 albedo=textures[slot].sample(samplers[slot],uv,level(1.0)).rgb;
    float3 rgb=saturate(albedo*light);
    if(a.color&0x80000000u)rgb=select(12.92*rgb,1.055*pow(rgb,float3(1.0/2.4))-.055,rgb>float3(.0031308));
    // A verified material fills the fraction lost to occlusion or the screen
    // border. Its silhouette retains the same strength on either side.
    uint word=h.identity.z;
    float3 screen=float3(word&255u,(word>>8)&255u,(word>>16)&255u)/255.0;
    output.write(float4(mix(rgb,screen,screenWeight),h.baryConfidence.z),p);
    hits[pixel].identity.w=screenWeight>0?5u:4u;
    atomic_fetch_add_explicit(shaded,1u,memory_order_relaxed);
}
)MSL";
class TracePropShading {
  struct Binding {id<MTLTexture> texture;id<MTLSamplerState> sampler;};
  std::vector<Binding> bindings;
  id<MTLBuffer> vertices;
public:
  void prepare(id<MTLDevice> device,const LiveTraceSnapshot& snapshot,
      const TraceTextureResolver& texture,const TraceSamplerResolver& sampler){
    vertices=nil;bindings.clear();
    if(snapshot.props.empty()||!texture||!sampler)return;
    std::vector<TracePropVertex> data(snapshot.scene.positions.size());
    for(const auto& [base,prop]:snapshot.props){
      if(prop->image->version!=prop->version||base>data.size()||prop->vertices.size()>data.size()-base)continue;
      auto t=texture(prop->image,prop->srgb);auto s=sampler(prop->sampler);
      if(!t||!s)continue;
      auto it=std::find_if(bindings.begin(),bindings.end(),[&](const auto& b){return b.texture==t&&b.sampler==s;});
      const auto slot=uint32_t(it-bindings.begin())+1;
      if(it==bindings.end()){
        if(bindings.size()>=128)continue;
        bindings.push_back({t,s});
      }
      std::copy(prop->vertices.begin(),prop->vertices.end(),data.begin()+base);
      for(size_t i=0;i<prop->vertices.size();++i)data[base+i].binding=slot;
    }
    if(!bindings.empty()){
      vertices=[device newBufferWithBytes:data.data() length:data.size()*sizeof(data[0]) options:MTLResourceStorageModeShared];
      traceRequire(vertices!=nil,"RT prop attribute allocation failed");
    }
  }
  size_t bytes()const{return vertices.length;}
  size_t materials()const{return bindings.size();}
  void encode(id<MTLCommandBuffer> command,id<MTLComputePipelineState> pipeline,id<MTLBuffer> hits,
      id<MTLBuffer> indices,id<MTLTexture> output,id<MTLBuffer> counters){
    for(uint32_t base=0;base<bindings.size();base+=16){
      auto e=[command computeCommandEncoder];traceRequire(e!=nil,"RT prop encoder missing");
      [e setComputePipelineState:pipeline];[e setBuffer:hits offset:0 atIndex:0];[e setBuffer:indices offset:0 atIndex:1];
      [e setBuffer:vertices offset:0 atIndex:2];uint32_t first=base+1;
      [e setBytes:&first length:sizeof first atIndex:3];[e setBuffer:counters offset:11*sizeof(uint32_t) atIndex:4];
      [e setTexture:output atIndex:0];
      for(unsigned i=0;i<16;++i){
        auto& b=bindings[std::min(size_t(base+i),bindings.size()-1)];
        [e setTexture:b.texture atIndex:i+1];[e setSamplerState:b.sampler atIndex:i];
      }
      [e dispatchThreads:MTLSizeMake(output.width,output.height,1)
         threadsPerThreadgroup:MTLSizeMake(std::min(NSUInteger(64),pipeline.maxTotalThreadsPerThreadgroup),1,1)];
      [e endEncoding];
    }
  }
};
}
