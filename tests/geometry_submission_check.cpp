#include "../runtime/guest/geometry_queue.h"
#include "../runtime/guest/frame_submission.h"
#include <cassert>
#include <cstring>
#include <vector>

using namespace fo2guest;
namespace {
uint8_t guest[1024]{},mirror[16]{};
fo2render::WrittenRange written;
GeometryView view{16,false,false,false};
std::vector<uint32_t> bindings;
std::vector<uint8_t> snapshot;
bool deferred,dynamic;
}
namespace fo2guest {
namespace session { void* guestBase=guest; }
bool GeometryQueue::ready() {
    return true;
}
bool GeometryQueue::asynchronous() {
    return true;
}
uint32_t GeometryQueue::allocate(uint32_t,unsigned,bool streamed,bool async) {
    dynamic=streamed;
    deferred=async;
    return 42u;
}
fo2guest::GeometryView GeometryQueue::lookup(uint32_t key) {
    return key==42 ? view : GeometryView{};
}
uint32_t GeometryQueue::map(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) {
    return 0u;
}
uint32_t GeometryQueue::unmap(uint32_t,bool) {
    return 0u;
}
uint32_t GeometryQueue::release(uint32_t,bool) {
    return 0u;
}
bool GeometryQueue::bind(bool index,uint32_t key,uint32_t stride) {
    assert(!index || !stride);
    bindings.push_back(key*2+index);
    return true;
}
bool GeometryQueue::current(GroupContext context) {
    return context.generation==7;
}
bool GeometryQueue::canUpload() {
    return true;
}
fo2guest::GeometryMirror GeometryQueue::mirror(uint32_t,uint32_t) {
    return GeometryMirror{::mirror,&written};
}
void GeometryQueue::upload(uint32_t,uint32_t,const void* source,uint32_t bytes,bool) {
    const auto* data=static_cast<const uint8_t*>(source);
    snapshot.assign(data,data+bytes);
}
uint32_t GeometryQueue::declaration(const AttributeRecord* records,unsigned count) {
    assert(records[count-1].stream==0xff);
    return count;
}
bool GeometryQueue::setDeclaration(uint32_t) {
    return true;
}
}

int main() {
    assert(fo2_create_geometry(1,16,3,0));
    assert(!fo2_create_geometry(1,16,2,0x200) && dynamic && deferred);
    assert(guest[1]==42);
    assert(!fo2_create_geometry(1,(16u<<20)+1,0,0) && !dynamic && !deferred);
    assert(fo2GroupBuffer(42,false,0,16) && !fo2GroupBuffer(42,true,0,16));
    uint8_t data[]={3,4,5,6};
    assert(!fo2UploadGroupGeometry(42,UINT32_MAX,data,4,true));
    view.busy=true;
    assert(!fo2UploadGroupGeometry(42,0,data,4,true));
    view.busy=false;
    assert(fo2UploadGroupGeometry(42,0,data,4,false));
    assert(fo2UploadGroupGeometry(42,12,data,4,true));
    data[0]=0;
    assert(!mirror[0] && mirror[12]==3 && snapshot[0]==3);
    assert(!fo2QueueBufferBinding({6,0},false,42,16));
    assert(fo2QueueBufferBinding({7,0},true,42,16));
    assert(fo2_unbind_geometry() && (bindings==std::vector<uint32_t>{85,0,1}));

    // Deliberately unaligned. The last of 65 records must terminate the table.
    assert(!fo2_create_declaration(17) && !fo2_create_declaration(UINT32_MAX));
    AttributeRecord end{0xff};
    std::memcpy(guest+17+64*sizeof(end),&end,sizeof(end));
    assert(fo2_create_declaration(17)==65);
}
