#pragma once
#include "input_records.h"
#include "state_keys.h"
#include "../render/program_storage.h"
#include <cstring>
#include <stdexcept>

namespace fo2guest::program {
using fo2render::VertexSemantic;
using fo2render::Element;
static_assert(unsigned(VertexSemantic::Position)==keys::semantic::POSITION &&
              unsigned(VertexSemantic::ScreenPosition)==keys::semantic::POSITIONT &&
              unsigned(VertexSemantic::Color)==keys::semantic::COLOR &&
              unsigned(VertexSemantic::Normal)==keys::semantic::NORMAL &&
              unsigned(VertexSemantic::PointSize)==keys::semantic::PSIZE &&
              unsigned(VertexSemantic::TexCoord)==keys::semantic::TEXCOORD);

inline fo2render::VertexLayout nativeLayout(const std::vector<input::VertexField>& elements) {
  fo2render::VertexLayout layout;
  layout.fields.reserve(elements.size());
  for (const auto& e:elements) {
    if (e.Stream==0xff) break;
    const bool supported=!e.Method && e.Type!=keys::element::UDEC3 &&
        e.Type!=keys::element::DEC3N && e.Type<=keys::element::FLOAT16_4;
    const auto type=supported ? static_cast<Element>(e.Type>=keys::element::FLOAT16_2 ? e.Type-2 : e.Type)
                              : Element::Float1;
    layout.fields.push_back({e.Stream,e.Offset,type,static_cast<VertexSemantic>(e.Usage),e.UsageIndex,supported});
  }
  return layout;
}


inline std::shared_ptr<BackendPipelineResource> readDeclaration(const input::VertexField* elements,unsigned limit=65) {
    if (!elements) throw std::invalid_argument("Null declaration");
    std::vector<input::VertexField> fields;
    const auto* start=reinterpret_cast<const uint8_t*>(elements);
    for (unsigned i=0;i<limit && i<65;++i) {
        input::VertexField field;
        std::memcpy(&field,start+i*sizeof field,sizeof field);
        fields.push_back(field);
        if (field.Stream==0xff)
            return backendAllocateDeclaration(nativeLayout(fields),{start,start+fields.size()*sizeof field});
    }
    throw std::runtime_error("Unterminated declaration");
}
// The lifted interface passes an unaligned token stream. Only this
// boundary scans for its terminator. Material packs already have lengths.
inline fo2render::Bytes shaderBytes(const void* tokens,size_t availableWords=65536) {
    if (!tokens || !availableWords) throw std::invalid_argument("Missing shader bytecode");
    const auto* start=static_cast<const uint8_t*>(tokens);
    auto word=[&](size_t index) {
        uint32_t value;
        std::memcpy(&value,start+index*sizeof value,sizeof value);
        return value;
    };
    const bool encodedLength=((word(0)>>8)&255)>=2;
    for (size_t i=1;i<availableWords && i<65536;) {
        const auto op=word(i);
        if (op==0xffff) return {start,start+(i+1)*sizeof op};
        if ((op&0xffff)==0xfffe) i+=1+((op>>16)&0x7fff);
        else i+=1+(encodedLength ? ((op>>24)&15) : 0);
    }
    throw std::runtime_error("Unterminated shader bytecode");
}

}
