#include "../runtime/render/material_geometry.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using fo2scene::MaterialBatch;
    MaterialGeometry geometry{std::make_shared<Buffer>(),std::make_shared<Buffer>(),8,36,2};
    geometry.vertices->bytes.resize(8+36*4);
    geometry.indices->bytes.resize(2*9);
    MaterialBatch batch{1,0,3,2,-2,2,4};
    Draw d;
    assert(geometry.bind(d,batch));
    assert(d.indexStart==3 && d.baseVertex==-2 && d.count==6 && d.indexSize==2);
    assert(d.offsets[0]==8 && d.strides[0]==36 && d.primitive==Primitive::Triangles);
    auto previous=d.indices;
    geometry.indices=std::make_shared<Buffer>();
    geometry.indexBytes=4;
    geometry.indices->bytes.resize(35);
    assert(!geometry.bind(d,batch) && d.indices==previous);
    geometry.indices->bytes.resize(36);
    assert(geometry.bind(d,batch) && d.indexSize==4);
    assert(!geometry.bind(d,batch,true));
    batch.base=-3;
    assert(!geometry.bind(d,batch));
    batch.base=INT32_MAX;
    assert(!geometry.bind(d,batch));
    batch.base=-2;
    geometry.vertices->bytes.pop_back();
    assert(!geometry.bind(d,batch));
    geometry.vertices=std::make_shared<Buffer>();
    geometry.vertices->bytes.resize(4*36);
    geometry.offset=0;
    MaterialBatch strip{0,1,80,2,0,0,0};
    assert(!geometry.bind(d,strip));
    assert(geometry.bind(d,strip,true));
    assert(!d.indices && !d.vertexStart && !d.baseVertex && d.count==4 && d.primitive==Primitive::TriangleStrip);
    std::weak_ptr<Buffer> retained=geometry.vertices;
    geometry.vertices.reset();
    assert(!retained.expired() && !geometry.bind(d,strip));
    d.streams[0].reset();
    assert(retained.expired());
}
