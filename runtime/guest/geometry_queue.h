#pragma once
#include "group_geometry.h"
#include "../render/written_range.h"

bool fo2UploadGroupGeometry(uint32_t,uint32_t,const void*,uint32_t,bool);
bool fo2QueueBufferBinding(fo2guest::GroupContext,bool,uint32_t,uint32_t);

namespace fo2guest {
// Unaligned eight-byte records in the game data, including the end marker.
struct AttributeRecord {
    uint16_t stream,offset;
    uint8_t type,method,usage,index;
};
static_assert(sizeof(AttributeRecord)==8);

struct GeometryView {
    uint32_t size=0;
    bool index=false,staging=false,busy=false;
};
struct GeometryMirror {
    uint8_t* bytes;
    fo2render::WrittenRange* written;
};
// Producer-only. The mirror is borrowed up to the next queue operation.
// Upload snapshots the bytes before returning.
struct GeometryQueue {
    static bool ready();
    static bool asynchronous();
    static uint32_t allocate(uint32_t,unsigned,bool,bool);
    static GeometryView lookup(uint32_t);
    static uint32_t map(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    static uint32_t unmap(uint32_t,bool);
    static uint32_t release(uint32_t,bool declaration);
    static bool bind(bool,uint32_t,uint32_t);
    static bool current(GroupContext);
    static bool canUpload();
    static GeometryMirror mirror(uint32_t,uint32_t);
    static void upload(uint32_t,uint32_t,const void*,uint32_t,bool);
    static uint32_t declaration(const AttributeRecord*,unsigned);
    static bool setDeclaration(uint32_t);
};
}
