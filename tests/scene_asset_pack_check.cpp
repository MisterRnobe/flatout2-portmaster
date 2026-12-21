#include "../runtime/content/asset_pack.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace fo2content;
static Digest checksum(const void* data,size_t n) {
    Digest d{};
    for (size_t i=0;i<n;++i) d[i%32]^=static_cast<const uint8_t*>(data)[i];
    return d;
}
int main() {
    auto path=std::filesystem::temp_directory_path()/("fo2-pack-"+std::to_string(getpid()));
    const Key key{RGBA,1,1,1,{}};
    Bytes bytes(48+92);
    std::memcpy(bytes.data(),"FAC1",4);
    bytes[4]=1;
    bytes[40]=42;
    bytes[48]=RGBA;
    bytes[52]=bytes[56]=bytes[60]=1;
    bytes[48+48]=42;
    bytes[48+80]=40;
    bytes[48+88]=4;
    auto save=[&] {
        auto check=checksum(bytes.data()+48,92);
        std::memcpy(bytes.data()+8,check.data(),32);
        std::ofstream(path,std::ios::binary).write(reinterpret_cast<char*>(bytes.data()),bytes.size());
    };
    save();
    {
        Pack pack(path.c_str(),checksum);
        assert(!pack.empty());
        assert((pack.read(key,4)==Bytes{42,0,0,0}));
        uint8_t blocks[16]{};
        blocks[8]=33; // Padding after a complete DXT1 block isn't part of the key.
        assert((pack.texture(1,1,1,blocks,sizeof blocks)==Bytes{42,0,0,0}));
        assert(pack.texture(1,1,1,blocks,7).empty());
        assert(pack.texture(1,2,1,blocks,8).empty());
        blocks[0]=1;
        assert(pack.texture(1,1,1,blocks,8).empty());
        assert(pack.read(key,3).empty());
        assert(pack.read({RGBA,3,1,1,{}},4).empty());
    }
    bytes[40]^=1;
    save();
    assert(Pack(path.c_str(),checksum).read(key,4).empty());
    bytes[48+80]=47;
    save();
    assert(Pack(path.c_str(),checksum).empty());
    bytes[4]=2;
    save();
    assert(Pack(path.c_str(),checksum).empty());
    std::filesystem::remove(path);
}
