#include "../runtime/d3d9_metal/reflection_weights.h"
#include "../runtime/d3d9_metal/ssr.h"
#include <cassert>
#include <cstdio>
using namespace fo2render;
int main(){
  const std::string original=ssrSource;
  for(unsigned mode=0;mode<2;++mode){
    auto derived=reflectionWeightSource(original,mode);
    assert(derived.find("fragment float4 ssrCompositeWeightsPS(")!=std::string::npos);
    assert(derived.find("if(!water && hit.a==0)return original;")==std::string::npos);
    assert(derived.find(mode?"return fo2BlendWeights;":"return fo2TraceWeights;")!=std::string::npos);
    assert(derived.find("fo2BlendWeights.y=confidence*agreement*overlay;fo2BlendWeights.z=0.0;")!=std::string::npos);
  }
  assert(original==ssrSource);
  for(auto input:{std::string(),original+original}){
    bool rejected=false;try{reflectionWeightSource(input,0);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
  }
  bool rejected=false;try{reflectionWeightSource(original,2);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
  std::puts("Reflection weight inspection source guards passed");
}
