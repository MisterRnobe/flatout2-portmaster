#pragma once
#include "graphics_abi.h"

namespace fo2guest::gfx {
// Host objects are private to the bridge. Only 32-bit handles enter guest memory.
// Bindings and queued work retain the underlying storage separately.
struct GraphicsObject {
    virtual uint32_t retain()=0;
    virtual uint32_t release()=0;
protected:
    virtual ~GraphicsObject()=default;
};
struct DeviceHandle;
struct AdapterHandle : GraphicsObject {
    virtual UINT GetAdapterCount()=0;
    virtual HRESULT GetAdapterIdentifier(UINT,DWORD,D3DADAPTER_IDENTIFIER9*)=0;
    virtual UINT GetAdapterModeCount(UINT,D3DFORMAT)=0;
    virtual HRESULT EnumAdapterModes(UINT,D3DFORMAT,UINT,D3DDISPLAYMODE*)=0;
    virtual HRESULT GetAdapterDisplayMode(UINT,D3DDISPLAYMODE*)=0;
    virtual HRESULT CheckDeviceType(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,WINBOOL)=0;
    virtual HRESULT CheckDeviceFormat(UINT,D3DDEVTYPE,D3DFORMAT,DWORD,D3DRESOURCETYPE,D3DFORMAT)=0;
    virtual HRESULT CheckDeviceMultiSampleType(UINT,D3DDEVTYPE,D3DFORMAT,WINBOOL,D3DMULTISAMPLE_TYPE,DWORD*)=0;
    virtual HRESULT CheckDepthStencilMatch(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,D3DFORMAT)=0;
    virtual HRESULT CheckDeviceFormatConversion(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT)=0;
    virtual HRESULT GetDeviceCaps(UINT,D3DDEVTYPE,D3DCAPS9*)=0;
    virtual HMONITOR GetAdapterMonitor(UINT)=0;
};
struct TextureHandle;
struct SurfaceHandle : GraphicsObject {
    virtual TextureHandle* acquireParent()=0;
    virtual HRESULT GetDesc(D3DSURFACE_DESC*)=0;
    HRESULT LockRect(D3DLOCKED_RECT*,const RECT*,DWORD);
    HRESULT UnlockRect();
};
struct TextureHandle : GraphicsObject {
    virtual D3DRESOURCETYPE GetType()=0;
    virtual DWORD GetLevelCount()=0;
    virtual HRESULT GetLevelDesc(UINT,D3DSURFACE_DESC*)=0;
    virtual DWORD GetLOD()=0;
    virtual DWORD SetLOD(DWORD)=0;
    virtual HRESULT SetAutoGenFilterType(D3DTEXTUREFILTERTYPE)=0;
    virtual D3DTEXTUREFILTERTYPE GetAutoGenFilterType()=0;
    virtual HRESULT surface(UINT face,UINT level,SurfaceHandle**)=0;
    HRESULT lock(UINT face,UINT level,D3DLOCKED_RECT*,const RECT*,DWORD);
    HRESULT unlock(UINT face,UINT level);
};
struct ImageHandle : TextureHandle {
    HRESULT GetSurfaceLevel(UINT level,SurfaceHandle** out) { return surface(0,level,out); }
    HRESULT LockRect(UINT level,D3DLOCKED_RECT* out,const RECT* box,DWORD flags) {
        return lock(0,level,out,box,flags);
    }
    HRESULT UnlockRect(UINT level) { return unlock(0,level); }
};
struct CubeHandle : TextureHandle {
    HRESULT GetCubeMapSurface(UINT face,UINT level,SurfaceHandle** out) { return surface(face,level,out); }
    HRESULT LockRect(UINT face,UINT level,D3DLOCKED_RECT* out,const RECT* box,DWORD flags) {
        return lock(face,level,out,box,flags);
    }
    HRESULT UnlockRect(UINT face,UINT level) { return unlock(face,level); }
};
template<class Description> struct BufferHandle : GraphicsObject {
    using Desc=Description;
    virtual HRESULT GetDesc(Description*)=0;
};
using VertexBufferHandle=BufferHandle<D3DVERTEXBUFFER_DESC>;
using IndexBufferHandle=BufferHandle<D3DINDEXBUFFER_DESC>;
struct ShaderHandle : GraphicsObject {
    virtual HRESULT GetDevice(DeviceHandle**)=0;
    virtual HRESULT GetFunction(void*,UINT*)=0;
};
struct VertexShaderHandle : ShaderHandle {};
struct PixelShaderHandle : ShaderHandle {};
struct DeclarationHandle : GraphicsObject {
    virtual HRESULT GetDeclaration(D3DVERTEXELEMENT9*,UINT*)=0;
};
struct BlockHandle : GraphicsObject {
    virtual HRESULT Capture()=0;
    virtual HRESULT Apply()=0;
};
struct DeviceHandle : GraphicsObject {
    virtual HRESULT Reset(D3DPRESENT_PARAMETERS*)=0;
    virtual UINT GetAvailableTextureMem()=0;
    virtual HRESULT GetDeviceCaps(D3DCAPS9*)=0;
    virtual HRESULT ValidateDevice(DWORD*)=0;
    virtual HRESULT GetDirect3D(AdapterHandle**)=0;
    virtual HRESULT GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS*)=0;
    virtual HRESULT GetRenderTarget(DWORD,SurfaceHandle**)=0;
    virtual HRESULT GetDepthStencilSurface(SurfaceHandle**)=0;
    virtual HRESULT CreateOffscreenPlainSurface(UINT,UINT,D3DFORMAT,D3DPOOL,SurfaceHandle**,HANDLE*)=0;
    virtual HRESULT GetBackBuffer(UINT,UINT,D3DBACKBUFFER_TYPE,SurfaceHandle**)=0;
    virtual HRESULT CreateDepthStencilSurface(UINT,UINT,D3DFORMAT,D3DMULTISAMPLE_TYPE,DWORD,WINBOOL,SurfaceHandle**,HANDLE*)=0;
    virtual HRESULT CreateRenderTarget(UINT,UINT,D3DFORMAT,D3DMULTISAMPLE_TYPE,DWORD,WINBOOL,SurfaceHandle**,HANDLE*)=0;
    virtual HRESULT GetViewport(D3DVIEWPORT9*)=0;
    virtual HRESULT GetRenderState(D3DRENDERSTATETYPE,DWORD*)=0;
    virtual HRESULT SetRenderState(D3DRENDERSTATETYPE,DWORD)=0;
    virtual HRESULT SetRenderTarget(DWORD,SurfaceHandle*)=0;
    virtual HRESULT SetDepthStencilSurface(SurfaceHandle*)=0;
    virtual HRESULT GetRenderTargetData(SurfaceHandle*,SurfaceHandle*)=0;
};
} // namespace fo2guest::gfx
