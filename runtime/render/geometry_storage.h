#pragma once
#include "commands.h"
#include <algorithm>
#include <cstring>

namespace fo2render {
// CPU backing for vertex and index streams. Only the render thread mutates
// published storage. A queued upload owns its source bytes until consumption.
// GPU bindings are refreshed on the next draw that sees a new version.
class GeometryStorage {
    enum class Mapping { None, Read, Write };
    Mapping mapping=Mapping::None;

    bool valid(uint32_t offset,uint32_t bytes) const {
        return offset<=size && bytes<=size-offset;
    }
    void discard() {
        std::fill(data->bytes.begin(),data->bytes.end(),0);
        ++discards;
    }
public:
    const uint32_t size;
    const unsigned indexBytes; // 0 for vertices
    const bool dynamic;
    const std::shared_ptr<Buffer> data=std::make_shared<Buffer>();
    uint64_t discards=0;

    GeometryStorage(uint32_t bytes,unsigned indexSize,bool streamed)
        : size(bytes),indexBytes(indexSize),dynamic(streamed) {
        data->bytes.resize(bytes);
    }
    GeometryStorage(const GeometryStorage&)=delete;
    GeometryStorage& operator=(const GeometryStorage&)=delete;

    bool upload(uint32_t offset,const void* source,uint32_t bytes,bool replace) {
        if (mapping!=Mapping::None || !valid(offset,bytes) || (bytes && !source)) return false;
        if (replace) discard();
        if (bytes) std::memcpy(data->bytes.data()+offset,source,bytes);
        if (bytes || replace) ++data->version;
        return true;
    }

    bool read(void* destination,uint32_t bytes) const {
        if (mapping==Mapping::Write || bytes!=size || !destination) return false;
        if (bytes) std::memcpy(destination,data->bytes.data(),bytes);
        return true;
    }

    // Compatibility callers can map directly. A zero length covers the tail.
    bool map(uint32_t offset,uint32_t bytes,bool readOnly,bool replace,void** out) {
        if (!out || mapping!=Mapping::None || !valid(offset,bytes) || (readOnly && replace)) return false;
        if (replace) discard();
        *out=size ? data->bytes.data()+offset : nullptr;
        mapping=readOnly ? Mapping::Read : Mapping::Write;
        return true;
    }
    bool unmap() {
        if (mapping==Mapping::None) return false;
        if (mapping==Mapping::Write) ++data->version;
        mapping=Mapping::None;
        return true;
    }
};
}
