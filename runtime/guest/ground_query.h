#pragma once
#include "../scene/ground_probe.h"
#include <cstddef>
#include <algorithm>

namespace fo2guest {
// Read-only adapter for the collision tree used by 0056AD90 with mask 8.
// Offsets in branch nodes are bytes, vertex indices count 16-bit words.
struct GroundQuery {
    using Probe=fo2scene::GroundProbe;
    struct Index {
        Probe::Point scale,unit;
        int32_t minimum[3],maximum[3];
        uint32_t reserved,nodes,faces,vertices;
    };
    struct Node { uint32_t tag,data; };
    struct Packed { int16_t xyz[3]; uint16_t u,v; };
    struct Face { uint32_t index[3],material; bool uv; };
    static_assert(sizeof(Index)==64 && sizeof(Packed)==10 && sizeof(Node)==8);

    // Formats 0/1 store an absolute first point in the leaf header.
    // Formats 2..5 use it as the base of three relative word offsets.
    static unsigned stride(unsigned format,bool first) {
        constexpr unsigned lengths[]={9,8,5,4,5,3};
        if (format>=6) return 0;
        return first && format<2 ? 6 : lengths[format];
    }
    static Face decode(unsigned format,bool first,uint32_t header,uint64_t bits,uint8_t last) {
        Face f{};
        f.material=(header>>7)&63;
        f.uv=(bits&64)!=0;
        auto base=header>>13;
        if (format<2 && first) {
            f.index[0]=base;
            f.index[1]=(bits>>8)&0x7ffff;
            f.index[2]=bits>>27;
        } else {
            if (format==0 || format==2) {
                f.material=(bits>>8)&63;
                bits>>=8;
                if (format==0) bits|=uint64_t(last)<<56;
            }
            unsigned width=format<2 ? 19 : format==4 ? 11 : format==5 ? 5 : 8;
            bits>>=(width==19 || width==11) ? 7 : 8;
            for (unsigned i=0;i<3;++i) {
                unsigned n=width+(format==5 && i==2);
                f.index[i]=(format<2 ? 0 : base)+(bits&((1u<<n)-1));
                bits>>=n;
            }
        }
        return f;
    }

    Probe probe;
    unsigned formats=0,triangles=0;
    template<class Read>
    bool trace(Read read,uint32_t source,uint32_t world,uint32_t map,uint16_t control,uint16_t& result) {
        probe={};
        probe.rounding=Probe::Rounding((control>>10)&3);
        formats=triangles=0;
        Index index;
        if (!source || source>UINT32_MAX-15 || !world || !read(world,&index,sizeof index) ||
            !read(source+4,probe.origin.data(),12)) return false;
        probe.origin[1]+=.5f;
        int32_t lo[3],hi[3];
        result=0xffff;
        for (unsigned i=0;i<3;++i) {
            float end=probe.origin[i]-(i==1 ? 16.f : 0.f);
            double a=probe.round(end*index.scale[i]),b=probe.round(probe.origin[i]*index.scale[i]);
            if (!(a>=-2147483647. && b<=2147483646. && a<=b) || !std::isfinite(index.unit[i])) return false;
            lo[i]=int32_t(a)-1;
            hi[i]=int32_t(b)+1;
            if (lo[i]>index.maximum[i] || hi[i]<index.minimum[i]) return true;
        }
        uint32_t stack[32]={index.nodes};
        unsigned depth=1,visited=0;
        bool mapped=false;
        while (depth && triangles<512) {
            uint32_t address=stack[--depth];
            Node node;
            if (!address || ++visited>65536 || !read(address,&node,sizeof node)) return false;
            if (!(node.tag&32)) continue;
            unsigned axis=node.tag&3;
            if (axis!=3) {
                uint32_t offset=node.tag>>8;
                if (!offset || uint64_t(index.nodes)+offset+8>UINT32_MAX) return false;
                uint32_t child=index.nodes+offset;
                bool left=lo[axis]<=int16_t(node.data),right=hi[axis]>=int16_t(node.data>>16);
                if (depth+left+right>32) return false;
                if (right) stack[depth++]=child+8;
                if (left) stack[depth++]=child;
                continue;
            }
            unsigned count=std::min(node.data&127,512-triangles),format=(node.tag>>6)&7;
            uint64_t pos=uint64_t(index.faces)+(node.tag>>9);
            for (unsigned i=0;i<count;++i) {
                unsigned size=stride(format,i==0);
                uint64_t bits=0;
                uint8_t last=0;
                if (!size || !index.faces || pos+size>uint64_t(UINT32_MAX)+1 ||
                    !read(uint32_t(pos),&bits,std::min(size,8u)) ||
                    (size==9 && !read(uint32_t(pos+8),&last,1))) return false;
                pos+=size;
                ++triangles;
                formats|=1u<<format;
                auto face=decode(format,i==0,node.data,bits,last);
                if (!face.uv) {
                    uint32_t table,mask;
                    if (!read(0x8da758,&table,4) || !table || table>UINT32_MAX-0x6ac ||
                        !read(table+0x1b4+20*face.material+12,&mask,4)) return false;
                    if (!(mask&8)) continue;
                }
                Probe::Vertex triangle[3];
                for (unsigned j=0;j<3;++j) {
                    uint64_t vertex=uint64_t(index.vertices)+face.index[j]*2;
                    Packed p{};
                    if (!index.vertices || vertex>UINT32_MAX ||
                        !read(uint32_t(vertex),&p,face.uv ? sizeof p : 6)) return false;
                    for (unsigned k=0;k<3;++k) triangle[j].position[k]=p.xyz[k]*index.unit[k];
                    triangle[j].u=p.u;
                    triangle[j].v=p.v;
                }
                if (probe.intersect(triangle[0],triangle[1],triangle[2])) mapped=face.uv;
            }
        }
        if (!probe.hit) return true;
        struct Map { uint32_t width,height,pitch,reserved[3],pixels; } m;
        if (!mapped || !map || !read(map,&m,sizeof m) || !m.pixels || m.pitch<m.width) return false;
        return probe.sample(m.width,m.height,[&](uint32_t x,uint32_t y,uint8_t& byte) {
            uint64_t addr=uint64_t(m.pixels)+uint64_t(y)*m.pitch+x;
            return addr<=UINT32_MAX && read(uint32_t(addr),&byte,1);
        },result);
    }
};
}
