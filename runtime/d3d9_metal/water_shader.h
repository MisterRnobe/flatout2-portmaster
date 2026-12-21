#pragma once
#include <regex>
#include <stdexcept>
#include <string>

namespace fo2render {
inline std::string waterNormalSource(std::string source){
  // Save the decoded normal before the shader overwrites r1 with N.V.
  const auto normal=source.find("r0 = clamp(float4(dot(((v0.xyz - 0.5)");
  const auto ret=source.rfind("return output;");
  if(normal==std::string::npos||ret==std::string::npos||normal>=ret)
    throw std::runtime_error("WorldWater normal capture shader shape changed");
  source.insert(ret,"float3 fo2n=float3(dot(float3(fo2fx[48],fo2fx[49],fo2fx[50]),fo2wave),dot(float3(fo2fx[51],fo2fx[52],fo2fx[53]),fo2wave),dot(float3(fo2fx[54],fo2fx[55],fo2fx[56]),fo2wave));\nfloat fo2len=dot(fo2n,fo2n);\noutput.oC0=float4((isfinite(fo2len)&&fo2len>1e-12?fo2n*rsqrt(fo2len):float3(0,1,0))*.5+.5,1);\n");
  source.insert(normal,"float3 fo2wave=r1.xzy;\n");
  return source;
}

inline std::string physicalWaterNormalSource(std::string source,bool terrain=false){
  auto ret=source.rfind("return output;");
  bool shape=terrain?(source.find("r0 = t0 * t1;")!=std::string::npos&&source.find("r0.xyz = clamp((v0.xyz * r0.www) + r0.xyz")!=std::string::npos):
      (source.find("r0.xyz = mix(r0.xyz, t1.xyz, r0.www);")!=std::string::npos&&source.find("r1.w = t0.w * t1.w;")!=std::string::npos);
  if(ret==std::string::npos||!shape)throw std::runtime_error("Physical water shader family shape changed");
  std::string coverage=terrain?"clamp(t0.a*t1.a,0.0,1.0)":"clamp(t0.a,0.0,1.0)";
  source.insert(ret,"float fo2coverage="+coverage+";if(fo2coverage<=1.0/255.0)discard_fragment();\noutput.oC0=float4(float3(fo2fx[48],fo2fx[49],fo2fx[50])*.5+.5,fo2coverage);\n");return source;
}

inline std::string waterLegacyAttachment(std::string source){
  auto out=source.find("struct fo2_fragment_Output"),ret=source.rfind("return output;");
  if(out==std::string::npos||ret==std::string::npos||source.find("[[color(1)]]")!=std::string::npos)
    throw std::runtime_error("Water legacy attachment shape changed");
  auto brace=source.find('{',out);if(brace==std::string::npos)throw std::runtime_error("Water output missing");
  source.insert(brace+1,"\nfloat4 fo2legacy [[color(1)]];\n");return source;
}
inline std::string waterLegacyZeroSource(std::string source){
  source=waterLegacyAttachment(std::move(source));
  source.insert(source.rfind("return output;"),"output.fo2legacy=float4(.5,.5,.5,0);\n");return source;
}
// Only the inspected pro_window_static family: replace its authored
// cube-texture mix, preserving the later direct-light term, fog and alpha.
// The signed stored-color delta is packed into [0,1] with <=1/255 error.
inline std::string waterLegacyWindowSource(std::string source,bool poolDepthPriority=false){
  const std::string mix="r0.xyz = mix(r0.xyz, t1.xyz, r0.www);";
  if(source.find("texturecube<float> s1_texture")==std::string::npos||source.find("r0.w = t0.w * v0.w;")==std::string::npos||
     source.find("r1.w = t0.w * t1.w;")==std::string::npos||source.find(mix)==std::string::npos)
    throw std::runtime_error("Unverified water cube-reflection family");
  source=waterLegacyAttachment(std::move(source));
  auto at=source.find("fragment fo2_fragment_Output fo2_fragment"),body=source.find(") {",at);
  if(at==std::string::npos||body==std::string::npos||source.find("fo2_fragment_Uniforms")!=std::string::npos)
    throw std::runtime_error("Water reflection entry signature changed");
  body+=3;auto signature=source.substr(at,body-at);auto helper=signature;
  helper.erase(0,9);helper.replace(helper.find("fo2_fragment ("),14,"fo2_water_evaluate (");
  helper=std::regex_replace(helper,std::regex(R"(\[\[[^\]]*\]\])"),"");
  helper.insert(helper.rfind(')'),", bool fo2remove");
  auto code=source.substr(body);auto pos=code.find(mix);
  code.replace(pos,mix.size(),"float fo2coverage=clamp(r0.w,0.0,1.0);\nif(fo2remove) r0.xyz *= 1.0-fo2coverage; else "+mix);
  const std::string fog="fo2color.rgb=mix(float3(fo2fx[8],fo2fx[9],fo2fx[10]),fo2color.rgb,clamp(factor,0.0,1.0));";
  auto fogAt=code.find(fog);if(fogAt==std::string::npos)throw std::runtime_error("Water fog epilogue changed");
  code.insert(fogAt+fog.size(),"fo2coverage*=clamp(factor,0.0,1.0);");
  code.insert(code.rfind("return output;"),"output.fo2legacy=float4(clamp(t0.a,0.0,1.0),0,0,fo2coverage);\n");
  if(poolDepthPriority){
    // Preserve an alpha-test miss as zero authored reflection. The wrapper
    // can still accept the underlying, depth-matched water receiver.
    const std::string discard="if(!ok)discard_fragment();";
    auto reject=code.find(discard);
    if(reject==std::string::npos)throw std::runtime_error("Pool alpha test changed");
    code.replace(reject,discard.size(),"fo2alphaOK=ok;");
    code.insert(0,"\nbool fo2alphaOK=true;\n");
    code.insert(code.rfind("return output;"),"if(!fo2alphaOK)output.fo2legacy=float4(0);\n");
  }
  std::string wrapper=signature+R"MSL(
 auto a=fo2_water_evaluate(s0_texture,s0,s1_texture,s1,input,fo2fx,fo2position,false);
 auto b=fo2_water_evaluate(s0_texture,s0,s1_texture,s1,input,fo2fx,fo2position,true);
 if(a.fo2legacy.x<=1.0/255.0)discard_fragment();
 float3 original=clamp(a.oC0.rgb,0.0,1.0),neutral=clamp(b.oC0.rgb,0.0,1.0);
 // Slot 59 belongs only to this private replay. For straight-alpha RGB,
 // the destination term cancels and both the delta and replacement cube
 // coefficient must be scaled by the ORIGINAL output alpha, not texture alpha.
 float sourceWeight=fo2fx[59]>.5?clamp(a.oC0.a,0.0,1.0):1.0;
 fo2_fragment_Output output;
 output.oC0=float4(float3(fo2fx[48],fo2fx[49],fo2fx[50])*.5+.5,a.fo2legacy.x);
 output.fo2legacy=float4((original-neutral)*sourceWeight*.5+.5,a.fo2legacy.w*sourceWeight);
 return output;
}
)MSL";
  auto prefix=source.substr(0,at);
  if(poolDepthPriority){
    // Keep the authored depth for the opaque visibility test. Only the private
    // water depth gets a tie-break: the two pool draws differed by a few ULPs
    // in flight captures despite describing the same plane.
    prefix+=R"MSL(
struct PoolReceiverOutput {
 float4 oC0 [[color(0)]];
 float4 fo2legacy [[color(1)]];
 float depth [[depth(any)]];
};
)MSL";
    wrapper.replace(wrapper.find("fragment fo2_fragment_Output"),std::string("fragment fo2_fragment_Output").size(),"fragment PoolReceiverOutput");
    wrapper.insert(wrapper.find('(')+1,"constant float4& poolProjection [[buffer(0)]], depth2d<float,access::read> opaqueDepth [[texture(15)]], texture2d<float> receiverMaterial [[texture(14)]], ");
    const std::string reject="if(a.fo2legacy.x<=1.0/255.0)discard_fragment();";
    wrapper.erase(wrapper.find(reject),reject.size());
    const std::string local="fo2_fragment_Output output;";
    wrapper.replace(wrapper.find(local),local.size(),R"MSL(PoolReceiverOutput output;
 uint2 pixel=uint2(fo2position.xy);
 float opaque=opaqueDepth.read(pixel), slack=0;
 if(receiverMaterial.get_width()==opaqueDepth.get_width() && poolProjection.w<0){
   uint cue=uint(round(receiverMaterial.read(pixel).b*255));
   // Only the two authored water draws may share this depth interval.
   // Limit it in both raster depth and view space (0.0002 game units).
   float dz=fo2position.z-poolProjection.z;
   if(cue==3u || cue==6u)slack=min(1.6e-5f,0.0002f*dz*dz/(-poolProjection.w));
 }
 if(fo2position.z>opaque+slack)discard_fragment();
 bool geometryOnly=a.fo2legacy.x<=1.0/255.0;
 if(geometryOnly && !(slack>0 && abs(fo2position.z-opaque)<=slack))discard_fragment();
 output.depth=max(0.0f,fo2position.z-max(0x1p-20f,slack));)MSL");
    wrapper.insert(wrapper.rfind("return output;"),"if(geometryOnly){output.oC0.a=1.0/255.0;output.fo2legacy=float4(.5,.5,.5,0);}");
  }
  return prefix+helper+code+wrapper;
}
// Render the same verified shader twice to measure its environment-only RGB.
// Reverse-subtract this contribution immediately after the native wet draw,
// before later lighting/postprocessing; keep the destination alpha untouched.
inline std::string waterLegacyRemovalSource(std::string source){
  source=waterLegacyWindowSource(std::move(source));
  const std::string signature="fragment fo2_fragment_Output fo2_fragment (";
  auto at=source.find(signature);
  if(at==std::string::npos)throw std::runtime_error("Water removal entry changed");
  source.replace(at,signature.size(),"fragment float4 fo2_fragment (");
  const std::string output=R"MSL( fo2_fragment_Output output;
 output.oC0=float4(float3(fo2fx[48],fo2fx[49],fo2fx[50])*.5+.5,a.fo2legacy.x);
 output.fo2legacy=float4((original-neutral)*sourceWeight*.5+.5,a.fo2legacy.w*sourceWeight);
 return output;)MSL";
  at=source.find(output);
  if(at==std::string::npos)throw std::runtime_error("Water removal wrapper changed");
  source.replace(at,output.size()," return float4(max(original-neutral,0.0)*sourceWeight,0.0);");
  return source;
}

}
