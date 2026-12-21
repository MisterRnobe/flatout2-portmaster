#pragma once
#include "graphics_handles.h"
#include "../render/backend.h"
#include "pixel_input.h"

struct GuestPixelMapping {
    std::unique_ptr<fo2render::MappedPixels> pixels;
    int32_t finish() { return pixels->finish() ? fo2guest::gfx::D3D_OK : fo2guest::gfx::D3DERR_INVALIDCALL; }
};
inline int32_t backendMap(const fo2render::PixelTarget& target,fo2guest::gfx::D3DLOCKED_RECT* out,
    const fo2guest::gfx::RECT* rect,uint32_t flags,std::unique_ptr<GuestPixelMapping>& mapping) {
    using namespace fo2guest::gfx;
    if (!out) return D3DERR_INVALIDCALL;
    fo2render::PixelRegion region{};
    if (rect) region={rect->left,rect->top,rect->right,rect->bottom};
    fo2render::PixelAccess access{};
    auto lock=std::make_unique<GuestPixelMapping>();
    lock->pixels=backendMapPixels(target,access,rect ? &region : nullptr,!(flags&D3DLOCK_READONLY));
    if (!lock->pixels) return D3DERR_INVALIDCALL;
    out->Pitch=access.pitch;
    out->pBits=access.bytes;
    mapping=std::move(lock);
    return D3D_OK;
}

fo2render::StateSnapshot* backendSnapshot(fo2guest::gfx::GraphicsObject*);
std::shared_ptr<fo2render::Image> backendSceneImage(fo2guest::gfx::GraphicsObject*,bool cube);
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
fo2guest::gfx::HRESULT backendCreateTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::ImageHandle**,TextureInit init=TextureInit::Full);
fo2guest::gfx::HRESULT backendCreateCubeTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::CubeHandle**);
fo2guest::gfx::BlockHandle* backendReserveBlock(fo2guest::gfx::DeviceHandle*);
