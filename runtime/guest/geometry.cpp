#include "geometry_queue.h"
#include "frame_submission.h"
#include "session_queue.h"
#include "../render/geometry_metrics.h"
#include <cstring>
#include <stdexcept>

using fo2guest::GeometryQueue;
namespace {
constexpr uint32_t invalidCall=0x8876086cu;
constexpr uint32_t dynamicUsage=0x200;
bool writable(fo2guest::GeometryView view,uint32_t offset,uint32_t bytes) {
    return view.size && !view.staging && !view.busy && offset<=view.size && bytes<=view.size-offset;
}
bool bind(bool index,uint32_t handle,uint32_t stride) {
    return GeometryQueue::bind(index,handle,index ? 0 : stride);
}
}

bool fo2GroupBuffer(uint32_t handle,bool index,uint32_t offset,uint32_t bytes) {
    const auto view=GeometryQueue::lookup(handle);
    return view.size && view.index==index && (!bytes || writable(view,offset,bytes));
}

bool fo2UploadGroupGeometry(uint32_t handle,uint32_t offset,const void* source,uint32_t bytes,bool discard) {
    if (!source || !bytes || !GeometryQueue::canUpload()) return false;
    const auto view=GeometryQueue::lookup(handle);
    if (!writable(view,offset,bytes)) return false;
    auto mirror=GeometryQueue::mirror(handle,view.size);
    if (mirror.bytes) {
        auto* base=mirror.bytes;
        if (discard) {
            const auto cleared=mirror.written->discard(base);
            if (auto* s=fo2render::geometryMetrics()) s->guestZero+=cleared;
        }
        std::memmove(base+offset,source,bytes);
        mirror.written->include(offset,bytes);
    }
    GeometryQueue::upload(handle,offset,source,bytes,discard);
    return true;
}

bool fo2QueueBufferBinding(fo2guest::GroupContext context,bool index,uint32_t handle,uint32_t stride) {
    return GeometryQueue::current(context) && bind(index,handle,stride);
}

extern "C" uint32_t fo2_geometry_ready() {
    return GeometryQueue::ready();
}

extern "C" int fo2_unbind_geometry() {
    if (!fo2_geometry_ready()) return 0;
    // Keep stream zero and indices ahead of the declaration reset in the FIFO.
    if (fo2_bind_geometry(0,0,0) || fo2_bind_geometry(1,0,0))
        throw std::runtime_error("Geometry unbind failed");
    return 1;
}

extern "C" uint32_t fo2_create_geometry(uint32_t output,uint32_t bytes,uint32_t indexBytes,uint32_t usage) {
    if (!fo2_geometry_ready() || !output || !bytes || (indexBytes && indexBytes!=2 && indexBytes!=4))
        return invalidCall;
    const bool deferred=GeometryQueue::asynchronous() && bytes<=(16u<<20);
    const auto handle=GeometryQueue::allocate(bytes,indexBytes,(usage&dynamicUsage)!=0,deferred);
    std::memcpy(static_cast<uint8_t*>(fo2guest::session::guestBase)+output,&handle,sizeof(handle));
    return handle ? 0 : invalidCall;
}

extern "C" uint32_t fo2_map_geometry(uint32_t handle,uint32_t offset,uint32_t bytes,uint32_t output,uint32_t flags) {
    const auto view=GeometryQueue::lookup(handle);
    if (!output || !view.size || view.staging || offset>view.size || bytes>view.size-offset) return invalidCall;
    return GeometryQueue::map(handle,offset,bytes,output,flags);
}

extern "C" uint32_t fo2_unmap_geometry(uint32_t handle) {
    const auto view=GeometryQueue::lookup(handle);
    return view.size ? GeometryQueue::unmap(handle,view.staging) : invalidCall;
}

extern "C" uint32_t fo2_release_geometry(uint32_t handle) {
    return GeometryQueue::release(handle,false);
}

extern "C" uint32_t fo2_bind_geometry(uint32_t indices,uint32_t handle,uint32_t stride) {
    return fo2_geometry_ready() && indices<=1 && bind(indices,handle,stride) ? 0 : invalidCall;
}

extern "C" uint32_t fo2_create_declaration(uint32_t address) {
    if (!address) return 0;
    fo2guest::AttributeRecord records[65];
    auto* base=static_cast<uint8_t*>(fo2guest::session::guestBase);
    unsigned count=0;
    for (auto& record:records) {
        if (address>UINT32_MAX-sizeof(record)) return 0;
        std::memcpy(&record,base+address,sizeof(record));
        ++count;
        if (record.stream==0xff) return GeometryQueue::declaration(records,count);
        address+=sizeof(record);
    }
    return 0;
}

extern "C" uint32_t fo2_release_declaration(uint32_t key) {
    return GeometryQueue::release(key,true);
}

extern "C" void fo2_set_declaration(uint32_t declaration) {
    if (!GeometryQueue::setDeclaration(declaration))
        throw std::runtime_error("Invalid vertex declaration");
}
