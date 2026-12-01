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
inline ReflectionMode reflectionMode(){
#if defined(FO2_IOS)
  // The iOS launcher owns SSR selection through the existing debug-view path.
  return ReflectionMode::Legacy;
#elif defined(FO2_PRODUCTION)
  static const auto mode = [] {
    const char* value = std::getenv("FO2_REFLECTION_MODE");
    return value && std::string(value) == "ssr" ? ReflectionMode::SSR : ReflectionMode::Standard;
  }();
  return mode;
#else
  return parseReflectionMode(std::getenv("FO2_REFLECTION_MODE"));
#endif
}
inline bool reflectionSSRPassEnabled(){auto mode=reflectionMode();return mode==ReflectionMode::Legacy||mode==ReflectionMode::SSR;}
inline bool reflectionRTEnabled(){
#ifdef FO2_IOS
  return false;
#else
  auto mode=reflectionMode();if(mode!=ReflectionMode::Legacy)return mode==ReflectionMode::RT;
  const char* value=std::getenv("FO2_RT_WATER");return value&&std::string(value)=="1";
#endif
}
inline const char* reflectionModeName(){switch(reflectionMode()){
  case ReflectionMode::Standard:return "standard";case ReflectionMode::SSR:return "ssr";
  case ReflectionMode::RT:return "rt-experimental";default:return "legacy-config";}}
}
