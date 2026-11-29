#pragma once
#include <cstdlib>
#include <stdexcept>
#include <string>
namespace fo2render {
enum class ReflectionMode { Legacy, Standard, SSR, RT };
inline ReflectionMode parseReflectionMode(const char* value){
  const std::string mode=value?value:"";
  if(mode.empty())return ReflectionMode::Legacy;
  if(mode=="standard")return ReflectionMode::Standard;
  if(mode=="ssr")return ReflectionMode::SSR;
  if(mode=="rt")return ReflectionMode::RT;
  throw std::invalid_argument("Unknown FO2_REFLECTION_MODE: "+mode);
}
inline ReflectionMode reflectionMode(){return parseReflectionMode(std::getenv("FO2_REFLECTION_MODE"));}
inline bool reflectionSSRPassEnabled(){auto mode=reflectionMode();return mode==ReflectionMode::Legacy||mode==ReflectionMode::SSR;}
inline bool reflectionRTEnabled(){auto mode=reflectionMode();if(mode!=ReflectionMode::Legacy)return mode==ReflectionMode::RT;
  const char* value=std::getenv("FO2_RT_WATER");return value&&std::string(value)=="1";}
inline const char* reflectionModeName(){switch(reflectionMode()){
  case ReflectionMode::Standard:return "standard";case ReflectionMode::SSR:return "ssr";
  case ReflectionMode::RT:return "rt-experimental";default:return "legacy-config";}}
}
