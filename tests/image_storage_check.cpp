#include "../runtime/d3d9_metal/texture_storage.h"
#include "../runtime/render/display.h"
#include <cassert>
#include <cstdlib>

// CPU storage must survive independently of a window, renderer and Device.
namespace fo2render {
DisplayProfile displayProfile() { std::abort(); }
TexturePolicy Renderer::texturePolicy() const { std::abort(); }
Bytes Renderer::read(const std::shared_ptr<Image>&) { std::abort(); }
void Renderer::copy(const std::shared_ptr<Image>&,const std::shared_ptr<Image>&,
                    const uint32_t*,const uint32_t*,bool) { std::abort(); }
}

static void checkRows() {
    using namespace fo2render;
    uint8_t rgba[4]={};
    const uint8_t alpha[]={39};
    convertRowToRGBA8(PixelEncoding::Alpha8,alpha,rgba,1);
    assert(rgba[0]==0 && rgba[3]==39);
    const uint8_t packed[]={0,248};
    convertRowToRGBA8(PixelEncoding::RGB565,packed,rgba,1);
    assert(rgba[0]==255 && rgba[1]==0 && rgba[2]==0 && rgba[3]==255);
    for (auto encoding : {PixelEncoding::Palette8,PixelEncoding::Depth16,PixelEncoding::BC1}) {
        try {
            convertRowToRGBA8(encoding,alpha,rgba,1);
            assert(false);
        } catch (const std::invalid_argument&) {}
    }
}

struct CPUContext : fo2render::CommandContext, fo2metal::PixelDevice {
    std::shared_ptr<fo2render::Renderer> pixelRenderer() const override { return {}; }
    std::shared_ptr<BackendSurface> attachment(bool) const override { return {}; }
    std::shared_ptr<BackendSurface> backBuffer() const override { return {}; }
};

static void checkPixelInput() {
    using namespace fo2render;
    CPUContext device;
    TextureDescriptor descriptor{PixelEncoding::BGRA8,false,false,200,101,47};
    auto storage=backendAllocateTexture(&device,8,8,2,6,descriptor);
    PixelInfo info{};
    PixelAccess access{};
    assert(!backendPixelInfo({storage,6,1},info));
    assert(!backendMapPixels({storage,0,2},access,nullptr,false));
    assert(!backendCaptureFrame(&device,descriptor));
    PixelTarget target{storage,5,1};
    assert(backendPixelInfo(target,info));
    assert(info.width==4 && info.height==4 && info.descriptor.formatTag==200 &&
           info.descriptor.usageTag==101 && info.descriptor.poolTag==47);
    PixelRegion region{1,1,3,3};
    auto write=backendMapPixels(target,access,&region,true);
    assert(write && access.pitch==16);
    access.bytes[2]=77;
    assert(write->finish());
    write.reset();
    auto read=backendMapPixels(target,access,nullptr,false);
    assert(read && access.bytes[22]==77);
    std::weak_ptr<BackendTexture> live=storage;
    storage.reset();
    target={};
    assert(!live.expired());
    read.reset();
    assert(live.expired());
}

int main() {
    checkPixelInput();
    checkRows();
    const fo2metal::TextureDescriptor color{fo2render::PixelEncoding::BGRA8,false,false,0,0,0};
    for (unsigned faces : {1u,6u}) {
        auto make=[&] {
            return std::make_shared<fo2metal::TextureData>(8,8,2,faces,color,nullptr);
        };
        auto source=make(),destination=make();
        assert(!backendMip(source.get(),faces,1) && !backendMip(source.get(),0,2));
        auto view=backendMip(source.get(),faces-1,1);
        auto input=backendSurfacePixels(view.get());
        std::vector<uint8_t> pattern(64);
        for (unsigned i=0;i<pattern.size();++i) pattern[i]=uint8_t(i*3+faces);
        assert(input.upload({pattern.data(),pattern.size(),16,4,16}));
        assert(backendCopyTexture(source.get(),destination.get()));
        fo2metal::PixelAccess access{};
        const fo2metal::PixelRegion invalid{-1,0,3,3},region{1,1,3,3};
        const auto version=source->image->version;
        {
            fo2metal::PixelMapping outside(source,faces,0);
            assert(!outside.begin(access,nullptr,false));
            fo2metal::PixelMapping map(source,faces-1,1);
            assert(!map.begin(access,&invalid,true) && !map.finish());
            assert(map.begin(access,&region,false) && access.pitch==16);
            assert(!std::memcmp(access.bytes,pattern.data()+20,4));
            assert(!map.begin(access,nullptr,true));
            assert(!backendCopyTexture(source.get(),destination.get()));
            assert(map.finish() && !map.finish());
            assert(source->image->version==version);
            assert(map.begin(access,nullptr,true));
            // Leaving without finish must release the transfer barrier.
        }
        assert(backendCopyTexture(source.get(),destination.get()));
        assert(source->image->version==version);
        {
            fo2metal::PixelMapping write(source,faces-1,1);
            assert(write.begin(access,&region,true));
            access.bytes[0]=42;
            assert(write.finish() && source->image->version==version+1);
            assert(source->image->rgba[(faces-1)*2+1][22]==42);
        }
        std::weak_ptr<void> original=source,copy=destination;
        input={};
        view.reset();
        source.reset();
        assert(original.expired());
        auto child=backendMip(destination.get(),faces-1,1);
        assert(child && child==backendMip(destination.get(),faces-1,1));
        auto pending=backendSurfacePixels(child.get());
        destination.reset();
        child.reset();
        assert(!copy.expired());
        std::vector<uint8_t> actual(pattern.size());
        assert(pending.read(actual.data(),actual.size(),16) && actual==pattern);
        pending={};
        assert(copy.expired());
    }
}
