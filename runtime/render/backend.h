#pragma once
#include <d3d9.h>
#include "frame_commands.h"
#include "geometry_storage.h"
#include "state_update.h"
void backendApplyState(IDirect3DDevice9*,const fo2render::StateUpdate&);
// Native storage exposed by the guest buffer wrapper. Flags are kept here
// for the guest diagnostics, outside the renderer's storage contract.
struct BackendGeometry : fo2render::GeometryStorage {
    using GeometryStorage::GeometryStorage;
    DWORD lastLockFlags=0;
};
IUnknown* backendCreateGeometry(bool index,UINT bytes,DWORD usage,DWORD formatOrFVF,D3DPOOL pool);
#include "row_upload.h"
bool backendUploadTexture(IDirect3DTexture9*,uint32_t,const fo2render::PixelUpload&);
bool backendUploadSurface(IDirect3DSurface9*,const fo2render::PixelUpload&);
HRESULT backendCreateTexture(IDirect3DDevice9*,UINT,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DTexture9**);
HRESULT backendCreateCubeTexture(IDirect3DDevice9*,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DCubeTexture9**);
HRESULT backendVertexConstantsF(IDirect3DDevice9* device,UINT first,const float* data,UINT count);
HRESULT backendVertexConstantsI(IDirect3DDevice9* device,UINT first,const int* data,UINT count);
HRESULT backendVertexConstantsB(IDirect3DDevice9* device,UINT first,const WINBOOL* data,UINT count);
HRESULT backendPixelConstantsF(IDirect3DDevice9* device,UINT first,const float* data,UINT count);
HRESULT backendPixelConstantsI(IDirect3DDevice9* device,UINT first,const int* data,UINT count);
HRESULT backendPixelConstantsB(IDirect3DDevice9* device,UINT first,const WINBOOL* data,UINT count);
HRESULT backendBindVertexShader(IDirect3DDevice9* device,IDirect3DVertexShader9* p);
HRESULT backendBindPixelShader(IDirect3DDevice9* device,IDirect3DPixelShader9* p);
HRESULT backendBindColor(IDirect3DDevice9* device,DWORD i,IDirect3DSurface9* p);
HRESULT backendBindDepth(IDirect3DDevice9* device,IDirect3DSurface9* p);
HRESULT backendBindTexture(IDirect3DDevice9* device,DWORD s,IDirect3DBaseTexture9* p);
HRESULT backendBindStream(IDirect3DDevice9* device,UINT n,IDirect3DVertexBuffer9* p,UINT offset,UINT stride);
HRESULT backendBindStreamRate(IDirect3DDevice9* device,UINT n,UINT f);
HRESULT backendBindIndices(IDirect3DDevice9* device,IDirect3DIndexBuffer9* p);
HRESULT backendRenderState(IDirect3DDevice9*,uint32_t,DWORD);
HRESULT backendSamplerState(IDirect3DDevice9*,uint32_t,uint32_t,DWORD);
bool backendUploadDecodedLevel(IDirect3DTexture9 *, uint32_t, uint32_t, uint32_t, const uint8_t *,
                               const uint8_t *);
void backendPresent(IDirect3DDevice9*);
void backendClear(IDirect3DDevice9*,const fo2render::ClearRegion&,const void* rects);
bool backendCanCopyTexture(IDirect3DBaseTexture9*,IDirect3DBaseTexture9*);
void backendTransfer(IDirect3DDevice9*,const fo2render::SurfaceTransfer&,void* source,void* destination,const void* rects);
void backendDraw(IDirect3DDevice9*,const fo2render::DrawRange&,const void* vertices=nullptr,const void* indices=nullptr);
IDirect3DStateBlock9* backendReserveBlock(IDirect3DDevice9*);
void backendStateBlock(IDirect3DDevice9*,IDirect3DStateBlock9*,fo2render::BlockAction,
                       fo2render::StateScope scope=fo2render::StateScope::All);
HRESULT backendReadState(IDirect3DDevice9*,const fo2render::StateRead&,void*);
// Successful resource reads transfer one reference to the guest bridge.
struct BackendBinding { IUnknown* object=nullptr; uint32_t offset=0,stride=0; };
