#pragma once
#include "graphics_abi.h"
#include "vertex_input.h"

namespace fo2guest::program {
using namespace gfx;
inline HRESULT queryProgram(const BackendPipelineResource* storage,void* out,uint32_t* size) {
    if (!storage || !size) return E_POINTER;
    const auto& data=backendProgramSource(*storage);
    const auto unit=storage->field==fo2render::StateField::Declaration ? sizeof(D3DVERTEXELEMENT9) : 1;
    if (data.size()%unit || data.size()/unit>UINT32_MAX || (out && *size<data.size()/unit))
        return D3DERR_INVALIDCALL;
    if (out && !data.empty()) std::memcpy(out,data.data(),data.size());
    *size=uint32_t(data.size()/unit);
    return D3D_OK;
}
}

namespace fo2guest::program {
inline std::vector<D3DVERTEXELEMENT9> fvfElements(DWORD f) {
  std::vector<D3DVERTEXELEMENT9> e;
  WORD offset = 0;
  auto add = [&](BYTE type, BYTE usage, BYTE idx, unsigned size) {
    e.push_back({0, offset, type, 0, usage, idx});
    offset += size;
  };
  auto pos = f & D3DFVF_POSITION_MASK;
  if (pos == D3DFVF_XYZ)
    add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_POSITION, 0, 12);
  else if (pos == D3DFVF_XYZRHW)
    add(D3DDECLTYPE_FLOAT4, D3DDECLUSAGE_POSITIONT, 0, 16);
  else
    throw std::runtime_error("Unsupported fixed-function position FVF");
  if (f & D3DFVF_NORMAL)
    add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_NORMAL, 0, 12);
  if (f & D3DFVF_PSIZE)
    add(D3DDECLTYPE_FLOAT1, D3DDECLUSAGE_PSIZE, 0, 4);
  if (f & D3DFVF_DIFFUSE)
    add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 0, 4);
  if (f & D3DFVF_SPECULAR)
    add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 1, 4);
  unsigned count = (f & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
  if (count>8) throw std::runtime_error("Invalid FVF texture count");
  for (unsigned i = 0; i < count; ++i) {
    unsigned bits = (f >> (16 + i * 2)) & 3, n = bits == 0   ? 2
                                                 : bits == 1 ? 3
                                                 : bits == 2 ? 4
                                                             : 1;
    add(n - 1, D3DDECLUSAGE_TEXCOORD, i, n * 4);
  }
  return e;
}
}
