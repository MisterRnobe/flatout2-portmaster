#pragma once
#import <Metal/Metal.h>

namespace fo2render {
// Formats of bound HDR attachments that this pipeline must leave untouched.
// An absent attachment and a bound attachment with writes disabled need
// different pipeline states.
struct PreservedMasks {
    MTLPixelFormat material=MTLPixelFormatInvalid,vehicle=MTLPixelFormatInvalid;

    template<class Key> void append(Key& key) const {
        key.value(material);
        key.value(vehicle);
    }

    void configure(MTLRenderPipelineDescriptor* desc) const {
        auto preserve=[&](unsigned slot,MTLPixelFormat format) {
            if (format==MTLPixelFormatInvalid) return;
            desc.colorAttachments[slot].pixelFormat=format;
            desc.colorAttachments[slot].writeMask=MTLColorWriteMaskNone;
        };
        preserve(1,material);
        preserve(2,vehicle);
    }
};
}
