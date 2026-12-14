#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace fo2guest {
// D3DX9_30 assignment at B08933. Only resolved values can bypass the
// evaluator. A dirty expression may write back to the pass or parameters.
struct EffectField {
    uint32_t method=0;
    std::array<uint32_t,4> args{};
    uint32_t binding=0;
    uint32_t passAddress=0,passFlags=0;

    uint32_t nestedPass=0;

    template<class Read>
    static EffectField program(uint32_t device,uint32_t binding,bool vertex,Read read) {
        uint32_t value;
        if (!device || !binding || binding>UINT32_MAX-7 || !read(binding+4,&value,4)) return {};
        return {vertex ? 92u : 107u,{device,value},binding};
    }

    uint64_t registers(uint32_t descriptor) const {
        // Successful setters leave different scratch registers in the lift.
        if (method==65) return (uint64_t(args[1])<<32)|descriptor;
        if (method==92 || method==107) return (uint64_t(binding)<<32)|descriptor;
        return (uint64_t(descriptor)<<32)|args[0];
    }

    template<class Read,class Valid>
    static EffectField decode(uint32_t effect,uint32_t pass,uint32_t entry,uint32_t selector,
                              Read read,Valid valid) {
        if (uint16_t(selector)!=0xffff || !entry || !effect || !pass) return {};
        auto get=[&](uint32_t base,uint32_t offset,auto& out) {
            return base && base<=UINT32_MAX-offset && read(base+offset,&out,sizeof out);
        };
        uint32_t rec[8],device,status,state;
        if (!get(entry,0,rec) || !get(effect,8,device) || !device ||
            !get(effect,0x28,status) || status || !get(effect,0x58,state) || state!=4) return {};
        const auto flags=rec[4],code=rec[2],type=code>>24,key=code&0xffffff;
        uint32_t slot=rec[5]&0xffff;
        bool dirty=false;
        if (!(flags&0x80000)) {
            uint32_t revision,version;
            if (!get(effect,0x34,revision)) return {};
            if (rec[1]) {
                if (!get(rec[1],0,version)) return {};
                dirty=version>revision;
            } else {
                uint16_t n;
                uint32_t deps,owner,stamp;
                if (!get(rec[3],0x4a,n) || n>32 || (n && !get(rec[3],0x30,deps))) return {};
                for (unsigned i=0;i<n && !dirty;++i) {
                    if (!get(deps,24*i+4,owner) || !get(owner,8,stamp) ||
                        !get(stamp,0,version)) return {};
                    dirty=version>revision;
                }
            }
        }
        // B08A3A dispatches a resolved binding even when its revision
        // changed. A wildcard instead walks the technique's dependent passes.
        if (dirty && (type<9 || type>11 || slot==0xffff)) return {};
        uint32_t value;
        if (code==0x0e000000) {
            // B093DE: only reuse the active pass. Changing the index also
            // retires the previous pass and changes the effect's stage links.
            uint16_t base,index;
            uint32_t table,active;
            std::memcpy(&active,reinterpret_cast<const uint8_t*>(rec)+0x1a,4);
            if (!get(rec[0],0,base) || !base || !get(rec[0],2,index) ||
                active!=uint32_t(base)+index-1 || !get(effect,0x48,table) || !table ||
                table>UINT32_MAX-active*0x6c-0x6b) return {};
            const uint32_t target=table+active*0x6c;
            if (target==pass || !valid(target,0x6c)) return {};
            EffectField nested{};
            nested.args[0]=device;
            nested.nestedPass=target;
            return nested;
        }
        if (type==1 || type==3) {
            if (!get(rec[0],0,value)) return {};
            if (type==1 && key<256) return {57,{device,key,value}};
            if (type==3 && slot<16 && key<16) return {69,{device,slot,key,value}};
        } else if (type>=9 && type<=11) {
            uint32_t binding;
            std::memcpy(&binding,reinterpret_cast<const uint8_t*>(rec)+0x1a,4);
            if (type==9 && slot<16 && get(binding,4,value)) return {65,{device,slot,value},binding};
            if (type!=9) {
                auto program=EffectField::program(device,binding,type==10,read);
                if (!program.method) return {};
                if (dirty) {
                    // B08A31 marks the pass for both shader stages. Stage
                    // the write until the bridge accepts the resource.
                    if (!get(pass,12,program.passFlags)) return {};
                    program.passAddress=pass+12;
                    program.passFlags|=1;
                }
                return program;
            }
        } else if (!key && (type==12 || type==13)) {
            const bool vs=type==12;
            const unsigned limit=vs ? 256 : 32;
            uint32_t options,src=rec[0],count=flags&0xffff;
            if (!get(effect,0x134,options) || slot>=limit) return {};
            if (!(options&4)) {
                uint8_t full;
                if (!(flags&0x10000) || !get(pass,vs ? 0x34 : 0x38,full)) return {};
                if (full) {
                    uint16_t total;
                    if (!get(pass,vs ? 0x24 : 0x2c,total) || src<16*slot) return {};
                    src-=16*slot;
                    slot=0;
                    count=total;
                }
            }
            if (src && count && count<=limit-slot && valid(src,16*count))
                return {vs ? 94u : 109u,{device,slot,src,count}};
        }
        return {};
    }
};
}
