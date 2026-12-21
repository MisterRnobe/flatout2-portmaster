#include "register_queue.h"
#include "session_queue.h"
#include "effect_registers.h"
#include "material_registers.h"
#include "driver_palette.h"
#include "frame_submission.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>

using fo2guest::RegisterQueue;
namespace {
void* pointer(uint32_t address) {
    return address ? static_cast<uint8_t*>(fo2guest::session::guestBase)+address : nullptr;
}

struct RegisterStats {
    unsigned transforms=0,vector=0,stunt=0,rejected=0,verified=0,mismatch=0,groupChecked=0;
} registerStats;
struct MaterialRegisterStats {
    unsigned vertex=0,pixel=0,lighting=0,tint=0,declined=0,verified=0,mismatch=0,groupChecked=0;
} materialRegisterStats;
struct MaterialRegisterProbe {
    fo2guest::MaterialRegisters bank{};
    bool active=false;
    unsigned calls=0;
    bool matched=true;

    void observe(bool vertex,unsigned first,unsigned rows,const void* source) {
        const bool ps=bank.sendPixel && calls==0;
        ++calls;
        matched=matched && vertex!=ps && first==(ps ? 2u : 16u) && rows==(ps ? 1u : 7u) &&
            source==pointer(ps ? bank.pixelAddress : bank.vertexAddress) &&
            !std::memcmp(source,ps ? bank.pixel.data() : bank.vertex.data(),ps ? 16 : 112);
    }
};
thread_local MaterialRegisterProbe materialProbe;
struct RegisterProbe {
    bool active=false;
    unsigned calls=0;
    bool matched=false;
    fo2guest::EffectRegisters bank{};
};
thread_local RegisterProbe registerProbe;
}

void fo2guest::reportRegisters() {
    std::fprintf(stderr,"[FO2 REGISTERS] transforms=%u vector=%u rejected=%u verified=%u mismatch=%u stunt=%u groupChecked=%u\n",
                 registerStats.transforms,registerStats.vector,registerStats.rejected,
                 registerStats.verified,registerStats.mismatch,registerStats.stunt,registerStats.groupChecked);
    registerStats={};
    const auto& mr=materialRegisterStats;
    std::fprintf(stderr,"[FO2 MATERIAL REGISTERS] vs=%u ps=%u light=%u tint=%u declined=%u verified=%u mismatch=%u groupChecked=%u\n",
                 mr.vertex,mr.pixel,mr.lighting,mr.tint,mr.declined,mr.verified,mr.mismatch,mr.groupChecked);
    materialRegisterStats={};
}

void fo2render::submitFloatConstants(Fo2ConstantStage stage,uint32_t first,uint32_t rows,const void* data) {
    const bool vertex=stage==FO2_CONSTANT_VERTEX;
    const uint32_t limit=vertex ? 256u : 32u;
    if ((!vertex && stage!=FO2_CONSTANT_PIXEL) || !data || !rows || first>=limit || rows>limit-first ||
        !RegisterQueue::ready())
        throw std::runtime_error("Invalid float constant range or context");
    // Observe the lifted reference before queue filtering or arena copying.
    if (materialProbe.active) materialProbe.observe(vertex,first,rows,data);
    if (auto& probe=registerProbe; probe.active) {
        ++probe.calls;
        const auto& bank=probe.bank;
        probe.matched=vertex && first==bank.first && rows==bank.count &&
            data==pointer(bank.address) && !std::memcmp(data,bank.data.data(),rows*16);
    }
    if (!RegisterQueue::submit(vertex,first,rows,data))
        throw std::runtime_error("Float constant submission rejected");
}

uint32_t fo2SubmitMaterialRegisters(const fo2guest::MaterialRegisters& bank,fo2guest::RegisterCheck check) {
    const bool verify=check==fo2guest::RegisterCheck::Lifted;
    auto& stats=materialRegisterStats;
    if (!RegisterQueue::scene() ||
        materialProbe.active || registerProbe.active) {
        ++stats.declined;
        return 0;
    }
    if (verify) {
        materialProbe={bank,true};
    } else {
        // Only write changed groups. The pixel copy is visible to guest
        // readers even when the current program skips the pixel setter.
        if (bank.lighting) std::memcpy(pointer(bank.vertexAddress+16),bank.vertex.data()+4,48);
        if (bank.tint) {
            std::memcpy(pointer(bank.vertexAddress+80),bank.vertex.data()+20,32);
            std::memcpy(pointer(bank.pixelAddress),bank.pixel.data(),16);
        }
        // Preserve the original pixel-before-vertex update order.
        if (bank.sendPixel) RegisterQueue::submit(false,2,1,bank.pixel.data());
        RegisterQueue::submit(true,16,7,bank.vertex.data());
    }
    ++stats.vertex;
    stats.pixel+=bank.sendPixel;
    stats.lighting+=bank.lighting;
    stats.tint+=bank.tint;
    if (check==fo2guest::RegisterCheck::Group) ++stats.groupChecked;
    return verify ? 1 : 2;
}

extern "C" void fo2_verify_material_registers(uint32_t cx,uint32_t dx,uint32_t ax) {
    auto& p=materialProbe;
    if (p.matched && p.calls==1u+p.bank.sendPixel && !ax && !dx &&
        cx==(p.bank.sendPixel ? 0 : p.bank.cx) &&
        !std::memcmp(pointer(p.bank.pixelAddress),p.bank.pixel.data(),16))
        ++materialRegisterStats.verified;
    else ++materialRegisterStats.mismatch;
    p={};
}

bool fo2QueueDriverPalette(fo2guest::GroupContext context,const fo2guest::DriverPalette& palette) {
    if (!RegisterQueue::current(context) || palette.count<9 || palette.count>5+4*palette.maxBones || (palette.count-5)%4) return false;
    RegisterQueue::pose(palette.count);
    // Preserve readback and aliases shared with non-driver materials.
    return RegisterQueue::submit(true,32,palette.count,palette.rows.data());
}

uint32_t fo2SubmitRegisters(const fo2guest::EffectRegisters& bank,fo2guest::RegisterCheck check) {
    const bool verify=check==fo2guest::RegisterCheck::Lifted;
    auto& stats=registerStats;
    if (!RegisterQueue::scene() || registerProbe.active) {
        ++stats.rejected;
        return 0;
    }
    using Source=fo2guest::EffectRegisters::Source;
    if (verify) {
        registerProbe.active=true;
        registerProbe.bank=bank;
    } else {
        // The guest can still observe its scratch block after the call.
        if (bank.address && bank.source!=Source::Stunt) std::memcpy(pointer(bank.address),bank.data.data(),bank.count*16);
        RegisterQueue::submit(true,bank.first,bank.count,bank.data.data());
    }
    if (bank.source==Source::Stunt) ++stats.stunt;
    else if (bank.source==Source::Vector) ++stats.vector;
    else ++stats.transforms;
    if (check==fo2guest::RegisterCheck::Group) ++stats.groupChecked;
    return verify ? 1 : 2;
}

extern "C" void fo2_verify_effect_registers(uint32_t cx,uint32_t dx,uint32_t ax,uint32_t stack) {
    auto& probe=registerProbe;
    using Source=fo2guest::EffectRegisters::Source;
    const bool stackMatches=probe.bank.source==Source::Vector ||
        stack==probe.bank.address-(probe.bank.source==Source::Stunt ? 0x10u : 0u);
    if (probe.calls==1 && probe.matched && !ax && !cx && dx==probe.bank.dx &&
        stackMatches) ++registerStats.verified;
    else ++registerStats.mismatch;
    probe={};
}
