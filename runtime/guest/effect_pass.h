#pragma once
#include <cstdint>

namespace fo2guest {
// B088F6..B0897D, after conditional register setup. The previous revision
// of this pass is the dependency threshold for its children. Each invocation
// owns its snapshot, including when a child closes the material packet.
struct EffectPass {
    // Consume a validated list in order. The lifted caller owns the cursor
    // across recursive shader calls. Stop on the exact entry that needs
    // guest execution (zero), verification (1/2), or a child (zero low word).
    template<class Submit>
    static uint64_t run(uint32_t& next,uint32_t end,Submit submit) {
        uint64_t result=0;
        while (next<end) {
            result=submit(next);
            next+=32;
            if (result<=2 || !uint32_t(result)) break;
        }
        return result;
    }

    uint32_t device=0, parent=0, threshold=0, current=0;
    uint32_t first=0, end=0;
    bool shader=false;

    template<class Read,class Valid>
    static EffectPass decode(uint32_t effect,uint32_t pass,Read read,Valid valid) {
        if (!effect || !pass || effect>UINT32_MAX-0x63 || pass>UINT32_MAX-0x3f) return {};
        auto get=[&](uint32_t address,auto& out) {
            return read(address,&out,sizeof out);
        };
        EffectPass plan;
        uint32_t state,clock,flags;
        if (!get(effect+0x58,state) || state!=4 || !get(effect+8,plan.device) || !plan.device ||
            !get(effect+0x34,plan.parent) || !get(pass+0x10,plan.threshold) ||
            !get(effect+0x60,clock) || !clock || !get(clock,plan.current) ||
            !get(pass+12,flags)) return {};
        if (flags&2) {
            plan.shader=true;
            return plan;
        }
        uint16_t count;
        if (!get(pass+0x3e,count) || !get(pass+8,plan.first)) return {};
        const uint32_t bytes=uint32_t(count)*32;
        if (bytes && (!plan.first || bytes>UINT32_MAX-plan.first || !valid(plan.first,bytes))) return {};
        plan.end=plan.first+bytes;
        return plan;
    }
};
}
