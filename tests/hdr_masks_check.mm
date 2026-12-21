// Run on macOS with -fobjc-arc -std=c++17 -framework Metal -framework Foundation.
#include "../runtime/d3d9_metal/hdr_masks.h"
#include "../runtime/render/state_keys.h"
#include <cassert>
#include <cstdio>

using namespace fo2render;

int main() {
    @autoreleasepool {
        constexpr auto mask=MTLPixelFormatRGBA8Unorm;
        const PreservedMasks both{mask,mask},vehicle{MTLPixelFormatInvalid,mask};
        StateKeyWriter key(8);
        both.append(key);
        for (auto layout : {vehicle,PreservedMasks{mask},PreservedMasks{}}) {
            StateKeyMatch match(key.key);
            layout.append(match);
            assert(!match.complete());
        }

        auto device=MTLCreateSystemDefaultDevice();
        assert(device);
        NSString* source=@R"MSL(
            #include <metal_stdlib>
            using namespace metal;
            vertex float4 fullscreen(uint i [[vertex_id]]) {
                return float4(i==1 ? 3 : -1,i==2 ? 3 : -1,0,1);
            }
            struct Pair { float4 color [[color(0)]]; float4 material [[color(1)]]; };
            fragment Pair paint() { return {float4(1),float4(0,1,0,1)}; }
            fragment float4 overlay() { return float4(0,0,1,1); }
        )MSL";
        NSError* error=nil;
        auto library=[device newLibraryWithSource:source options:nil error:&error];
        if (!library) { NSLog(@"%@",error); return 1; }
        auto pipeline=[&](NSString* name,PreservedMasks preserved) {
            auto desc=[MTLRenderPipelineDescriptor new];
            desc.vertexFunction=[library newFunctionWithName:@"fullscreen"];
            desc.fragmentFunction=[library newFunctionWithName:name];
            desc.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA16Float;
            if (preserved.material==MTLPixelFormatInvalid) desc.colorAttachments[1].pixelFormat=mask;
            preserved.configure(desc);
            NSError* failure=nil;
            auto state=[device newRenderPipelineStateWithDescriptor:desc error:&failure];
            if (!state) NSLog(@"%@",failure);
            assert(state);
            return state;
        };
        auto paint=pipeline(@"paint",vehicle),overlay=pipeline(@"overlay",both);
        auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
        for (unsigned i=0;i<3;++i) {
            auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
                (i ? mask : MTLPixelFormatRGBA16Float) width:2 height:1 mipmapped:NO];
            desc.storageMode=MTLStorageModeShared;
            desc.usage=MTLTextureUsageRenderTarget;
            auto target=pass.colorAttachments[i];
            target.texture=[device newTextureWithDescriptor:desc];
            target.loadAction=MTLLoadActionClear;
            target.storeAction=MTLStoreActionStore;
            target.clearColor=MTLClearColorMake(1,0,0,1);
        }
        auto queue=[device newCommandQueue];
        auto command=[queue commandBuffer];
        auto encoder=[command renderCommandEncoderWithDescriptor:pass];
        [encoder setRenderPipelineState:paint];
        [encoder setScissorRect:MTLScissorRect{0,0,1,1}];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder setRenderPipelineState:overlay];
        [encoder setScissorRect:MTLScissorRect{0,0,2,1}];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
        [command commit];
        [command waitUntilCompleted];
        assert(command.status==MTLCommandBufferStatusCompleted);
        auto read=[&](unsigned slot,void* data,unsigned bytes) {
            [pass.colorAttachments[slot].texture getBytes:data bytesPerRow:bytes
                fromRegion:MTLRegionMake2D(0,0,2,1) mipmapLevel:0];
        };
        uint32_t pixels[2];
        read(1,pixels,sizeof pixels);
        assert(pixels[0]==0xff00ff00 && pixels[1]==0xff0000ff);
        read(2,pixels,sizeof pixels);
        assert(pixels[0]==0xff0000ff && pixels[1]==0xff0000ff);
        uint16_t hdr[8];
        read(0,hdr,sizeof hdr);
        for (int i : {0,4})
            assert(!hdr[i] && !hdr[i+1] && hdr[i+2]==0x3c00 && hdr[i+3]==0x3c00);
        puts("HDR color and both masks verified after pipeline switch");
    }
}
