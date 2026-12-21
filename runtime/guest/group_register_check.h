#pragma once
#include "effect_registers.h"
#include "material_registers.h"

namespace fo2guest {
// Native groups have no lifted stack frame or return registers. Reconstruct
// their expected rows from the pre-write globals, independently of prepare().
template<class Read>
bool checkGroupRows(const EffectRegisters& bank,Read read) {
    if (bank.source==EffectRegisters::Source::Vector) {
        float v[4];
        return bank.first==22 && bank.count==1 && bank.address==0x8e58d0 &&
               read(0x8e5710,v,16) && !std::memcmp(v,bank.data.data(),16);
    }
    if (bank.source!=EffectRegisters::Source::Transforms || bank.address ||
        bank.first || bank.count!=10) return false;
    float w[4][4],v[4][4],p[4][4],rows[10][4]{};
    if (!read(0x8e5e80,w,64) || !read(0x8e5f00,v,64) || !read(0x8e5f40,p,64) ||
        !read(0x8e5ef0,rows[8],12) || !read(0x8e5ee0,rows[9],12)) return false;
    for (unsigned i=0;i<4;++i) {
        float a[4]={0,0,0,float(i==3)};
        for (unsigned j=0;j<3;++j) {
            a[j]=float(double(w[i][0])*v[0][j]+double(w[i][1])*v[1][j]+double(w[i][2])*v[2][j]);
            if (i==3) a[j]+=v[3][j];
        }
        for (unsigned j=0;j<4;++j) {
            rows[j][i]=float(double(a[0])*p[0][j]+double(a[1])*p[1][j]+
                             double(a[2])*p[2][j]+double(a[3])*p[3][j]);
            rows[j+4][i]=w[i][j];
        }
    }
    return !std::memcmp(rows,bank.data.data(),sizeof rows);
}

template<class Read>
bool checkGroupLighting(const MaterialRegisters& bank,uint32_t key,Read read) {
    uint32_t previous,force,enabled;
    float vs[7][4],ps[4],unit;
    if (!read(0x8e5dfc,&previous,4) || !read(0x8e5df8,&force,4) ||
        !read(0x8e5df0,&enabled,4) || !read(0x67db7c,&unit,4) ||
        !read(0x8e5870,vs,sizeof vs) || !read(0x8e5d90,ps,16)) return false;
    const bool light=force || ((previous^key)&0xff0000);
    const bool tint=force || ((previous^key)&0xff000000);
    if (bank.lighting!=light || bank.tint!=tint || bank.sendPixel!=(tint && enabled)) return false;
    if (light) {
        const double scale=double(unit)*((key>>16)&255);
        for (unsigned i=0;i<3;++i) {
            float src[4],bias;
            if (!read(0x8e5730+16*i,src,16) || !read(0x8e56f0+4*i,&bias,4)) return false;
            for (unsigned j=0;j<4;++j) vs[1+i][j]=float(scale*src[j]);
            vs[1+i][3]=float((i ? double(vs[1+i][3]) : scale*src[3])+bias);
        }
    }
    if (tint) {
        const float scale=unit*(key>>24);
        if (!read(0x8e5700,vs+5,32)) return false;
        for (unsigned i=5;i<7;++i) for (float& c:vs[i]) c*=scale;
        std::memcpy(ps,vs[5],16);
    }
    return !std::memcmp(vs,bank.vertex.data(),sizeof vs) && !std::memcmp(ps,bank.pixel.data(),16);
}
}
