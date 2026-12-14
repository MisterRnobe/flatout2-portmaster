#pragma once
#include "dxt_decode.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace fo2guest::blocks {
using Pixel=std::array<uint8_t,4>;
constexpr uint32_t bc1=0x31545844u,bc3=0x35545844u;

inline unsigned distance(const Pixel& a,const Pixel& b) {
    const int r=a[0]-b[0],g=a[1]-b[1],bDiff=a[2]-b[2];
    return r*r+g*g+bDiff*bDiff;
}
inline uint16_t rgb565(const Pixel& p) {
    return uint16_t(((p[0]*31+127)/255<<11) | ((p[1]*63+127)/255<<5) | ((p[2]*31+127)/255));
}
inline Pixel expand(uint16_t v) {
    const unsigned r=v>>11,g=(v>>5)&63,b=v&31;
    return {uint8_t(r*8+r/4),uint8_t(g*4+g/16),uint8_t(b*8+b/4),255};
}

// Select a long color axis using two farthest-point searches. Quantize the
// endpoints before assigning indices so the palette matches the decoder.
inline void encode(const Pixel* pixels,bool alpha,uint8_t* out) {
    if (alpha) {
        uint8_t lo=255,hi=0;
        for (int i=0;i<16;++i) {
            lo=std::min(lo,pixels[i][3]);
            hi=std::max(hi,pixels[i][3]);
        }
        out[0]=hi; out[1]=lo;
        uint64_t bits=0;
        if (hi!=lo) for (int i=0;i<16;++i) {
            const unsigned step=((hi-pixels[i][3])*7+(hi-lo)/2)/(hi-lo);
            const unsigned index=step==0 ? 0 : step==7 ? 1 : step+1;
            bits|=uint64_t(index)<<(3*i);
        }
        for (int i=0;i<6;++i) out[i+2]=uint8_t(bits>>(8*i));
        out+=8;
    }
    auto farthest=[&](Pixel a) {
        unsigned best=0,index=0;
        for (unsigned i=0;i<16;++i) {
            const auto d=distance(a,pixels[i]);
            if (d>best) { best=d; index=i; }
        }
        return pixels[index];
    };
    const auto a=farthest(pixels[0]);
    uint16_t high=rgb565(a),low=rgb565(farthest(a));
    if (high<low) std::swap(high,low);
    std::memcpy(out,&high,2);
    std::memcpy(out+2,&low,2);
    uint32_t bits=0;
    if (high!=low) {
        Pixel palette[4]={expand(high),expand(low),{},{}};
        for (int c=0;c<3;++c) {
            palette[2][c]=(2*palette[0][c]+palette[1][c])/3;
            palette[3][c]=(palette[0][c]+2*palette[1][c])/3;
        }
        for (unsigned i=0;i<16;++i) {
            unsigned best=UINT32_MAX,index=0;
            for (unsigned k=0;k<4;++k) {
                const auto d=distance(pixels[i],palette[k]);
                if (d<best) { best=d; index=k; }
            }
            bits|=index<<(2*i);
        }
    }
    std::memcpy(out+4,&bits,4);
}

// Square 1x to 4x downsampling. Normalize each truncated triangle at
// the image boundary. Input texels and destination texels have half centers.
struct Kernel {
    unsigned first=0,count=0;
    std::array<float,8> weights{};
};
inline Kernel triangle(unsigned i,unsigned src,unsigned dst) {
    Kernel k;
    const double scale=double(src)/dst,center=(i+0.5)*scale-0.5;
    k.first=unsigned(std::max(0.,std::floor(center-scale)+1));
    k.count=std::min(src,unsigned(std::ceil(center+scale)))-k.first;
    double sum=0;
    for (unsigned j=0;j<k.count;++j) {
        k.weights[j]=float(scale-std::abs(double(k.first+j)-center));
        sum+=k.weights[j];
    }
    for (unsigned j=0;j<k.count;++j) k.weights[j]/=float(sum);
    return k;
}

// The compressed source consists of tightly packed BC3 blocks. The game
// passes a nominal width*4 pitch for both BC3 and uncompressed BGRX.
// Decode four rows at a time instead of expanding an entire 8K image.
inline bool convert(const uint8_t* data,size_t bytes,unsigned width,unsigned size,
                    bool compressed,uint32_t format,std::vector<uint8_t>& out) {
    if (!data || !size || size%4 || width%4 || width>8192 || width<size || width>4ull*size ||
        (format!=bc1 && format!=bc3) || (!compressed && size!=width) ||
        bytes<size_t(width)*width*(compressed ? 1 : 4)) return false;
    const bool alpha=format==bc3;
    out.resize(size_t(size)*size/(alpha ? 1 : 2));
    std::vector<Kernel> kernels;
    using Color=std::array<float,4>;
    std::vector<Color> ring;
    if (compressed) {
        for (unsigned i=0;i<size;++i) kernels.push_back(triangle(i,width,size));
        ring.resize(size*8);
    }
    unsigned next=0;
    std::vector<uint8_t> stripe;
    std::vector<Pixel> rows(size*4);
    auto* dest=out.data();
    for (unsigned y=0;y<size;++y) {
        Pixel* row=rows.data()+(y%4)*size;
        if (!compressed) {
            const auto* src=data+y*size*4;
            for (unsigned x=0;x<size;++x)
                row[x]={src[4*x+2],src[4*x+1],src[4*x],255};
        } else {
            const auto& ky=kernels[y];
            for (;next<ky.first+ky.count;++next) {
                if (!(next%4)) stripe=decodeDXT(5,width,4,data+size_t(next)*width,4*width);
                const auto* src=stripe.data()+(next%4)*width*4;
                auto* filtered=ring.data()+(next%8)*size;
                for (unsigned x=0;x<size;++x) {
                    const auto& k=kernels[x];
                    Color color{};
                    for (unsigned j=0;j<k.count;++j)
                        for (unsigned c=0;c<4;++c)
                            color[c]+=src[(k.first+j)*4+c]*k.weights[j];
                    filtered[x]=color;
                }
            }
            for (unsigned x=0;x<size;++x) {
                Color color{};
                for (unsigned j=0;j<ky.count;++j)
                    for (unsigned c=0;c<4;++c)
                        color[c]+=ring[((ky.first+j)%8)*size+x][c]*ky.weights[j];
                for (unsigned c=0;c<4;++c) row[x][c]=uint8_t(std::min(255.f,color[c]+0.5f));
            }
        }
        if (y%4==3) for (unsigned x=0;x<size;x+=4) {
            Pixel block[16];
            for (unsigned j=0;j<4;++j) std::copy_n(rows.data()+j*size+x,4,block+j*4);
            encode(block,alpha,dest);
            dest+=alpha ? 16 : 8;
        }
    }
    return true;
}
}
