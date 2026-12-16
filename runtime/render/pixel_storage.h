#pragma once
#include "row_upload.h"
#include <memory>
#include <vector>

namespace fo2render {
// The FIFO owns the backing store until consumption. Surface views select a
// single face and mip. No device, guest handle or wrapper is needed to write.
struct PixelStorage {
    virtual ~PixelStorage() = default;
    virtual bool uploadBlocks(std::vector<std::vector<uint8_t>> = {}) { return false; }
    virtual bool uploadLevel(uint32_t face,uint32_t level,const PixelUpload& payload)=0;
    virtual bool uploadRGBA(uint32_t level,uint32_t width,uint32_t height,
                            const uint8_t* pixels,size_t bytes)=0;
    virtual bool readLevel(uint32_t face,uint32_t level,void* dst,size_t bytes,uint32_t pitch)=0;
};

struct PixelTarget {
    std::shared_ptr<PixelStorage> storage;
    uint32_t face=0,level=0;
    bool upload(const PixelUpload& payload) const {
        return storage && storage->uploadLevel(face,level,payload);
    }
    bool read(void* dst,size_t bytes,uint32_t pitch) const {
        return storage && storage->readLevel(face,level,dst,bytes,pitch);
    }
};
}
