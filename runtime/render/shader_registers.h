#pragma once
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>

namespace fo2render {
struct ShaderRegisters {
  std::array<float,1024> vsF{}, psF{};
  std::array<int32_t,64> vsI{}, psI{};
  std::array<uint32_t,16> vsB{}, psB{};

  template<class T,size_t N,class Source,size_t Registers>
  static bool write(std::array<T,N>& dst,uint32_t first,const Source* src,uint32_t count,
                    std::bitset<Registers>* recorded) {
    static_assert(sizeof(T)==sizeof(Source) && N%Registers==0);
    constexpr size_t width=N/Registers;
    if (!src || first>Registers || count>Registers-first) return false;
    std::memcpy(dst.data()+first*width,src,count*width*sizeof(T));
    if (recorded)
      for (uint32_t i=first;i<first+count;++i) recorded->set(i);
    return true;
  }
};
}
