// Standalone macOS control for leaks --atExit. No game or renderer linkage.
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>
#include <cstdlib>
#include <cstdio>
int main(int argc,char** argv) {
    if (argc!=2) return 1;
    char* end=nullptr;
    const auto count=std::strtol(argv[1],&end,10);
    if (end==argv[1] || *end || count<0 || count>4) return 1;
    @autoreleasepool {
        auto device=MTLCreateSystemDefaultDevice();
        if (![MTLFXTemporalScalerDescriptor supportsDevice:device])return 2;
        for(int i=0;i<count;++i) {
            __weak id<MTLFXTemporalScaler> weak;
            @autoreleasepool {
                auto d=[MTLFXTemporalScalerDescriptor new];
                d.inputWidth=128+i*32; d.inputHeight=128;
                d.outputWidth=d.inputWidth*2; d.outputHeight=256;
                d.colorTextureFormat=d.outputTextureFormat=MTLPixelFormatRGBA8Unorm;
                d.depthTextureFormat=MTLPixelFormatDepth32Float_Stencil8;
                d.motionTextureFormat=MTLPixelFormatRG16Float;
                auto scaler=[d newTemporalScalerWithDevice:device];
                if (!scaler)return 3;
                weak=scaler;
            }
            if (weak)return 4;
            std::printf("released %d\n",i+1);
        }
    }
}
