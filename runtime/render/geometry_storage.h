#pragma once
#include "commands.h"
#include "written_range.h"
#include "geometry_metrics.h"
#include <algorithm>
#include <cstring>

namespace fo2render {
// CPU backing for vertex and index streams. Only the render thread mutates
// published storage. A queued upload owns its source bytes until consumption.
// GPU bindings are refreshed on the next draw that sees a new version.
class GeometryStorage {
    bool valid(uint32_t offset,uint32_t bytes) const {
        return offset<=size && bytes<=size-offset;
    }
    WrittenRange written;
public:
    const uint32_t size;
    const unsigned indexBytes; // 0 for vertices
    const bool dynamic;
    const std::shared_ptr<Buffer> data=std::make_shared<Buffer>();
    uint64_t discards=0;

    GeometryStorage(uint32_t bytes,unsigned indexSize,bool streamed)
        : size(bytes),indexBytes(indexSize),dynamic(streamed) {
        data->streamed=streamed;
        data->bytes.resize(bytes);
    }
    GeometryStorage(const GeometryStorage&)=delete;
    GeometryStorage& operator=(const GeometryStorage&)=delete;

    bool upload(uint32_t offset,const void* source,uint32_t bytes,bool replace) {
        if (!valid(offset,bytes) || (bytes && !source)) return false;
        if (replace) {
            const auto cleared=written.discard(data->bytes.data(),offset,bytes);
            if (auto* s=geometryMetrics()) s->storageZero+=cleared;
            ++discards;
        }
        written.include(offset,bytes);
        if (bytes) std::memcpy(data->bytes.data()+offset,source,bytes);
        if (bytes || replace) ++data->version;
        return true;
    }

    bool readRange(uint32_t offset,void* destination,uint32_t bytes) const {
        if (!valid(offset,bytes) || !destination) return false;
        if (bytes) std::memcpy(destination,data->bytes.data()+offset,bytes);
        return true;
    }
    bool read(void* destination,uint32_t bytes) const {
        return bytes==size && readRange(0,destination,bytes);
    }
};
}
