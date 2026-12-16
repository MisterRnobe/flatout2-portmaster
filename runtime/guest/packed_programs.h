#pragma once
#include "../scene/material_instance.h"
#include "../render/state_update.h"
#include <vector>
#include <cstring>
#include <cmath>
#include <limits>

namespace fo2guest {
// Bounded FX9 subset used by the known single-pass materials.
struct PackedPrograms {
    using Pass=fo2scene::MaterialPass;
    struct Write {
        enum Kind { Texture,Sampler,VertexRow,PixelRow } kind;
        unsigned slot,key=0,value=0;
        Pass::Vector row{};
    };
    std::vector<Write> writes;
    std::vector<uint32_t> vertex,pixel;
    unsigned textures=0;
    bool nullVertex=false;
    explicit operator bool() const { return (nullVertex || !vertex.empty()) && !pixel.empty(); }

    // Values borrow the compiled rows only for the duration of emit().
    // Keep guest handles separate from the backend resource pointer.
    template<class Emit>
    void emit(const std::array<uint32_t,4>& bound,fo2render::ProgramPair pair,Emit write) const {
        using F=fo2render::StateField;
        for (const auto& w:writes) {
            switch (w.kind) {
            case Write::Texture: write({F::Texture,w.slot},bound.at(w.value));break;
            case Write::Sampler: write({F::Sampler,w.slot,w.key,w.value},0);break;
            case Write::VertexRow: case Write::PixelRow:
                write({w.kind==Write::VertexRow ? F::VertexFloat : F::PixelFloat,
                       w.slot,0,1,nullptr,w.row.data()},0);
                break;
            }
        }
        // A null vertex program explicitly unbinds the previous one.
        write({F::VertexProgram,0,0,0,pair.vertex},0);
        write({F::PixelProgram,0,0,0,pair.pixel},0);
    }

    // Box4 uses sampler_state expressions and an inline PS with a CTAB
    // comment. The source and compiled payload are both fingerprinted, so
    // the fixed shader range and four identical sampler layouts are valid
    // only for this exact compiler output. Never scan unknown FX for tokens.
    static constexpr std::string_view box4Digest=
        "fea6095adbd5353f5caf0c4ce1ab8b6a6a272e7ba54ef111f2c3322e6c8c5abf";
    static PackedPrograms box4(const std::vector<uint8_t>& fx,std::string_view digest) {
        if (digest!=box4Digest || fx.size()!=2356) return {};
        constexpr size_t offset=466*4,words=91;
        static_assert(offset+words*4<=2356);
        PackedPrograms result;
        result.pixel.resize(words);
        std::memcpy(result.pixel.data(),fx.data()+offset,words*4);
        if (result.pixel.front()!=0xffff0101 || result.pixel[1]!=0x003afffe ||
            result.pixel[2]!=0x42415443 || result.pixel.back()!=0xffff) return {};
        result.nullVertex=true;
        result.textures=4;
        for (unsigned slot=0;slot<result.textures;++slot) {
            result.writes.push_back({Write::Texture,slot,0,slot});
            result.writes.push_back({Write::Sampler,slot,1,3}); // clamp U
            result.writes.push_back({Write::Sampler,slot,2,3}); // clamp V
            result.writes.push_back({Write::Sampler,slot,6,1}); // point min
            result.writes.push_back({Write::Sampler,slot,5,2}); // linear mag
            result.writes.push_back({Write::Sampler,slot,7,2}); // linear mip
        }
        return result;
    }

    // The compiler stores float4 literals as a tiny constant program.
    // Accept only a vector copy or four scalar copies from literal zero.
    static bool literal(const uint8_t* bytes,size_t size,Pass::Vector& row) {
        if (size!=196 && size!=292) return false;
        auto get=[&](size_t i) {
            uint32_t v;
            std::memcpy(&v,bytes+4*i,4);
            return v;
        };
        const unsigned copies=size==196 ? 1 : 4;
        if (get(0)!=0x46580200 || get(1)!=0x16fffe || get(2)!=0x42415443 ||
            get(24)!=0xafffe || get(25)!=0x54494c43 || get(26)!=4 ||
            get(35)!=(copies==1 ? 0xcfffeu : 0x24fffeu) ||
            get(36)!=0x434c5846 || get(37)!=copies || get(size/4-1)!=0xffff) return false;
        for (unsigned i=0;i<copies;++i) {
            const unsigned at=38+i*8;
            if (get(at)!=(copies==1 ? 0x10000004u : 0x10000001u) ||
                get(at+1)!=1 || get(at+2) || get(at+3)!=1 || get(at+4) ||
                get(at+5) || get(at+6)!=4 || get(at+7)!=i) return false;
        }
        for (unsigned i=0;i<4;++i) {
            double value;
            std::memcpy(&value,bytes+108+(copies==1 ? 8*i : 0),8);
            if (!std::isfinite(value) || std::abs(value)>std::numeric_limits<float>::max()) return false;
            row[i]=float(value);
        }
        return true;
    }

    static PackedPrograms decode(const Pass& pass,const std::vector<uint8_t>& fx) {
        if (fx.size()<16 || fx.size()%4 || fx.size()>1024*1024 ||
            pass.constantCount>pass.constants.size()) return {};
        PackedPrograms result;
        unsigned parameters=0;
        while (parameters<4 && (pass.parameters&(1u<<parameters))) ++parameters;
        if (pass.parameters!=(1u<<parameters)-1) return {};
        auto word=[&](size_t i) {
            uint32_t v;
            std::memcpy(&v,fx.data()+4*i,4);
            return v;
        };
        if (word(0)!=0xfeff0901 || word(1)%4) return {};
        const size_t total=fx.size()/4,base=2+word(1)/4;
        if (base+4>total) return {};
        result.nullVertex=word(base+2)==3;
        const unsigned stages=result.nullVertex ? 1 : 2;
        const unsigned n=parameters+1+stages;
        if (word(base)!=n || word(base+1)!=1 || word(base+2)!=2*stages+1) return {};
        const auto technique=base+4+4*n;
        if (technique+6>total || word(technique+1) || word(technique+2)!=1 || word(technique+4)) return {};
        const auto count=word(technique+5);
        if (count<2 || count>31) return {};
        const size_t table=technique+6+4*count;
        if (table+4>=total || word(table)!=n) return {};
        // Consume each declared binding exactly once, in compiled order.
        auto remaining=pass.slots;
        unsigned constants=0;
        for (unsigned i=0;i<count;++i) {
            const auto entry=technique+6+4*i;
            const auto op=word(entry),slot=word(entry+1),offset=word(entry+3);
            if (offset%4 || offset>=word(1)) return {};
            const auto value=word(2+offset/4);
            if (i>=count-2) {
                if (op!=146+i-(count-2) || slot) return {};
                if (op==146 && result.nullVertex && value) return {};
                continue;
            }
            if (op==148 || op==156) {
                if (!pass.constant(op==148,slot)) return {};
                const auto kind=op==148 ? Write::VertexRow : Write::PixelRow;
                for (const auto& w:result.writes) if (w.kind==kind && w.slot==slot) return {};
                result.writes.push_back({kind,slot});
                ++constants;
                continue;
            }
            if (slot>=remaining.size()) return {};
            auto& desc=remaining[slot];
            if (op==164) {
                if (slot!=result.textures || desc.parameter>=parameters) return {};
                result.writes.push_back({Write::Texture,slot,0,desc.parameter});
                desc.parameter=0xff;
                ++result.textures;
                continue;
            }
            if (op>=165 && op<=167) {
                const auto axis=1u<<(op-165);
                if (!(desc.clampAxes&axis) || value!=3) return {};
                desc.clampAxes&=~axis;
            } else if (op==169 || op==170) {
                auto& filter=op==169 ? desc.magnification : desc.minification;
                if (filter==Pass::Filter::Inherit || value!=(filter==Pass::Filter::Linear ? 2u : 1u)) return {};
                filter=Pass::Filter::Inherit;
            } else return {};
            result.writes.push_back({Write::Sampler,slot,op-164,value});
        }
        for (const auto& slot:remaining)
            if (slot.parameter!=0xff || slot.clampAxes || slot.minification!=Pass::Filter::Inherit ||
                slot.magnification!=Pass::Filter::Inherit) return {};
        const auto refs=result.textures+stages+constants;
        if (constants!=pass.constantCount || word(base+3)!=n+1+result.textures+stages ||
            word(table+1)!=refs) return {};
        auto pos=table+2;
        auto program=[&](uint32_t id,uint32_t version,std::vector<uint32_t>& out) {
            if (total-pos<2 || word(pos)!=id || word(pos+1)%4) return false;
            const size_t count=word(pos+1)/4;
            pos+=2;
            if (count<3 || count>=65536 || count>total-pos || word(pos)!=version ||
                word(pos+count-1)!=0xffff) return false;
            // Only the simple 1.1 streams have no embedded comments.
            for (size_t i=1;i+1<count;++i)
                if (word(pos+i)==0xffff || (word(pos+i)&0xffff)==0xfffe) return false;
            out.resize(count);
            std::memcpy(out.data(),fx.data()+4*pos,4*count);
            pos+=count;
            return true;
        };
        if (!program(n,0xffff0101,result.pixel) ||
            (!result.nullVertex && !program(n-1,0xfffe0101,result.vertex))) return {};
        for (unsigned id=n-stages;id;--id) {
            if (total-pos<2 || word(pos)!=id || word(pos+1)>4*(total-pos-2)) return {};
            pos+=2+(word(pos+1)+3)/4;
        }
        // References are indexed by assignment, including repeated Tex0
        // bindings and constant programs emitted in reverse order.
        uint32_t seen=0;
        for (unsigned i=0;i<refs;++i) {
            if (total-pos<6 || word(pos) || word(pos+1) || word(pos+2)!=UINT32_MAX) return {};
            const auto index=word(pos+3),type=word(pos+4),size=word(pos+5);
            pos+=6;
            if (index>=count || (seen&(1u<<index)) || !size || size>4*(total-pos)) return {};
            seen|=1u<<index;
            const auto* data=fx.data()+pos*4;
            if (index>=count-2) {
                if (index<count-stages || type!=1 || data[size-1]) return {};
            } else {
                auto& w=result.writes[index];
                if (w.kind==Write::Texture) {
                    if (type!=1 || size!=5 || std::memcmp(data,"Tex",3) ||
                        data[3]!='0'+w.value || data[4]) return {};
                } else if (w.kind==Write::Sampler || type || !literal(data,size,w.row)) return {};
            }
            pos+=(size+3)/4;
        }
        if (pos!=total) return {};
        return result;
    }
};
}
