#include "../runtime/render/capabilities.h"
#include "../runtime/render/instance_batch.h"
#include <cassert>
#include <initializer_list>

using namespace fo2render;

constexpr auto modern=profileLimits(RenderProfile::ModernMetal);
constexpr auto legacy=profileLimits(RenderProfile::LegacyMetal);
constexpr auto es=profileLimits(RenderProfile::GLES2);
constexpr auto vk=profileLimits(RenderProfile::Vulkan);

static_assert(modern.textureBudgetBytes==512u<<20 && legacy.textureBudgetBytes==128u<<20);
static_assert(es.textureBudgetBytes==64u<<20 && vk.textureBudgetBytes==256u<<20);
static_assert(legacy.depth.select(true)==DepthFormat::D32FS8);
static_assert(modern.depth.select(false)==DepthFormat::D32F);
static_assert(es.depth.select(false)==DepthFormat::D16);
static_assert(es.depth.select(true)==DepthFormat::Unavailable);

constexpr ShaderResources full{12,12,4096,1024}, reduced{8,8,2048,256};
static_assert(modern.selectShader(full,reduced)==ShaderPath::Full);
static_assert(legacy.selectShader(full,reduced)==ShaderPath::Full);
static_assert(vk.selectShader(full,reduced)==ShaderPath::Full);
static_assert(es.selectShader(full,reduced)==ShaderPath::Reduced);
static_assert(es.selectShader(full,{8,8,2048,257})==ShaderPath::Unsupported);
static_assert(legacy.selectShader({8,8,16385,256},reduced)==ShaderPath::Reduced);

struct Params { uint32_t data[52]; };
static void checkBatch(RenderLimits limits, unsigned expected) {
    InstanceBatch<Params> batch(limits);
    InstanceGeometry key{};
    assert(batch.limit==expected);
    for (unsigned i=1;i<=expected;++i)
        assert(batch.append({},true,key,&key)==(i<expected));
    assert(batch.finish()==expected);
}

int main() {
    for (const auto& caps : {modern,legacy,es,vk}) {
        auto n=caps.textureDimension;
        assert(caps.fitsTexture(n,n));
        assert(!caps.fitsTexture(n+1,1) && !caps.fitsTexture(1,n+1));
        assert(!caps.fitsTexture(0,n) && !caps.fitsTexture(n,0));
        assert(caps.shader.fits(caps.shader));
        auto program=caps.shader;
        ++program.attributes;
        assert(!program.fits(caps.shader));
        program=caps.shader;
        ++program.fragmentSamplers;
        assert(!program.fits(caps.shader));
        program=caps.shader;
        ++program.vertexConstantBytes;
        assert(!program.fits(caps.shader));
        program=caps.shader;
        ++program.fragmentConstantBytes;
        assert(!program.fits(caps.shader));
        assert(caps.batchSize(0)==1 && caps.batchSize(UINT64_MAX)==1);
        auto missing=caps.constrainedBy({});
        assert(!missing.textureBudgetBytes && !missing.fitsTexture(1,1));
        assert(missing.depth.select(false)==DepthFormat::Unavailable);
        assert(missing.selectShader(full,reduced)==ShaderPath::Unsupported);
        checkBatch(missing,1);
    }
    checkBatch(modern,19);
    checkBatch(legacy,19);
    checkBatch(es,1);
    checkBatch(vk,19);

    // Probe a smaller device with a packed depth attachment and limited constants.
    RenderLimits probe{2048,96u<<20,{false,true,false,false},{8,8,2048,256},512};
    auto limited=vk.constrainedBy(probe);
    assert(limited.textureDimension==2048 && limited.textureBudgetBytes==(96u<<20));
    assert(limited.depth.select(true)==DepthFormat::D24S8);
    assert(limited.depth.select(false)==DepthFormat::D24S8);
    assert(limited.selectShader(full,reduced)==ShaderPath::Reduced);
    checkBatch(limited,2);
    assert(legacy.constrainedBy(probe).depth.select(true)==DepthFormat::Unavailable);
    assert(es.constrainedBy(vk).batchSize(1)==1);
    assert(es.constrainedBy(vk).textureBudgetBytes==es.textureBudgetBytes);

    DeviceCapabilities device{};
    assert(!device.fitsBuffer(1));
    device.maxBufferBytes=uint64_t(1)<<32;
    assert(!device.fitsBuffer(0) && device.fitsBuffer(device.maxBufferBytes));
    assert(!device.fitsBuffer(device.maxBufferBytes+1));
    // A profile alone cannot enable compression. Device and asset must agree.
    for (const auto& limits : {modern,legacy,es,vk}) {
        device.limits=limits;
        assert(texturePolicy(device,false,false).select(true,true)==TexturePath::RGBA);
    }
    device.limits=legacy;
    device.astcLdr4x4=true;
    assert(texturePolicy(device,false,false).select(true,true)==TexturePath::ASTC4x4);
    assert(texturePolicy(device,false,false).select(true,false)==TexturePath::RGBA);
    device.limits=vk;
    device.bc123=true;
    assert(texturePolicy(device,false,false).select(true,true)==TexturePath::BC);
    assert(texturePolicy(device,false,true).select(true,true)==TexturePath::RGBA);
}
