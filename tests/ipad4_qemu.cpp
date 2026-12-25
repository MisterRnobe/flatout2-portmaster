// Freestanding ARMv7 test on QEMU virt. RAM begins at 0x40000000.
#include "kernels.h"
#include "ipad4_qemu_boot.h"
// Fingerprint the scalar output outside timed regions for cross-build checks.
static unsigned fingerprint=2166136261u;
static void record(const void* data,unsigned bytes) {
    auto p=static_cast<const unsigned char*>(data);
    for (unsigned i=0;i<bytes;++i) fingerprint=(fingerprint^p[i])*16777619u;
}
constexpr unsigned count=771;
static Bounds boxes[count];
alignas(16) static unsigned char results[2][(count+15)&~15];
static Matrix camera={1,0,0,0,0,1,0,0,0,0,1,0,1,2,3,1};
static Matrix projection={1,0,0,0,0,1.5f,0,0,0,0,1,1,0,0,-1,0};

template<bool neon> __attribute__((noinline)) unsigned run() {
    const unsigned start=ticks();
    for (unsigned i=0;i<count;++i)
        results[neon][i]=neon ? visibleBox4(boxes[i],camera,projection)
                              : visibleBoxScalar(boxes[i],camera,projection);
    return ticks()-start;
}

struct Vertex {
    float attributes[6];
    uint8_t influences[4];
    float uv[2];
};
static_assert(sizeof(Vertex)==36 && sizeof(PosedVertex)==32);
static Vertex vertices[count];
static PosedVertex output[2][count];
static Matrix bones[16];

template<bool neon> __attribute__((noinline)) unsigned skin() {
    unsigned start=ticks();
    for (unsigned i=0;i<count;++i) {
        auto src=reinterpret_cast<const uint8_t*>(&vertices[i]);
        if (!(neon ? skinDriverNeon(src,output[1][i],bones,16)
                   : skinDriverScalar(src,output[0][i],bones,16))) return 0;
    }
    return ticks()-start;
}

static bool drivers(unsigned seed) {
    for (unsigned i=0;i<16;++i) {
        auto* b=bones[i].data();
        b[0]=b[5]=b[10]=b[15]=1;
        b[1]=float(i)/64;
        b[6]=-float(i)/64;
        b[12]=float(i+1)/8;
        b[14]=-float(i)/4;
    }
    for (unsigned i=0;i<count;++i) {
        auto& v=vertices[i];
        for (auto& f:v.attributes) {
            seed=1664525u*seed+1013904223u;
            f=float(int(seed>>16)-32768)/8192;
        }
        v.uv[0]=float(i)/1024;
        v.uv[1]=1-v.uv[0];
        v.influences[0]=i%16;
        v.influences[1]=i%256;
        v.influences[2]=(i+3)%16;
        v.influences[3]=255-i%256;
    }
    asm volatile("" : "+m"(bones), "+m"(vertices) :: "memory");
    unsigned scalar=skin<false>(), neon=skin<true>(), errors=0;
    for (unsigned i=0;i<count;++i) {
        auto a=reinterpret_cast<const uint8_t*>(&output[0][i]);
        auto b=reinterpret_cast<const uint8_t*>(&output[1][i]);
        for (unsigned j=0;j<sizeof(PosedVertex);++j) errors+=a[j]!=b[j];
    }
    record(output[0],sizeof output[0]);
    host(4,"skin="); print(count);
    host(4," scalar_ticks="); print(scalar);
    host(4," neon_ticks="); print(neon);
    host(4," mismatches="); print(errors); host(4,"\n");
    return scalar && neon && !errors;
}

extern "C" void bench() {
    unsigned seed=403;
    unsigned t=ticks();
    asm volatile(".rept 16000; nop; .endr" ::: "memory");
    unsigned calibration=ticks()-t;
    host(4,"ticks_16000_nop="); print(calibration); host(4,"\n");
    bool valid=calibration>0;
    for (unsigned scene=0;scene<4;++scene) {
        for (auto& b:boxes) for (unsigned j=0;j<3;++j) {
            seed=1664525u*seed+1013904223u;
            b.lo[j]=float(int(seed>>24)-128);
            if (j==2 && scene) b.lo[j]+=scene==1 ? 160 : scene==2 ? -160 : 400;
            b.hi[j]=b.lo[j]+8;
        }
        asm volatile("" : "+m"(camera), "+m"(projection) :: "memory");
        unsigned scalar=run<false>(), neon=run<true>();
        unsigned visible=0,errors=0;
        for (unsigned i=0;i<count;++i) {
            errors+=results[0][i]!=results[1][i];
            visible+=results[0][i];
        }
        valid &= !errors && scalar && neon && (scene<2 ? visible && visible<count : visible==(scene==2 ? 0u : count));
        record(results[0],count);
        host(4,"visible="); print(visible);
        host(4," scalar_ticks="); print(scalar);
        host(4," neon_ticks="); print(neon);
        host(4," mismatches="); print(errors); host(4,"\n");
    }
    valid &= drivers(seed);
    host(4,"output="); print(fingerprint); host(4,"\n");
    host(4,valid ? "PASS\n" : "FAIL\n");
    host(0x18,reinterpret_cast<void*>(0x20026));
}
