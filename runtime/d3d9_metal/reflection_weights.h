#pragma once
#include <stdexcept>
#include <string>
namespace fo2render {
// Derive inspection programs from the real compositor so diagnostics cannot
// silently drift from the weights used to display the frame.
inline std::string reflectionWeightSource(std::string source,unsigned mode){
  if(mode>1)throw std::invalid_argument("Unknown reflection weight inspection");
  auto replace=[&](const std::string& from,const std::string& to){
    auto pos=source.find(from);
    if(pos==std::string::npos||source.find(from,pos+from.size())!=std::string::npos)
      throw std::runtime_error("Reflection compositor inspection anchor changed: "+from);
    source.replace(pos,from.size(),to);
  };
  replace("fragment float4 ssrCompositePS(","fragment float4 ssrCompositeWeightsPS(");
  replace("return float4(original.rgb+overlay*adjustment,original.a);","return float4(0);");
  // Inspection also reports overlay and water on pixels without a hit.
  replace("if(!water && hit.a==0)return original;","");
  replace("float3 result=mix(original.rgb,hit.rgb,weight);",
    "float3 result=mix(original.rgb,hit.rgb,weight);\n"
    "float4 fo2TraceWeights=float4(hit.a,0.0,0.0,0.0);\n"
    "float4 fo2BlendWeights=float4(overlay,0.0,weight,water?1.0:0.0);");
  replace("result=original.rgb+(desired-authored)*(confidence*agreement*overlay);",
    "fo2TraceWeights.y=confidence;fo2TraceWeights.z=legacy.a;fo2TraceWeights.w=agreement;\n"
    "fo2BlendWeights.y=confidence*agreement*overlay;fo2BlendWeights.z=0.0;\n"
    "result=original.rgb+(desired-authored)*(confidence*agreement*overlay);");
  replace("return float4(result,original.a);",mode==0?"return fo2TraceWeights;":"return fo2BlendWeights;");
  return source;
}
}
