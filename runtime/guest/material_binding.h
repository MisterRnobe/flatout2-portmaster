#pragma once
#include "../scene/material_instance.h"
#include "effect_field.h"
#include "graphics_abi.h"

namespace fo2guest {
// Only the guest adapter knows the wrapper and assignment ABI. The values
// come from the game texture arguments and the native sampler description.
template<class Read>
EffectField materialBinding(const fo2scene::MaterialInstance& instance,uint32_t device,
                            uint32_t entry,uint32_t selector,Read read) {
    using namespace gfx;
    using Filter=fo2scene::MaterialPass::Filter;
    if (!device || !entry || entry>UINT32_MAX-31 || uint16_t(selector)!=0xffff) return {};
    uint32_t record[8];
    if (!read(entry,record,sizeof record)) return {};
    const uint32_t code=record[2],slot=record[5]&0xffff;
    if (slot>=instance.pass.slots.size()) return {};
    if (code==0x09000000 && record[4]==0x02810001) {
        uint32_t texture,binding;
        if (!instance.texture(slot,texture)) return {};
        // Preserve the lifted setter's scratch register on return.
        std::memcpy(&binding,reinterpret_cast<const uint8_t*>(record)+0x1a,4);
        if (!binding) return {};
        return {65,{device,slot,texture},binding};
    }
    if ((code>>24)!=3 || record[4]!=0x01810001) return {};
    const auto& sampler=instance.pass.slots[slot];
    const uint32_t key=code&0xffffff;
    if (key>=D3DSAMP_ADDRESSU && key<=D3DSAMP_ADDRESSW && (sampler.clampAxes & (1u<<(key-1))))
        return {69,{device,slot,key,D3DTADDRESS_CLAMP}};
    const auto filter=key==D3DSAMP_MINFILTER ? sampler.minification :
                      key==D3DSAMP_MAGFILTER ? sampler.magnification : Filter::Inherit;
    if (filter!=Filter::Inherit)
        return {69,{device,slot,key,filter==Filter::Linear ? D3DTEXF_LINEAR : D3DTEXF_POINT}};
    return {};
}

// The guest pass owns a fixed array for its lifetime. Link static
// sampler commands and texture slots once, without retaining any resource
// handles. Expressions, shader selection and register ranges stay dynamic.
struct LinkedMaterial {
    fo2scene::MaterialEffect effect;
    struct Command {
        uint32_t method=0,slot=0,key=0,value=0;
    };
    // Four slots with texture, U/V/W and min/mag, five rows and two stages.
    std::array<Command,31> commands{};
    uint32_t pass=0,first=0,end=0;

    template<class Read>
    bool prepare(const fo2scene::MaterialInstance& instance,uint32_t device,uint32_t id,
                 uint32_t begin,uint32_t limit,Read read) {
        if (!id || !begin || limit<=begin || (limit-begin)%32 ||
            (limit-begin)/32>commands.size()) return false;
        if (id==pass && first==begin && end==limit) return true;
        for (auto a=begin;a<limit;a+=32) {
            const auto field=materialBinding(instance,device,a,0xffff,read);
            auto& cmd=commands[(a-begin)/32];
            if (field.method==69) cmd={69,field.args[1],field.args[2],field.args[3]};
            else if (field.method==65) cmd={65,field.args[1]};
            else cmd={};
        }
        pass=id;
        first=begin;
        end=limit;
        return true;
    }

    template<class Read>
    EffectField resolve(const fo2scene::MaterialInstance& instance,uint32_t device,
                        uint32_t entry,uint32_t selector,Read read) const {
        if (uint16_t(selector)!=0xffff || !device || entry<first || entry>=end ||
            (entry-first)%32) return {};
        const auto& cmd=commands[(entry-first)/32];
        if (cmd.method==69) return {69,{device,cmd.slot,cmd.key,cmd.value}};
        uint32_t texture,binding;
        if (cmd.method==65 && instance.texture(cmd.slot,texture) &&
            read(entry+26,&binding,4) && binding)
            return {65,{device,cmd.slot,texture},binding};
        return {};
    }
};

// B0852D, after conditional register preparation and revision setup.
// A clean stage with exactly one entry has no parameter tail to evaluate.
// An invalid or dirty stage must leave the native object untouched.
template<class Read>
EffectField materialStage(fo2scene::MaterialEffect& material,uint32_t effect,uint32_t pass,Read read) {
    auto get=[&](uint32_t base,uint32_t offset,auto& out) {
        return base && offset<=UINT32_MAX-base && sizeof out-1<=UINT32_MAX-base-offset &&
               read(base+offset,&out,sizeof out);
    };
    uint32_t flags,device,status,entry,stamp,revision,threshold,binding,program;
    uint16_t count,firstParameter;
    if (!get(pass,12,flags) || !(flags&2) || (flags&8) ||
        !get(pass,0x3e,count) || count!=1 ||
        !get(pass,0x56,firstParameter) || firstParameter!=1 ||
        !get(effect,0x28,status) || status || !get(effect,8,device) || !device ||
        !get(pass,8,entry) || !get(entry,4,stamp) || !get(stamp,0,revision) ||
        !get(effect,0x34,threshold) || revision>threshold ||
        !get(entry,0x1a,binding) || !get(binding,4,program)) return {};
    const bool vertex=(flags&4)!=0;
    const auto& stage=material.link(vertex,program);
    return {vertex ? 92u : 107u,{device,stage.program},binding};
}

}
