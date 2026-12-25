#pragma once
#include "../scene/live.h"
#include "scene_sort.h"
#include "../render/material_metrics.h"
#include "../scene/material_batch.h"
#include <cmath>
#include <cstring>
#include "../scene/lighting.h"

namespace fo2guest {
// 5ACF70 publishes the effect until the end of the pass. 5ACAA0 indexes
// the renderer's effect table. The material itself can outlive a switch
// between car_lights and car_lights_unlit, so sample at submission.
template<class Read>
fo2scene::GroupProgram wrapperProgram(Read read,uint32_t active) {
    using P=fo2scene::GroupProgram;
    uint32_t renderer=0;
    constexpr unsigned first=0,last=47;
    uint32_t effects[last-first+1]{};
    constexpr unsigned offset=0x22c+4*first;
    if (!active || !read(0x8da718,&renderer,4) ||
        !renderer || renderer>UINT32_MAX-offset-(sizeof effects-1) ||
        !read(renderer+offset,effects,sizeof effects)) return P::Unknown;
    P result=P::Unknown;
    for (unsigned i=first;i<=last;++i) {
        if (effects[i-first]!=active) continue;
        // Multiple library entries can share one effect object. Only accept
        // duplicates that resolve to the same program in the PC library.
        const auto previous=result;
        switch (i) {
            case 0: case 18: case 19: case 21: result=P::Static2x; break;
            case 3: case 7: case 32: result=P::Diffuse; break;
            case 4: case 8: result=P::Specular; break;
            case 6: result=P::Glass; break;
            case 11: result=P::Sheared; break;
            case 12: result=P::Scaled; break;
            case 13: result=P::ShadowMask; break;
            case 17: result=P::ShadowProjection; break;
            case 33: result=P::DriverMask; break;
            case 34: case 36: result=P::Window; break;
            case 35: result=P::LitWindow; break;
            case 10: result=P::Lamp; break;
            case 14: result=P::Directional; break;
            case 15: case 22: case 27: case 37: result=P::DefaultStatic; break; // perspective sprites or orthographic HUD
            case 16: result=P::Color; break;
            case 20: result=P::Tinted2x; break; // tree branches multiply vertex colors by c32
            case 23: result=P::Flare; break;
            case 24: result=P::Filter; break;
            case 41: result=P::Masked; break;
            case 42: case 44: case 45: case 46: result=P::Visibility; break;
            case 43: case 47: result=P::AlphaVisibility; break;
            case 26: result=P::Driver; break;
            case 38: result=P::FadedPaint; break;
            case 25: result=P::Water; break;
            case 40: result=P::Texture; break;
            default: return P::Unknown;
        }
        if (previous!=P::Unknown && previous!=result) return P::Unknown;
    }
    return result;
}

template<class Read>
fo2scene::GroupProgram activeProgram(Read read) {
    uint32_t active=0;
    return read(0x8e5698,&active,4) ? wrapperProgram(read,active) : fo2scene::GroupProgram::Unknown;
}

// Layout recovered from 553CA0 (sort/group) and 557060 (pass loop).
// A host sort retains the original index of each record.
template<class Read> bool transform(Read read, uint32_t addr, fo2scene::Matrix& out) {
    if (!addr || addr > UINT32_MAX-63 || !read(addr,out.data(),64)) return false;
    for (float v : out) if (!std::isfinite(v)) return false;
    return true;
}
// A synchronous view into the producer's sort plan. Guest passes without a
// host plan supply their list through the original queue descriptor.
struct SceneGroup {
    const SceneSort::Entry* entries=nullptr;
    uint32_t count=0;
    const SceneRecords* pending=nullptr;
    uint32_t slotIndex=UINT32_MAX;
    uint32_t list=0,lo=0,hi=0;
    uint32_t* world=nullptr; // Shared only during this synchronous sort.

    size_t bucketSize() const {
        return pending ? (*pending)[slotIndex].size() : (hi-lo)/16;
    }

    template<class Read> bool bind(Read read,uint32_t queues,uint32_t slot) {
        if (pending)
            return entries && slot==slotIndex && slot<pending->size() && count && count<=bucketSize();
        if (!queues || queues>UINT32_MAX-0x147 || slot>=20) return false;
        uint32_t range[2];
        if (!read(queues+16*slot,range,8)) return false;
        lo=range[0]; hi=range[1];
        if (!lo || hi<=lo || (hi-lo)%16) return false;
        if (!entries) {
            uint32_t group[2];
            if (!read(queues+0x140,group,8) || !group[0] || group[1]<=group[0] ||
                (group[1]-group[0])%4) return false;
            list=group[0];
            count=(group[1]-list)/4;
        }
        return count && count<=(hi-lo)/16;
    }
    template<class Read> bool record(Read read,uint32_t i,uint32_t (&words)[4]) const {
        if (i>=count) return false;
        if (pending) {
            if (!entries || slotIndex>=pending->size() || entries[i].source>=bucketSize()) return false;
            const auto& record=(*pending)[slotIndex][entries[i].source];
            std::memcpy(words,record.data(),sizeof words);
            return true;
        }
        uint32_t address;
        if (entries) {
            if (entries[i].source>=bucketSize()) return false;
            address=lo+16*entries[i].source;
        }
        else if (!read(list+4*i,&address,4)) return false;
        return address>=lo && address<hi && !((address-lo)%16) && read(address,words,16);
    }
};

template<class Read>
bool appendGroup(fo2scene::Frame& frame, Read read, uint32_t queues,
                 uint32_t slot, uint32_t material,SceneGroup group={}) {
    if (!material || !group.bind(read,queues,slot) || group.bucketSize()>8192) return false;
    auto n=group.count;
    if (frame.instances.size()+n>32768) return false;
    auto first=uint32_t(frame.instances.size());
    for (uint32_t i=0;i<n;++i) {
        uint32_t words[4];
        fo2scene::Matrix world=fo2scene::identity;
        if (!group.record(read,i,words) || !words[0] ||
            // Slot 17 has a palette descriptor instead of a world matrix.
            (slot!=17 && words[1] && !transform(read,words[1],world))) {
            frame.instances.resize(first);
            return false;
        }
        frame.instances.push_back({words[0],words[2],words[3]&0xffff0001u,world,words[1]});
    }
    frame.batches.push_back({slot,material,first,n});
    return true;
}

// 4C99F0 stores the environment + 0x30 at view + 0x1a4.
// 576690 binds the track properties. Snapshot them once per view.
template<class Read> fo2scene::Lighting readLighting(Read read,uint32_t view) {
    uint32_t ref=0;
    if (!view || view>UINT32_MAX-0x1a7 || !read(view+0x1a4,&ref,4) || ref<=0x30) return {};
    const uint32_t env=ref-0x30;
    fo2scene::Lighting light;
    float scale[2];
    if (env>UINT32_MAX-0x1afb || !read(env+0x1a80,light.toSun.data(),12) ||
        !read(env+0x19d0,light.sun.data(),12) || !read(env+0x19b0,light.ambient.data(),12) ||
        !read(env+0x1af4,scale,8)) return {};
    float length2=0;
    for (float v:light.toSun) length2+=v*v;
    if (!std::isfinite(length2) || length2<1e-8f) return {};
    for (float v:scale) if (!(v>=0 && v<=64)) return {};
    for (int i=0;i<3;++i) {
        light.toSun[i]/=std::sqrt(length2);
        if (!(light.sun[i]>=0 && light.sun[i]<=1 && light.ambient[i]>=0 && light.ambient[i]<=1))
            return {};
        light.sun[i]*=scale[0];
        light.ambient[i]*=scale[1];
    }
    light.valid=true;
    return light;
}

// The PC material holds a library index, a render family and a blend mode.
// The same library entry can be reused for a different queue or effect.
// Lamps (7/10/7/7) switch between lit and unlit programs at runtime.
template<class Read>
fo2scene::GroupProgram groupProgram(Read read,uint32_t slot,uint32_t material) {
    using P=fo2scene::GroupProgram;
    uint32_t ids[2],blend;
    if (slot<4 || slot>8 || !material || material>UINT32_MAX-147 ||
        !read(material+140,ids,sizeof ids) || !read(material+20,&blend,sizeof blend))
        return P::Unknown;
    if (slot==4 && ids[0]==15 && ids[1]==0) {
        if (blend==5) return P::ShadowProjection;
        if (blend==6) return P::Modulate;
    }
    if (slot==5 && ids[0]==0 && ids[1]==5 && blend==1) return P::Static2x;
    if (slot==7 && ids[0]==11 && ids[1]==7 && blend==1) return P::Sheared;
    if (slot==8 && ids[0]==6 && ids[1]==8 && blend==9) return P::Glass;
    return P::Unknown;
}

// Only opaque single-surface groups can use the basic pipeline.
// Layered terrain is classified separately.
template<class Read> bool basicMaterial(Read read,uint32_t material,fo2scene::Surface* surface=nullptr) {
    uint32_t blend=0,family=0;
    bool supported=material && material<=UINT32_MAX-147 &&
           read(material+20,&blend,4) && !blend && read(material+144,&family,4) &&
           family<=2;
    // Starting values for the observed material families, not authored PBR maps.
    if (supported && surface) *surface={family==2 ? .36f : family==1 ? .55f : .8f,0,family==2};
    return supported;
}
// The guest string at +112 has 16 bytes of inline storage or a 32-bit
// pointer, followed by size and capacity. Never retain guest memory.
template<class Read> std::string_view rawMaterialName(Read read,uint32_t material,char (&text)[96]) {
    uint32_t data[6]{};
    if (!material || material>UINT32_MAX-135 || !read(material+112,data,sizeof data)) return {};
    uint32_t length=data[4],capacity=data[5];
    if (!length || length>95 || length>capacity || capacity<15) return {};
    if (capacity==15) std::memcpy(text,data,length+1);
    else if (!data[0] || data[0]>UINT32_MAX-length || !read(data[0],text,length+1)) return {};
    if (text[length]) return {};
    return {text,length};
}
inline std::string_view normalizeMaterialName(char (&text)[96],size_t length) {
    for (size_t i=0;i<length;++i) {
        if (text[i]<32 || text[i]>126) return {};
        if (text[i]>='A' && text[i]<='Z') text[i]+='a'-'A';
    }
    return {text,length};
}
template<class Read> std::string_view materialName(Read read,uint32_t material,char (&text)[96]) {
    const auto name=rawMaterialName(read,material,text);
    return normalizeMaterialName(text,name.size());
}

// Only classification is stable. Texture wrappers, pass state and shader
// selection continue to come from the current guest material.
class EnvironmentCache {
    struct Entry {
        char name[96];
        uint8_t length=0;
        bool tiled=false;
        fo2scene::Environment result=fo2scene::Environment::Unknown;
    };
    std::vector<Entry> entries;
public:
    fo2scene::Environment resolve(uint32_t material,char (&text)[96],size_t length,bool tiled,bool& hit) {
        hit=false;
        if (!length || length>=sizeof text) return fo2scene::Environment::Unknown;
        if (entries.empty()) entries.resize(1024);
        auto& e=entries[(material*2654435761u)>>22];
        if (e.length==length && e.tiled==tiled && !std::memcmp(e.name,text,length)) {
            hit=true;
            return e.result;
        }
        std::memcpy(e.name,text,length);
        e.length=uint8_t(length);
        e.tiled=tiled;
        e.result=fo2scene::classifyEnvironment(normalizeMaterialName(text,length),tiled);
        return e.result;
    }
};
template<class Read> fo2scene::Environment environmentMaterial(Read read,uint32_t material,bool tiled,
                                                             EnvironmentCache* cache=nullptr) {
    char text[96];
    const auto name=rawMaterialName(read,material,text);
    bool hit=false;
    const auto result=cache ? cache->resolve(material,text,name.size(),tiled,hit) :
        fo2scene::classifyEnvironment(normalizeMaterialName(text,name.size()),tiled);
    fo2render::recordMaterialName(hit);
    return result;
}
// Match both the material pass and the vertex deformation program.
template<class Read> fo2scene::VehiclePart vehiclePart(Read read,uint32_t slot,uint32_t material) {
    using Part=fo2scene::VehiclePart;
    uint32_t shader[2],blend;
    if (!material || material>UINT32_MAX-147 || !read(material+140,shader,8) ||
        !read(material+20,&blend,4)) return Part::None;
    char text[96];
    if (slot==7 && shader[1]==7 && blend==1) {
        auto name=materialName(read,material,text);
        if (shader[0]==7 && name=="tire") return Part::Tire;
        if (shader[0]==11 && (name=="spring_front" || name=="shearspring")) return Part::ShearSpring;
        if (shader[0]==12 && name=="scalespring") return Part::ScaleSpring;
    }
    if (slot==17 && shader[0]==26 && shader[1]==17 && !blend) return Part::Driver;
    if (slot==8 && shader[0]==6 && shader[1]==8 && blend==9 &&
        materialName(read,material,text)=="window_front") return Part::Windshield;
    return Part::None;
}
template<class Read> bool puddleMaterial(Read read,uint32_t material) {
    uint32_t shader[2],blend;
    char text[96];
    return material && material<=UINT32_MAX-147 && read(material+140,shader,8) &&
        shader[0]==34 && shader[1]==8 && read(material+20,&blend,4) && blend==1 &&
        materialName(read,material,text)=="window_fresnel";
}
// Each material slot points at a game texture wrapper, not the COM handle.
template<class Read> uint32_t baseColor(Read read,uint32_t material) {
    uint32_t wrapper=0,handle=0;
    if (!material || material>UINT32_MAX-3 || !read(material,&wrapper,4) ||
        !wrapper || wrapper>UINT32_MAX-83 || !read(wrapper+80,&handle,4)) return 0;
    return handle;
}
// Static window surfaces can be sorted with opaque meshes but carry only
// the reflection cube. An unresolved base wrapper is not an absent map.
template<class Read> bool reflectionOnlyWindow(Read read,uint32_t material) {
    uint32_t shader[2],blend,base,effect;
    return material && material<=UINT32_MAX-147 &&
        read(material+140,shader,sizeof shader) && shader[0]==34 && !shader[1] &&
        read(material+20,&blend,4) && !blend && read(material,&base,4) && !base &&
        baseColor(read,material+4) && read(material+16,&effect,4) &&
        wrapperProgram(read,effect)==fo2scene::GroupProgram::Window;
}
// Family 3: pro_lightmapped_spec. Both layers must be resident.
template<class Read> uint32_t terrainDetail(Read read,uint32_t material) {
    uint32_t blend=0,family=0;
    if (!material || material>UINT32_MAX-147 || !read(material+20,&blend,4) || blend ||
        !read(material+144,&family,4) || family!=3) return 0;
    return baseColor(read,material+4);
}
inline bool terrainLayout(const fo2scene::Mesh& mesh) {
    return (mesh.stride==40 && mesh.uvOffset==24) || (mesh.stride==28 && mesh.uvOffset==12);
}
// Only the observed XYZ layouts with float2 texture coordinates.
inline uint32_t uvOffset(uint32_t fvf,uint32_t stride) {
    switch (fvf) {
        case 0x102: return stride==20 ? 12 : 0; // XYZ + UV
        case 0x142: return stride==24 ? 16 : 0; // diffuse
        case 0x112: return stride==32 ? 24 : 0; // normal
        case 0x152: return stride==36 ? 28 : 0; // normal + diffuse
        case 0x202: return stride==28 ? 12 : 0; // two UV sets, baked lighting
        case 0x212: return stride==40 ? 24 : 0; // normal + two UV sets
        default: return 0;
    }
}

// 5AD450 uses wrappers for resident buffers and CPU bytes for streaming
// and pending deformations. Copy only the latter while their owner is live.
#ifdef FO2_GLES2
// Lifetime is one synchronous packet build under the guest lock. Never
// cache mutable vertex/index payloads or retain guest pointers.
struct GroupHeaders {
    template<size_t N> struct Last {
        uint32_t address=0;
        uint32_t words[N];
        template<class Read>
        bool get(Read read,uint32_t at,void* out) {
            if (!at) return false;
            if (at!=address) {
                address=0;
                if (!read(at,words,sizeof words)) return false;
                address=at;
            } else if (fo2host::pipeline::enabled()) {
                ++fo2host::pipeline::local().headerHits;
                static thread_local unsigned verified=0;
                if (verified<256) {
                    if (!read(at,out,sizeof words) || std::memcmp(words,out,sizeof words)) return false;
                    if (++verified==256) std::fprintf(stderr,"[MESH CHECK] words=%zu verified=256\n",N);
                }
            }
            std::memcpy(out,words,sizeof words);
            return true;
        }
    };
    Last<13> mesh;
    Last<10> vertex;
    Last<1> index;
};
#endif
struct MeshReuse {
    fo2scene::Streams* streams;
    const void* (*view)(uint32_t,size_t);
    fo2scene::Snapshot vertex{},index{};
    size_t matched=0;
#ifdef FO2_GLES2
    GroupHeaders* headers=nullptr;
#endif
};
template<class Read> bool readMesh(Read read,const fo2scene::Instance& item,
                                   uint32_t id,fo2scene::Mesh& mesh,size_t budget,MeshReuse* reuse=nullptr) {
    uint32_t h[13];
    if (!item.object || item.object>UINT32_MAX-51) return false;
#ifdef FO2_GLES2
    auto* headers=reuse ? reuse->headers : nullptr;
    if (headers) {
        if (!headers->mesh.get(read,item.object,h)) return false;
    } else
#endif
    if (!read(item.object,h,sizeof h)) return false;
    const uint32_t vertices=h[6]&65535, triangles=h[6]>>16, indices=h[7]&65535;
    const bool strip=h[5]==5;
    if ((!strip && h[5]!=4) || !vertices || !triangles || h[4]<12 || h[4]>256 ||
        indices!=(strip ? triangles+2 : triangles*3)) return false;
    mesh={vertices,triangles,h[4],h[7]>>16,h[8]&65535,h[8]>>16,0,0,id,item.world};
    mesh.strip=strip;
    mesh.uvOffset=uvOffset(h[3],mesh.stride);
    auto copy=[&](uint32_t addr,size_t n,std::vector<uint8_t>& bytes,bool index) {
        if (!addr || n>budget || n-1>UINT32_MAX-addr) return false;
        budget-=n;
        if (reuse && reuse->streams && reuse->view) {
            const void* data=reuse->view(addr,n);
            if (!data) return false;
            auto& pin=index ? reuse->index : reuse->vertex;
            pin=reuse->streams->match(item.object,index,data,n);
            if (pin) {
                reuse->matched+=n;
                if (auto* s=fo2render::geometryMetrics()) s->matched+=n;
                return true;
            }
            bytes.assign(static_cast<const uint8_t*>(data),static_cast<const uint8_t*>(data)+n);
            if (auto* s=fo2render::geometryMetrics()) s->mesh+=n;
            return true;
        }
        if (auto* s=fo2render::geometryMetrics()) s->mesh+=n;
        bytes.resize(n);
        return read(addr,bytes.data(),n);
    };
    if (!h[9] || ((h[2]&0x4000) && h[11])) {
        if (!copy(h[11],size_t(vertices)*mesh.stride,mesh.updatedVertices,false)) return false;
        mesh.base=0;
    } else {
        uint32_t v[10];
        if (h[9]>UINT32_MAX-39) return false;
#ifdef FO2_GLES2
        if (headers) {
            if (!headers->vertex.get(read,h[9],v)) return false;
        } else
#endif
        if (!read(h[9],v,sizeof v)) return false;
        if (!v[9] || v[7]!=mesh.stride) return false;
        mesh.vb=v[9];
    }
    if (!h[10]) {
        if (!copy(h[12],indices*2,mesh.updatedIndices,true)) return false;
        mesh.start=0;
    } else {
        if (h[10]>UINT32_MAX-31) return false;
#ifdef FO2_GLES2
        if (headers) {
            if (!headers->index.get(read,h[10]+28,&mesh.ib)) return false;
        } else
#endif
        if (!read(h[10]+28,&mesh.ib,4)) return false;
        if (!mesh.ib) return false;
    }
    return true;
}

#ifdef FO2_GLES2
// A group is built synchronously without guest writes. Only remember
// resident, unposed meshes: streamed draws must still pay their byte budget.
struct GroupMeshes {
    struct Slot { uint32_t object=0,offset=0; };
    Slot slots[16]{};
    Slot& slot(uint32_t object) { return slots[(object>>2)&15]; }
    void remember(uint32_t object,const fo2scene::Packet& packet) {
        const auto& item=packet.items.back();
        if (item.mesh.vb && item.mesh.ib && item.vertex && item.index &&
            !item.vertex->dynamic && !item.index->dynamic)
            slot(object)={object,uint32_t(packet.items.size()-1)};
    }
    bool append(fo2scene::Packet& packet,const fo2scene::Instance& instance,uint32_t id) {
        auto s=slot(instance.object);
        if (!instance.object || s.object!=instance.object) return false;
        const auto& src=packet.items[s.offset];
        fo2scene::Item dst{src.mesh,src.vertex,src.index};
        dst.mesh.instance=id;
        dst.mesh.world=instance.world;
        packet.items.push_back(std::move(dst));
        return true;
    }
    template<class Read>
    static bool check(Read read,const fo2scene::Instance& instance,uint32_t id,const fo2scene::Item& got) {
        fo2scene::Item ref{};
        if (!readMesh(read,instance,id,ref.mesh,0)) return false;
        ref.bindBuffers();
        const auto& a=ref.mesh;
        const auto& b=got.mesh;
        return ref.valid() && ref.vertex==got.vertex && ref.index==got.index &&
            a.vertices==b.vertices && a.triangles==b.triangles && a.stride==b.stride &&
            a.base==b.base && a.minimum==b.minimum && a.start==b.start && a.strip==b.strip &&
            a.vb==b.vb && a.ib==b.ib && a.uvOffset==b.uvOffset && a.instance==b.instance &&
            a.world==b.world;
    }
};
#endif
}
