#pragma once
#include "packed_programs.h"
#include "material_layout.h"
#include "material_source.h"

namespace fo2guest {
// FMT1 record. Byte fields and little-endian 32-bit words only. No guest
// pointers, object layouts, device handles or compiler-specific FX tables.
struct MaterialRecord {
    using Programs=PackedPrograms;
    using Write=Programs::Write;
    Programs programs;
    std::string format;
    uint8_t mask=0,technique=0; // T0, t0, PostProcess

    static MaterialRecord build(std::string_view key,std::string_view source,
                                const std::vector<uint8_t>& fx,std::string_view checksum) {
        MaterialRecord r;
        r.format=MaterialLayout::streamFormat(source);
        if (key==MaterialLayout::postProcess) {
            r.programs=Programs::box4(fx,checksum);
            r.technique=2;
            r.mask=15;
        } else {
            Programs::Pass pass;
            if ((fo2scene::materialProgram(key)==fo2scene::GroupProgram::Unknown &&
                !knownEffectLayout(key)) || !materialSource(source,pass)) return {};
            r.programs=Programs::decode(pass,fx);
            r.mask=pass.parameters;
            r.technique=source.find("technique t0")!=source.npos;
        }
        return r;
    }

    std::vector<uint8_t> encode() const {
        const auto& p=programs;
        if (!p || format.empty() || format.size()>=MaterialLayout::formatCapacity ||
            p.writes.size()>29 || p.vertex.size()>65535 || p.pixel.size()>65535) return {};
        std::vector<uint8_t> out{technique,mask,uint8_t(format.size()),uint8_t(p.writes.size())};
        auto word=[&](uint32_t v) {
            for (unsigned i=0;i<4;++i) out.push_back(uint8_t(v>>(i*8)));
        };
        word(uint32_t(p.vertex.size()));
        word(uint32_t(p.pixel.size()));
        out.insert(out.end(),format.begin(),format.end());
        for (const auto& w:p.writes) {
            out.insert(out.end(),{uint8_t(w.kind),uint8_t(w.slot),uint8_t(w.key),uint8_t(w.value)});
            if (w.kind==Write::VertexRow || w.kind==Write::PixelRow) {
                for (float f:w.row) {
                    uint32_t bits;
                    std::memcpy(&bits,&f,4);
                    word(bits);
                }
            }
        }
        for (auto v:p.vertex) word(v);
        for (auto v:p.pixel) word(v);
        return out;
    }

    static MaterialRecord read(const std::vector<uint8_t>& data) {
        if (data.size()<12 || data[0]>2 || data[1]>15 || !data[2] ||
            data[2]>=MaterialLayout::formatCapacity || data[3]>29) return {};
        size_t pos=4;
        auto word=[&]() {
            uint32_t v=0;
            for (unsigned i=0;i<4;++i) v|=uint32_t(data[pos++])<<(8*i);
            return v;
        };
        const auto vs=word(),ps=word();
        if (vs>65535 || ps>65535 || (vs && vs<3) || ps<3 ||
            data.size()<pos+data[2]+4*(vs+ps)) return {};
        MaterialRecord r;
        auto& p=r.programs;
        r.technique=data[0];
        r.mask=data[1];
        r.format.assign(reinterpret_cast<const char*>(data.data()+pos),data[2]);
        if (r.format.find('\0')!=r.format.npos) return {};
        pos+=data[2];
        uint8_t used=0;
        for (unsigned i=0;i<data[3];++i) {
            if (data.size()-pos<4 || data[pos]>Write::PixelRow) return {};
            Write w{Write::Kind(data[pos]),data[pos+1],data[pos+2],data[pos+3]};
            pos+=4;
            if (w.kind==Write::Texture) {
                if (w.slot>=4 || w.slot!=p.textures || w.key || w.value>=4) return {};
                used|=1u<<w.value;
                ++p.textures;
            } else if (w.kind==Write::Sampler) {
                if (w.slot>=4 || !((w.key>=1 && w.key<=3 && w.value==3) ||
                    (w.key>=5 && w.key<=7 && (w.value==1 || w.value==2)))) return {};
            } else {
                if (w.key || w.value || (w.kind==Write::PixelRow && w.slot>=32) ||
                    data.size()-pos<16) return {};
                for (auto& f:w.row) {
                    const auto bits=word();
                    std::memcpy(&f,&bits,4);
                    if (!std::isfinite(f)) return {};
                }
            }
            p.writes.push_back(w);
        }
        if (used!=r.mask || data.size()-pos!=4*(vs+ps)) return {};
        for (const auto& w:p.writes)
            if (w.kind==Write::Sampler && w.slot>=p.textures) return {};
        // The device API accepts a terminated token stream without a length.
        // Match its comment skipping before passing any data to the backend.
        auto shader=[&](unsigned n,uint32_t version,std::vector<uint32_t>& code) {
            for (unsigned i=0;i<n;++i) code.push_back(word());
            if (code.front()!=version || code.back()!=0xffff) return false;
            for (unsigned i=1;i<n-1;++i) {
                if (code[i]==0xffff) return false;
                if ((code[i]&0xffff)==0xfffe) {
                    i+=(code[i]>>16)&0x7fff;
                    if (i>=n-1) return false;
                }
            }
            return true;
        };
        p.nullVertex=!vs;
        if ((vs && !shader(vs,0xfffe0101,p.vertex)) || !shader(ps,0xffff0101,p.pixel)) return {};
        return r;
    }
};
}
