#include "../runtime/guest/buffer_bindings.h"
#include "../runtime/render/backend.h"
#include <cassert>

int main() {
    fo2guest::BufferBindings cache{};
    auto vertices=std::make_shared<BackendGeometry>(128,0,false);
    auto indices=std::make_shared<BackendGeometry>(32,2,false);
    std::weak_ptr<BackendGeometry> old=vertices,oldIndices=indices;
    assert(!cache.redundantStream(0,vertices,0,24));
    assert(!cache.redundantIndices(indices));
    assert(cache.redundantStream(0,vertices,0,24));
    assert(cache.redundantIndices(indices));
    assert(!cache.redundantStream(0,vertices,0,32));
    assert(!cache.redundantStream(0,vertices,8,32));
    assert(!cache.redundantStream(15,vertices,8,32));
    assert(!cache.redundantStream(16,vertices,8,32));
    vertices.reset();
    indices.reset();
    assert(!old.expired() && !oldIndices.expired());
    assert(!cache.redundantStream(0,std::make_shared<BackendGeometry>(128,0,false),8,32));
    assert(!old.expired());
    assert(!cache.redundantStream(15,nullptr,0,0) && old.expired());
    assert(!cache.redundantIndices(nullptr) && oldIndices.expired());
    assert(cache.redundantIndices(nullptr));
    cache.invalidate();
    assert(!cache.redundantIndices(nullptr));
    assert(!cache.redundantStream(15,nullptr,0,0));
}
