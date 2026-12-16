#pragma once
#include "graphics_handles.h"
#include "../render/backend.h"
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
fo2guest::gfx::SurfaceHandle* backendAcquireSurface(const std::shared_ptr<BackendSurface>&);
fo2guest::gfx::GraphicsObject* backendAcquireGeometry(const std::shared_ptr<BackendGeometry>&);
fo2guest::gfx::GraphicsObject* backendAcquirePipeline(const std::shared_ptr<BackendPipelineResource>&);
fo2guest::gfx::TextureHandle* backendAcquireTexture(const std::shared_ptr<BackendTexture>&);
BackendSurface* backendSurface(fo2guest::gfx::GraphicsObject*);
fo2render::PixelTarget backendPixelTarget(fo2guest::gfx::GraphicsObject*);
bool backendSupportsBC(fo2guest::gfx::DeviceHandle*);
fo2guest::gfx::HRESULT backendCreateTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::ImageHandle**);
fo2guest::gfx::HRESULT backendCreateCubeTexture(fo2guest::gfx::DeviceHandle*,fo2guest::gfx::UINT,fo2guest::gfx::UINT,fo2guest::gfx::DWORD,fo2guest::gfx::D3DFORMAT,fo2guest::gfx::D3DPOOL,fo2guest::gfx::CubeHandle**);
fo2guest::gfx::HRESULT backendVertexConstantsF(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const float* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendVertexConstantsI(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const int* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendVertexConstantsB(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const fo2guest::gfx::WINBOOL* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendPixelConstantsF(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const float* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendPixelConstantsI(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const int* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendPixelConstantsB(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT first,const fo2guest::gfx::WINBOOL* data,fo2guest::gfx::UINT count);
fo2guest::gfx::HRESULT backendBindVertexShader(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::VertexShaderHandle* p);
fo2guest::gfx::HRESULT backendBindPixelShader(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::PixelShaderHandle* p);
fo2guest::gfx::HRESULT backendBindColor(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::DWORD i,fo2guest::gfx::SurfaceHandle* p);
fo2guest::gfx::HRESULT backendBindDepth(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::SurfaceHandle* p);
fo2guest::gfx::HRESULT backendBindTexture(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::DWORD s,fo2guest::gfx::TextureHandle* p);
fo2guest::gfx::HRESULT backendBindStream(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT n,fo2guest::gfx::VertexBufferHandle* p,fo2guest::gfx::UINT offset,fo2guest::gfx::UINT stride);
fo2guest::gfx::HRESULT backendBindStreamRate(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::UINT n,fo2guest::gfx::UINT f);
fo2guest::gfx::HRESULT backendBindIndices(fo2guest::gfx::DeviceHandle* device,fo2guest::gfx::IndexBufferHandle* p);
fo2guest::gfx::HRESULT backendRenderState(fo2guest::gfx::DeviceHandle*,uint32_t,fo2guest::gfx::DWORD);
fo2guest::gfx::HRESULT backendSamplerState(fo2guest::gfx::DeviceHandle*,uint32_t,uint32_t,fo2guest::gfx::DWORD);
fo2guest::gfx::BlockHandle* backendReserveBlock(fo2guest::gfx::DeviceHandle*);
fo2guest::gfx::HRESULT backendReadState(fo2guest::gfx::DeviceHandle*,const fo2render::StateRead&,void*);
// Successful resource reads transfer one reference to the guest bridge.
struct BackendBinding { fo2guest::gfx::GraphicsObject* object=nullptr; uint32_t offset=0,stride=0; };
