#pragma once
#include "frame.h"
#include "../render/trace_scene.h"
#include <cstring>

namespace fo2scene {
// A portable indexed triangle list for the diagnostic raster and ray passes.
// Only buffers with float3 at offset zero and local 16-bit indices qualify.
struct Mesh {
    uint32_t vertices, triangles, stride, base, minimum, start;
    uint32_t vb, ib, instance;
    Matrix world;
    std::vector<uint8_t> updatedVertices{},updatedIndices{};
    bool strip=false;
    uint32_t uvOffset=0; // byte offset of float2 UV0, zero if absent
};
inline bool appendTriangles(fo2render::TraceScene& out,const Mesh& m,const Matrix& camera,
                            const std::vector<uint8_t>& vb,const std::vector<uint8_t>& ib) {
    using namespace fo2render;
    const uint64_t firstVertex=m.vb?uint64_t(m.base)+m.minimum:0;
    const uint64_t count=m.strip?uint64_t(m.triangles)+2:3ull*m.triangles;
    if (!m.vertices || !m.triangles || m.stride<12 || m.stride>256 ||
        m.instance>=traceSceneMaxDraws || m.vertices>traceSceneMaxVertices ||
        m.triangles>traceSceneMaxTriangles || out.positions.size()+m.vertices>traceSceneMaxVertices ||
        out.meshIds.size()+m.triangles>traceSceneMaxTriangles ||
        (firstVertex+m.vertices)*m.stride>vb.size() ||
        (uint64_t(m.start)+count)*2>ib.size()) return false;
    auto first=out.positions.size(), old=out.indices.size();
    for (uint32_t i=0;i<3*m.triangles;++i) {
        uint32_t src=i;
        if (m.strip) {
            uint32_t triangle=i/3, corner=i%3;
            if ((triangle&1) && corner<2) corner=1-corner;
            src=triangle+corner;
        }
        uint16_t index;
        std::memcpy(&index,ib.data()+2ull*(uint64_t(m.start)+src),2);
        if (index<m.minimum || index-m.minimum>=m.vertices) {
            out.indices.resize(old);
            return false;
        }
        out.indices.push_back(uint32_t(first)+index-m.minimum);
    }
    for (uint32_t i=0;i<m.vertices;++i) {
        float p[3],delta[3];
        std::memcpy(p,vb.data()+(firstVertex+i)*m.stride,12);
        for (int k=0;k<3;++k)
            delta[k]=m.world[12+k]-camera[12+k]+p[0]*m.world[k]+p[1]*m.world[4+k]+p[2]*m.world[8+k];
        std::array<float,3> v{};
        for (int k=0;k<3;++k) {
            for (int j=0;j<3;++j) v[k]+=camera[4*k+j]*delta[j];
            if (!std::isfinite(v[k]) || std::abs(v[k])>1e6f) {
                out.positions.resize(first);
                out.indices.resize(old);
                return false;
            }
        }
        v[2]=-v[2]; // TraceScene uses right-handed view space, looking down -Z.
        out.positions.push_back(v);
    }
    // Strips use repeated vertices to connect independent runs. Neither
    // rasterization nor an acceleration structure needs zero-area triangles.
    size_t dst=old;
    for (size_t src=old;src<out.indices.size();src+=3) {
        const auto& a=out.positions[out.indices[src]];
        const auto& b=out.positions[out.indices[src+1]];
        const auto& c=out.positions[out.indices[src+2]];
        if (a==b || b==c || a==c) continue;
        for (unsigned j=0;j<3;++j) out.indices[dst++]=out.indices[src+j];
    }
    out.indices.resize(dst);
    if (dst==old) {
        out.positions.resize(first);
        return false;
    }
    out.meshIds.insert(out.meshIds.end(),(dst-old)/3,m.instance);
    return true;
}
}
