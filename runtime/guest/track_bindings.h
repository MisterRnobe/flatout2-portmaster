#pragma once
#include "scene_reader.h"
#include "../scene/live.h"
#include "../content/track_geometry.h"

namespace fo2guest {
class TrackBindings {
    fo2content::Pack* pack;
    std::optional<fo2content::TrackGeometryTable> table;
    struct Stream {
        uint32_t handle=0;
        fo2scene::Snapshot snapshot;
    };
    std::vector<Stream> bound;
    fo2content::Key spatialKey{};

    fo2scene::Snapshot resolve(unsigned slot,uint32_t handle) {
        auto& current=bound[slot];
        if (current.handle) return current.handle==handle ? current.snapshot : nullptr;
        const auto& info=table->streams[slot];
        current.handle=handle;
        auto buffer=fo2scene::resources.get(handle,info.kind==2);
        if (!buffer || buffer->dynamic || buffer->bytes.size()!=size_t(info.count)*info.stride) return {};
        const auto& bytes=buffer->bytes;
        if (info.kind==1) {
            // Colours can differ between lighting variants sharing one W32 file.
            fo2content::Bytes xyz(size_t(info.count)*12);
            for (unsigned i=0;i<info.count;++i)
                std::memcpy(xyz.data()+12*i,bytes.data()+info.stride*i,12);
            if (pack->fingerprint(xyz.data(),xyz.size())!=info.digest) return {};
        } else if (pack->fingerprint(bytes.data(),bytes.size())!=info.digest) return {};
        return current.snapshot=std::move(buffer);
    }
public:
    template<class Read>
    TrackBindings(fo2content::Pack* source,Read read,uint32_t base,uint32_t count,uint32_t fixed)
        :pack(source) {
        uint32_t ib=0,handle=0;
        if (!pack || !read(base+40,&ib,4) || !ib || ib>UINT32_MAX-31 ||
            !read(ib+28,&handle,4)) return;
        auto snapshot=fo2scene::resources.get(handle,true);
        if (!snapshot || snapshot->dynamic) return;
        auto& bytes=snapshot->bytes;
        auto anchor=pack->fingerprint(bytes.data(),bytes.size());
        spatialKey={fo2content::TrackSpatial,count,fixed,0,anchor};
        table=fo2content::readTrack(*pack,count,fixed,anchor);
        if (table) bound.resize(table->streams.size());
    }
    std::vector<uint16_t> spatial() const {
        if (!table) return {};
        auto bytes=pack->read(spatialKey,4+4*table->draws.size());
        if (bytes.size()<8 || bytes.size()%4 || std::memcmp(bytes.data(),"FSP1",4)) return {};
        std::vector<uint16_t> result((bytes.size()-4)/2);
        std::memcpy(result.data(),bytes.data()+4,bytes.size()-4);
        return result;
    }

    explicit operator bool() const { return bool(table); }

    template<class Read>
    bool bind(Read read,unsigned row,const uint32_t (&h)[13],fo2scene::Item& item) {
        if (!table || row>=table->draws.size() || !h[9] || !h[10] ||
            h[9]>UINT32_MAX-39 || h[10]>UINT32_MAX-31 || ((h[2]&0x4000) && h[11])) return false;
        const auto& d=table->draws[row];
        if (!d.vertices) return false;
        const auto& v=table->streams[d.vb];
        const auto triangles=d.strip ? d.indices-2 : d.indices/3;
        uint32_t vertex[3],ib;
        if (h[3]!=v.layout || h[4]!=v.stride || h[5]!=4+d.strip ||
            h[6]!=(d.vertices | (triangles<<16)) || h[7]!=d.indices ||
            h[8]!=(d.first | (d.start<<16)) || !read(h[9]+28,vertex,12) ||
            vertex[0]!=v.stride || !vertex[2] || !read(h[10]+28,&ib,4) || !ib) return false;
        auto vb=resolve(d.vb,vertex[2]),idx=resolve(d.ib,ib);
        if (!vb || !idx) return false;
        fo2scene::Mesh mesh{d.vertices,triangles,v.stride,0,d.first,d.start,vertex[2],ib,0,fo2scene::identity};
        mesh.strip=d.strip;
        mesh.uvOffset=uvOffset(v.layout,v.stride);
        item={std::move(mesh),vb,idx};
        if (!item.valid()) return false;
        std::memcpy(item.staticBox.lo,d.lo,sizeof d.lo);
        std::memcpy(item.staticBox.hi,d.hi,sizeof d.hi);
        return true;
    }
};
}
