#include "../runtime/guest/buffer_bindings.h"
#include <cassert>

int main() {
    fo2guest::BufferBindings cache{};
    assert(!cache.redundantStream(0,7,0,24,1));
    assert(!cache.redundantIndices(8,1));
    assert(cache.redundantStream(0,7,0,24,1));
    assert(cache.redundantIndices(8,1));
    assert(!cache.redundantStream(0,7,0,32,1));
    assert(!cache.redundantStream(0,7,8,32,1));
    assert(!cache.redundantStream(1,7,8,32,1));
    assert(!cache.redundantStream(4,7,8,32,1));
    assert(!cache.redundantStream(0,7,8,32,2));
    assert(!cache.redundantIndices(8,2));
    assert(!cache.redundantIndices(0,2));
    assert(cache.redundantIndices(0,2));
    cache.invalidate();
    assert(!cache.redundantIndices(0,2));
    assert(!cache.redundantStream(0,7,8,32,2));
}
