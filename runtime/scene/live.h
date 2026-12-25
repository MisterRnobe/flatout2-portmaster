#pragma once
#include "geometry.h"
#include "../host/frame_pipeline.h"
#include "../render/geometry_metrics.h"
#include "../render/written_range.h"
#include <array>
#include <optional>
#include "shadow.h"
#include "lighting.h"
#include <cstdlib>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#ifdef FO2_STREAM_COST
#include "../guest/ipad4_stream_cost.h"
#endif

namespace fo2render { struct Image; }
namespace fo2scene {
inline bool vehicleFinishEnabled() {
    static const bool enabled=[] {
        auto s=std::getenv("FO2_SCENE_PAINT");
        return !s || std::strcmp(s,"0");
    }();
    return enabled;
}
// RT adds a ray-only population to the same visible scene.
inline bool bodyModeSupported(const char* mode,const char* debug) {
    return (!mode || !std::strcmp(mode,"standard") || !std::strcmp(mode,"ssr") || !std::strcmp(mode,"rt")) &&
           (!debug || !*debug || !std::strcmp(debug,"off") || !std::strcmp(debug,"ssr") || !std::strcmp(debug,"ssr-mask"));
}
inline bool directBodies() {
    static const bool enabled=[] {
        auto mode=std::getenv("FO2_REFLECTION_MODE");
        auto flag=std::getenv("FO2_SCENE_BODIES");
        auto debug=std::getenv("FO2_DEBUG_VIEW");
        return vehicleFinishEnabled() && (!flag || std::strcmp(flag,"0")) &&
            bodyModeSupported(mode,debug);
    }();
    return enabled;
}
inline bool live() {
#ifdef FO2_NATIVE_ONLY
    return true;
#else
    static const bool on=[] {
        const auto* s=std::getenv("FO2_NATIVE_SCENE");
        return s && !std::strcmp(s,"1");
    }();
    return on;
#endif
}
inline bool tracking() {
    static const bool enabled=[] {
        const auto* path=std::getenv("FO2_SCENE_PREVIEW");
        const auto* capture=std::getenv("FO2_SCENE_CAPTURE");
        return live() || (path && *path && capture && !std::strcmp(capture,"1"));
    }();
    return enabled;
}
struct Resource {
    std::vector<uint8_t> bytes;
    uint64_t revision=0;
    bool index=false;
    bool dynamic=false;
    std::optional<std::array<uint8_t,32>> contentID;
    fo2render::WrittenRange written;
};
using Snapshot=std::shared_ptr<const Resource>;

// The registry owns the latest upload. A queued frame pins its exact revision,
// even after a handle is released, recycled or partially overwritten.
class Resources {
    std::mutex mutex;
    std::unordered_map<uint32_t,std::shared_ptr<Resource>> entries;
    struct Texture {
        std::shared_ptr<fo2render::Image> image;
        bool cube;
    };
    std::unordered_map<uint32_t,Texture> textures;
public:
    // These keys are only producer-side aliases. A submitted frame retains
    // the image itself, so retiring or reusing an alias cannot retarget it.
    void publishImage(uint32_t key,std::shared_ptr<fo2render::Image> image,bool cube) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!key) return;
        entries.erase(key);
        if (image) textures.insert_or_assign(key,Texture{std::move(image),cube});
        else textures.erase(key);
    }
    std::shared_ptr<fo2render::Image> image(uint32_t key,bool cube=false) {
        std::lock_guard<std::mutex> guard(mutex);
        auto it=textures.find(key);
        if (it==textures.end() || it->second.cube!=cube) return {};
        return it->second.image;
    }
    void clear() {
        std::lock_guard<std::mutex> guard(mutex);
        entries.clear();
        textures.clear();
    }
    void retire(uint32_t key) {
        std::lock_guard<std::mutex> guard(mutex);
        entries.erase(key);
        textures.erase(key);
    }
    Snapshot upload(uint32_t key,bool index,uint32_t size,uint32_t offset,
                const void* src,uint32_t length,bool discard,bool dynamic,
                const std::array<uint8_t,32>* id=nullptr) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!key || !src || !size || size>(32u<<20) || offset>size || length>size-offset) {
            entries.erase(key);
            return {};
        }
        auto& current=entries[key];
        if (!current || current->bytes.size()!=size || current->index!=index ||
            (current.use_count()!=1 && (discard || length==size))) {
            current=std::make_shared<Resource>();
            current->bytes.resize(size);
            if (auto* s=fo2render::geometryMetrics()) s->registryZero+=size;
            current->index=index;
        } else if (current.use_count()!=1) {
            current=std::make_shared<Resource>(*current);
            if (auto* s=fo2render::geometryMetrics()) s->clone+=size;
        }
        if (discard) {
            const auto cleared=current->written.discard(current->bytes.data(),offset,length);
            if (auto* s=fo2render::geometryMetrics()) s->registryZero+=cleared;
        }
        current->written.include(offset,length);
        ++current->revision;
        current->dynamic=dynamic;
        std::memcpy(current->bytes.data()+offset,src,length);
        if (auto* s=fo2render::geometryMetrics()) s->registry+=length;
        current->contentID.reset();
        if (id && !dynamic && !offset && length==size) current->contentID=*id;
        return current;
    }
    Snapshot get(uint32_t key,bool index) {
        std::lock_guard<std::mutex> guard(mutex);
        auto it=entries.find(key);
        return it!=entries.end() && it->second->index==index ? it->second : nullptr;
    }
};
inline Resources resources;
// Source meshes without resident handles can be immutable too. Promote
// only after matching the complete bytes in two different frames. A reused
// object address is a lookup hint, never a proof of resource identity.
class Streams {
    struct Entry {
        Snapshot resource;
        uint64_t frame;
        bool stable;
    };
    std::unordered_map<uint64_t,Entry> entries;
    size_t bytes=0;
    uint64_t frame=0;
public:
    void advance() {
        ++frame;
        if (frame%8) return;
        for (auto it=entries.begin();it!=entries.end();) {
            if (frame-it->second.frame>8) {
                bytes-=it->second.resource->bytes.size();
                it=entries.erase(it);
            } else ++it;
        }
    }
    // Guest storage is borrowed only for the comparison. Return owned bytes
    // and require a full match even when the object address hasn't changed.
    Snapshot match(uint32_t object,bool index,const void* data,size_t n) {
#ifdef FO2_STREAM_COST
        auto& profile=fo2streamcost::local();
        if (!index && data) profile.sample(data,n);
        fo2streamcost::Timing timer(profile.match);
#endif
        auto it=entries.find(uint64_t(object)*2+index);
        if (it==entries.end() || !data || !n) return {};
        auto& e=it->second;
        if ((!e.stable && e.frame==frame) || e.resource->bytes.size()!=n ||
#ifdef FO2_STREAM_COST
            !timer.same(data,e.resource->bytes.data(),n)) return {};
#else
            std::memcmp(data,e.resource->bytes.data(),n)) return {};
#endif
        e.frame=frame;
        e.stable=true;
        return e.resource;
    }
    Snapshot resolve(uint32_t object,bool index,std::vector<uint8_t>& data) {
#ifdef FO2_STREAM_COST
        fo2streamcost::Timing timer(fo2streamcost::local().resolve);
#endif
        uint64_t key=uint64_t(object)*2+index;
        auto found=entries.find(key);
        if (found!=entries.end()) {
            auto& e=found->second;
#ifdef FO2_STREAM_COST
            if (e.resource->bytes.size()==data.size() &&
                timer.same(e.resource->bytes.data(),data.data(),data.size())) {
#else
            if (e.resource->bytes==data) {
#endif
                e.stable|=e.frame!=frame;
                e.frame=frame;
                if (e.stable) {
                    data={};
                    return e.resource;
                }
                return {};
            }
            bytes-=e.resource->bytes.size();
            entries.erase(found);
        }
        if (data.size()+bytes<=(16u<<20) && entries.size()<8192) {
            auto r=std::make_shared<Resource>();
            r->bytes=data;
            if (auto* s=fo2render::geometryMetrics()) s->cache+=data.size();
            r->index=index;
            bytes+=data.size();
            entries.emplace(key,Entry{r,frame,false});
        }
        return {};
    }
};
struct Item {
    Mesh mesh;
    Snapshot vertex,index;
    Bounds staticBox{};
    bool bounded=false;
    uint8_t vehicle=0; // Frame-local owner, zero when provenance is unavailable.
    uint64_t motionKey=0; // Opaque object/transform identity, never dereferenced.
    bool rim=false;
    const auto& vertices() const { return vertex?vertex->bytes:mesh.updatedVertices; }
    const auto& indices() const { return index?index->bytes:mesh.updatedIndices; }
    uint32_t count() const {return mesh.strip?mesh.triangles+2:mesh.triangles*3;}
    uint32_t resolvedFirst=0;
    uint32_t first() const {return mesh.vb?mesh.base+mesh.minimum:resolvedFirst;}
    void detachBuffers() {
        resolvedFirst=first();
        mesh.vb=mesh.ib=0;
    }
    void bindBuffers() {
        if (mesh.vb) vertex=resources.get(mesh.vb,false);
        if (mesh.ib) index=resources.get(mesh.ib,true);
    }
    bool validRanges() const {
        if (!mesh.vertices || !mesh.triangles || mesh.vertices>65535 || mesh.triangles>65535 ||
            mesh.stride<12 || mesh.stride>256 || mesh.stride%4 || mesh.minimum>65535 ||
            mesh.base>65535 || (uint64_t(first())+mesh.vertices)*mesh.stride>vertices().size() ||
            (uint64_t(mesh.start)+count())*2>indices().size()) return false;
        return true;
    }
    bool valid() const {
        return validRanges() && validIndices();
    }
private:
    bool validIndices() const {
        for (uint32_t i=0;i<count();++i) {
            uint16_t k;
            std::memcpy(&k,indices().data()+2ull*(mesh.start+i),2);
            if (k<mesh.minimum || k-mesh.minimum>=mesh.vertices) return false;
        }
        return true;
    }
public:
    // Only registry uploads carry revisions. The owner check also rejects
    // released handles, recycled addresses and copy-on-write replacements.
    bool validForDraw() const {
#ifndef FO2_GLES2
        return valid();
#else
        if (!validRanges()) return false;
        if (!index || !index->revision || !index->index || index->dynamic)
            return validIndices();
        using namespace fo2host::pipeline;
        if (enabled() && !local().meshReuse()) return validIndices();
        struct Entry {
            std::weak_ptr<const Resource> owner;
            uint64_t revision;
            uint32_t start,count,minimum,vertices;
        };
        static thread_local std::array<Entry,512> cache{};
        const auto key=(uintptr_t(index.get())>>4) ^ (mesh.start*2654435761u);
        auto& e=cache[(key^(key>>16))&(cache.size()-1)];
        if (e.revision==index->revision && e.start==mesh.start && e.count==count() &&
            e.minimum==mesh.minimum && e.vertices==mesh.vertices &&
            !e.owner.owner_before(index) && !index.owner_before(e.owner)) {
            if (enabled()) {
                auto& line=local();
                ++line.indexHits;
                line.indicesSaved+=count();
                static thread_local unsigned verified=0;
                if (verified<1024) {
                    if (!validIndices()) return false;
                    if (++verified==1024) std::fprintf(stderr,"[MESH CHECK] index hits verified=1024\n");
                }
            }
            return true;
        }
        if (!validIndices()) return false;
        e={index,index->revision,mesh.start,count(),mesh.minimum,mesh.vertices};
        return true;
#endif
    }
};
inline bool bodyLayout(const Mesh& mesh) {
    return mesh.stride==36 && mesh.uvOffset==28;
}
inline bool vehiclePartLayout(const Mesh& mesh) {
    return mesh.stride==32 && mesh.uvOffset==24;
}
struct Shading {
    bool tree=false,cutout=false,puddle=false,unlit=false;
    Surface surface;
    VehiclePart part=VehiclePart::None;
};
struct Material : Shading {
    uint32_t detail=0; // tiled surface on UV1, modulates baked color on UV0
    uint32_t damage=0;
    std::array<uint32_t,2> cubes{};
    uint32_t baseColor=0; // opaque texture handle, resolved before submission
};
// Compute a conservative local box from the validated snapshot, including
// streamed deformations. Project its center and half extents into each tile.

inline Bounds bounds(const Item& item) {
    auto& m=item.mesh;
    const auto* data=item.vertices().data()+size_t(item.first())*m.stride;
    Bounds box;
    auto& lo=box.lo; auto& hi=box.hi;
    for (unsigned i=0;i<m.vertices;++i,data+=m.stride) {
        float p[3];
        std::memcpy(p,data,sizeof p);
        for (unsigned j=0;j<3;++j) {
            if (!i || lo[j]>p[j]) lo[j]=p[j];
            if (!i || hi[j]<p[j]) hi[j]=p[j];
        }
    }
    return box;
}
inline unsigned cascadeMask(const Bounds& box,const Matrix& world,const std::array<Matrix,2>& projections) {
    auto& lo=box.lo; auto& hi=box.hi;
    unsigned mask=0;
    for (unsigned tile=0;tile<2;++tile) {
        auto& projection=projections[tile];
        bool inside=true,nearInterior=tile==0;
        for (unsigned row=0;row<3;++row) {
            float center=projection[12+row],radius=0;
            for (unsigned j=0;j<4;++j) {
                float a=0;
                for (unsigned k=0;k<3;++k) a+=projection[k*4+row]*world[j*4+k];
                if (j==3) center+=a;
                else {
                    center+=a*(lo[j]+hi[j])*.5f;
                    radius+=std::abs(a)*(hi[j]-lo[j])*.5f;
                }
            }
            // Far PCF starts sampling at 0.82 near extent. Reserve 0.03
            // (48 cm) for filter support and independent texel snapping.
            if (row<2 && std::abs(center)+radius>=.79f) nearInterior=false;
            if (center-radius>1 || center+radius<(row==2 ? 0.f : -1.f)) inside=false;
        }
        if (inside && nearInterior) return 1;
        if (inside) mask|=1u<<tile;
    }
    return mask;
}
inline unsigned cascadeMask(const Item& item,const std::array<Matrix,2>& projections) {
    return cascadeMask(bounds(item),item.mesh.world,projections);
}
struct ShadowView {
    std::array<std::shared_ptr<fo2render::Image>,2> leafTextures{};
    std::vector<uint8_t> cutouts; // zero for solid, otherwise 1-based texture index
    unsigned staticCount=0, foliage=0;
    std::array<Matrix,2> projections;
    std::vector<Item> items;
    std::array<std::vector<size_t>,2> draws;
    unsigned offscreen=0;
    bool selectionFailed=false;
};
struct Packet {
    std::shared_ptr<const ShadowView> shadow;
    Material material;
    Lighting lighting;
    Matrix camera=identity,projection{};
    std::vector<Item> items;
    bool add(Mesh&& m, Streams* streams=nullptr,uint32_t object=0,Snapshot vertex={},Snapshot index={}) {
        Item item{std::move(m),std::move(vertex),std::move(index)};
        item.bindBuffers();
        if (!item.validForDraw()) return false;
        if (streams && object) {
            if (!item.vertex) item.vertex=streams->resolve(object,false,item.mesh.updatedVertices);
            if (!item.index) item.index=streams->resolve(object,true,item.mesh.updatedIndices);
        }
        items.push_back(std::move(item));
        return true;
    }
};
inline std::atomic<bool> unavailable{false};
}
