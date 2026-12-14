#include "../runtime/render/geometry_storage.h"
#include "../runtime/render/row_upload.h"
#include <cassert>

int main() {
    using namespace fo2render;
    GeometryStorage storage(4,2,true);
    const uint8_t input[]={1,2,3,4};
    assert(storage.upload(0,input,4,false));
    auto version=storage.data->version;
    assert(!storage.upload(UINT32_MAX,input,2,true));
    assert(!storage.upload(2,input,UINT32_MAX,true));
    assert(!storage.upload(0,nullptr,1,true));
    uint8_t part[2]={};
    assert(storage.readRange(2,part,2) && part[0]==3 && part[1]==4);
    assert(!storage.readRange(UINT32_MAX,part,2));
    assert(!storage.readRange(3,part,2) && !storage.readRange(0,nullptr,1));
    part[0]=42;
    assert(storage.data->bytes[2]==3);
    assert(storage.data->version==version && !storage.discards);
    assert(storage.upload(2,input,2,false));
    assert((storage.data->bytes==Bytes{1,2,1,2}));
    assert(storage.upload(2,input,2,true));
    assert((storage.data->bytes==Bytes{0,0,1,2}));
    assert(storage.discards==1 && storage.data->version==version+2);
    uint8_t output[4]={};
    const uint8_t first=9;
    assert(storage.upload(0,&first,1,false) && storage.read(output,4));
    assert(output[0]==9 && storage.data->version==version+3);

    const uint8_t padded[]={1,2,99,3,4};
    PixelUpload{padded,5,3,2,2}.copyTo(output,4,2,2);
    assert(!std::memcmp(output,input,4));
    for (PixelUpload bad : {PixelUpload{input,3,2,2,2},PixelUpload{input,4,1,2,2},
                            PixelUpload{input,4,2,1,2},PixelUpload{input,4,2,2,1}}) {
        output[0]=42;
        try { bad.copyTo(output,4,2,2); assert(false); }
        catch (const std::runtime_error&) { assert(output[0]==42); }
    }
}
