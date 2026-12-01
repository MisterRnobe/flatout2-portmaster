#include "../runtime/render/reflection_mode.h"
#include <cassert>
#include <cstdio>
using namespace fo2render;
int main(){
  unsetenv("FO2_REFLECTION_MODE");setenv("FO2_RT_WATER","1",1);
  assert(reflectionSSRPassEnabled()&&reflectionRTEnabled());
  setenv("FO2_REFLECTION_MODE","ssr",1);assert(reflectionSSRPassEnabled()&&!reflectionRTEnabled());
  setenv("FO2_REFLECTION_MODE","standard",1);assert(!reflectionSSRPassEnabled()&&!reflectionRTEnabled());
  setenv("FO2_RT_WATER","0",1);setenv("FO2_REFLECTION_MODE","rt",1);
  assert(!reflectionSSRPassEnabled()&&reflectionRTEnabled());
  bool rejected=false;try{parseReflectionMode("full-rt");}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
  std::puts("Reflection modes: exclusive SSR/RT, native baseline, legacy compatibility and invalid input passed");
}
