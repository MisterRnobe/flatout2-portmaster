#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

namespace fo2content {
using Digest=std::array<uint8_t,32>;
using Bytes=std::vector<uint8_t>;
using Key=std::tuple<uint32_t,uint32_t,uint32_t,uint32_t,Digest>;
enum Type : uint32_t { Material=1, RGBA=2, Vertices=3, Indices=4, Mesh=5, ModelFile=6, ModelMaterials=7, ModelObjects=8, ModelPath=9, NativeTables=10, TexturePath=11, BlockPath=12, TrackGeometry=13, Astc4x4=14, FontAtlas=15, HotDDS=16, TrackSpatial=17 };

// FAC1 is little-endian. Keep the directory resident and read only requested
// payloads. Atomic replacement leaves readers on the same open file.
class Pack {
    struct Entry { Digest checksum; uint64_t offset; uint32_t size; };
    std::map<Key,Entry> entries;
    std::map<std::tuple<bool,size_t,Digest>,Key> streams;
    std::ifstream file;
    std::mutex lock;
    struct Archive {
        std::string path;
        std::ifstream file;
        dev_t device{};
        ino_t inode{};
    };
    // Retain a bounded set of BFS streams for named textures. A replaced
    // archive must not keep serving blocks from the previous inode.
    std::array<Archive,4> archives;
    size_t nextArchive=0;
    std::mutex archiveLock;
    using Hash=Digest(*)(const void*,size_t);
    Hash hash;
    template<class T> static T get(const uint8_t* src) {
        T out;
        std::memcpy(&out,src,sizeof out);
        return out;
    }
public:
    Pack(const char* path,Hash digest):hash(digest) {
        if (!path || !*path) return;
        file.open(path,std::ios::binary|std::ios::ate);
        const auto size=file.tellg();
        uint8_t header[40];
        if (size<40 || !file.seekg(0).read(reinterpret_cast<char*>(header),40) ||
            std::memcmp(header,"FAC1",4)) return;
        const auto count=get<uint32_t>(header+4);
        if (!count || count>100000 || uint64_t(size)<40+92ull*count) return;
        const uint64_t end=uint64_t(size)-92ull*count;
        Bytes directory(92*count);
        if (!file.seekg(end).read(reinterpret_cast<char*>(directory.data()),directory.size()) ||
            hash(directory.data(),directory.size())!=get<Digest>(header+8)) return;
        decltype(entries) parsed;
        for (size_t i=0;i<directory.size();i+=92) {
            auto p=directory.data()+i;
            Key key{get<uint32_t>(p),get<uint32_t>(p+4),get<uint32_t>(p+8),
                    get<uint32_t>(p+12),get<Digest>(p+16)};
            Entry e{get<Digest>(p+48),get<uint64_t>(p+80),get<uint32_t>(p+88)};
            if (!e.size || e.offset<40 || e.offset>end || e.size>end-e.offset ||
                !parsed.emplace(key,e).second) return;
        }
        entries.swap(parsed);
        for (const auto& [key,entry]:entries) {
            const auto& [type,stride,layout,n,id]=key;
            if ((type==Vertices || type==Indices) && entry.checksum==id &&
                uint64_t(stride)*n==entry.size)
                streams.emplace(std::make_tuple(type==Indices,entry.size,id),key);
        }
    }
    bool hasModelFile(uint32_t raw,uint32_t packed) const {
        if (!raw || !packed || raw>(32u<<20) || packed>(32u<<20)) return false;
        auto it=entries.lower_bound({ModelFile,raw,packed,0,{}});
        return it!=entries.end() && std::get<0>(it->first)==ModelFile &&
               std::get<1>(it->first)==raw && std::get<2>(it->first)==packed;
    }
    bool empty() const { return entries.empty(); }
    bool readArchive(const std::string& path,uint32_t offset,Bytes& bytes) {
        std::lock_guard<std::mutex> guard(archiveLock);
        struct stat info{};
        if (::stat(path.c_str(),&info)!=0 || !S_ISREG(info.st_mode)) return false;
        Archive* found=nullptr;
        for (auto& entry:archives)
            if (entry.path==path) { found=&entry;break; }
        if (!found) found=&archives[nextArchive++%archives.size()];
        if (found->path!=path || found->device!=info.st_dev || found->inode!=info.st_ino ||
            !found->file.is_open()) {
            found->file=std::ifstream(path,std::ios::binary);
            if (!found->file) return false;
            found->path=path;
            found->device=info.st_dev;
            found->inode=info.st_ino;
        }
        found->file.clear();
        return bool(found->file.seekg(offset).read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
    }
    Digest fingerprint(const void* data,size_t size) const { return hash(data,size); }
    // A full stream is stored verbatim. Its source ID and payload digest
    // must agree before the existing upload can stand in for a file read.
    const Key* identify(bool index,const void* bytes,size_t size) const {
        if (!bytes || !size || size>(32u<<20)) return nullptr;
        auto it=streams.lower_bound({index,size,{}});
        if (it==streams.end() || std::get<0>(it->first)!=index || std::get<1>(it->first)!=size) return nullptr;
        it=streams.find({index,size,hash(bytes,size)});
        return it==streams.end() ? nullptr : &it->second;
    }
    bool hasStream(const Key& key) const {
        auto it=entries.find(key);
        return it!=entries.end() && it->second.checksum==std::get<4>(key) &&
            it->second.size==uint64_t(std::get<1>(key))*std::get<3>(key);
    }
    std::vector<Digest> modelSources() const {
        std::vector<Digest> sources;
        for (auto it=entries.lower_bound({Mesh,0,0,0,{}});it!=entries.end();++it) {
            const auto& [kind,a,b,c,source]=it->first;
            if (kind!=Mesh || a || b || c) break;
            sources.push_back(source);
        }
        return sources;
    }
    // Dimension lookup avoids hashing large uploads outside the cooked profile.
    Bytes texture(uint32_t mode,uint32_t width,uint32_t height,const void* blocks,size_t size) {
        if (empty() || !blocks || (mode!=1 && mode!=3 && mode!=5) ||
            !width || !height || width>2048 || height>2048) return {};
        const auto n=((width+3)/4)*((height+3)/4)*(mode==1 ? 8u : 16u);
        if (size<n) return {};
        auto it=entries.lower_bound({RGBA,mode,width,height,{}});
        if (it==entries.end()) return {};
        const auto& [kind,m,w,h,id]=it->first;
        if (kind!=RGBA || m!=mode || w!=width || h!=height) return {};
        const size_t expected=size_t(width)*height*4;
        auto pixels=read({RGBA,mode,width,height,hash(blocks,n)},expected);
        if (pixels.size()!=expected) return {};
        return pixels;
    }
    Bytes read(const Key& key,size_t limit) {
        auto it=entries.find(key);
        if (it==entries.end() || it->second.size>limit) return {};
        const auto& e=it->second;
        if (std::get<0>(key)==HotDDS && e.checksum!=std::get<4>(key)) return {};
        Bytes data(e.size);
        {
            std::lock_guard<std::mutex> guard(lock);
            file.clear();
            if (!file.seekg(e.offset).read(reinterpret_cast<char*>(data.data()),e.size)) return {};
        }
        if (hash(data.data(),data.size())!=e.checksum) return {};
        return data;
    }
};
}
