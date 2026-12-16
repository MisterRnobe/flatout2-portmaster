#pragma once
#include "graphics_handles.h"
#include "../render/backend.h"
#include "../render/capabilities.h"
fo2render::CommandContext* backendCommandContext(fo2guest::gfx::GraphicsObject*);
fo2render::StateSnapshot* backendSnapshot(fo2guest::gfx::GraphicsObject*);
#ifdef FO2_METAL
// Compatibility handles are owned by the guest. The caller supplies the
// initialized renderer independently of the adapter's lifetime.
fo2guest::gfx::AdapterHandle* backendCreateGuestAdapter();
std::shared_ptr<fo2render::Image> backendSceneImage(fo2guest::gfx::GraphicsObject*,bool cube);
fo2guest::gfx::DeviceHandle* backendWrapDevice(fo2guest::gfx::AdapterHandle*,const fo2guest::gfx::D3DPRESENT_PARAMETERS&,
                                   std::shared_ptr<fo2render::Renderer>);
#endif
BackendPipelineResource* backendPipelineResource(fo2guest::gfx::GraphicsObject*);
fo2guest::gfx::HRESULT backendCreateVertexShader(const fo2guest::gfx::DWORD*,fo2guest::gfx::VertexShaderHandle**);
fo2guest::gfx::HRESULT backendCreatePixelShader(const fo2guest::gfx::DWORD*,fo2guest::gfx::PixelShaderHandle**);
fo2guest::gfx::HRESULT backendCreateDeclaration(const fo2guest::gfx::D3DVERTEXELEMENT9*,fo2guest::gfx::DeclarationHandle**);
BackendGeometry* backendGeometry(fo2guest::gfx::GraphicsObject*);
fo2guest::gfx::GraphicsObject* backendCreateGeometry(bool index,fo2guest::gfx::UINT bytes,fo2guest::gfx::DWORD usage,fo2guest::gfx::DWORD formatOrFVF,fo2guest::gfx::D3DPOOL pool);
BackendTexture* backendTexture(fo2guest::gfx::GraphicsObject*);
fo2guest::gfx::GraphicsObject* backendAcquireGeometry(const std::shared_ptr<BackendGeometry>&);
fo2guest::gfx::TextureHandle* backendAcquireTexture(const std::shared_ptr<BackendTexture>&);
BackendSurface* backendSurface(fo2guest::gfx::GraphicsObject*);
fo2render::PixelTarget backendPixelTarget(fo2guest::gfx::GraphicsObject*);
fo2render::TexturePolicy backendTexturePolicy(fo2guest::gfx::DeviceHandle*);
enum class TextureInit { Full, DecodedDXT, BlockChain };
fo2guest::gfx::HRESULT backendCreateTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::ImageHandle**,TextureInit init=TextureInit::Full);
fo2guest::gfx::HRESULT backendCreateCubeTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::CubeHandle**);
fo2guest::gfx::BlockHandle* backendReserveBlock(fo2guest::gfx::DeviceHandle*);

// Resource creation and inspection at the guest format boundary.
std::shared_ptr<BackendTexture> backendAllocateTexture(fo2guest::gfx::DeviceHandle*,uint32_t width,
    uint32_t height,uint32_t levels,uint32_t faces,uint32_t usage,fo2guest::gfx::D3DFORMAT,
    fo2guest::gfx::D3DPOOL,TextureInit init=TextureInit::Full);
std::shared_ptr<fo2render::Image> backendImage(BackendTexture*);
std::shared_ptr<BackendSurface> backendMip(BackendTexture*,unsigned face,unsigned level);
std::shared_ptr<BackendSurface> backendPlainSurface(fo2guest::gfx::DeviceHandle*,unsigned width,unsigned height,
    fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL);
std::shared_ptr<BackendSurface> backendAttachment(fo2guest::gfx::DeviceHandle*,bool depth);
fo2render::PixelTarget backendSurfacePixels(BackendSurface*);
fo2guest::gfx::HRESULT backendDescribe(const fo2render::PixelTarget&,fo2guest::gfx::D3DSURFACE_DESC*);
struct GuestPixelMapping {
    virtual ~GuestPixelMapping()=default;
    virtual fo2guest::gfx::HRESULT finish()=0;
};
fo2guest::gfx::HRESULT backendMap(const fo2render::PixelTarget&,fo2guest::gfx::D3DLOCKED_RECT*,
    const fo2guest::gfx::RECT*,uint32_t flags,std::unique_ptr<GuestPixelMapping>&);
std::shared_ptr<BackendPipelineResource> backendAllocateProgram(const uint32_t*,bool vertex);
std::shared_ptr<BackendPipelineResource> backendAllocateDeclaration(const fo2guest::gfx::D3DVERTEXELEMENT9*);
fo2guest::gfx::HRESULT backendProgramData(BackendPipelineResource*,void*,uint32_t*);
std::shared_ptr<fo2render::StateSnapshot> backendAllocateSnapshot(fo2guest::gfx::DeviceHandle*);
bool backendReadBackBuffer(fo2guest::gfx::DeviceHandle*,BackendSurface*);
