#pragma once
#include "pixel_keys.h"
#include "../render/pixel_encoding.h"

namespace fo2guest {
inline fo2render::PixelEncoding pixelEncoding(uint32_t format) {
    using fo2render::PixelEncoding;
    switch (format) {
    case keys::format::A8R8G8B8: return PixelEncoding::BGRA8;
    case keys::format::X8R8G8B8: return PixelEncoding::BGRX8;
    case keys::format::X8B8G8R8: return PixelEncoding::RGBX8;
    case keys::format::A8B8G8R8: return PixelEncoding::RGBA8;
    case keys::format::R5G6B5: return PixelEncoding::RGB565;
    case keys::format::X1R5G5B5: return PixelEncoding::XRGB1555;
    case keys::format::A1R5G5B5: return PixelEncoding::ARGB1555;
    case keys::format::A4R4G4B4: return PixelEncoding::ARGB4444;
    case keys::format::X4R4G4B4: return PixelEncoding::XRGB4444;
    case keys::format::A8L8: return PixelEncoding::LA8;
    case keys::format::D16: return PixelEncoding::Depth16;
    case keys::format::D24S8: return PixelEncoding::Depth24Stencil8;
    case keys::format::D24FS8: return PixelEncoding::Depth24FloatStencil8;
    case keys::format::A8: return PixelEncoding::Alpha8;
    case keys::format::L8: return PixelEncoding::Luma8;
    case keys::format::P8: return PixelEncoding::Palette8;
    case keys::format::DXT1: return PixelEncoding::BC1;
    case keys::format::DXT2: return PixelEncoding::BC2Premultiplied;
    case keys::format::DXT3: return PixelEncoding::BC2;
    case keys::format::DXT4: return PixelEncoding::BC3Premultiplied;
    case keys::format::DXT5: return PixelEncoding::BC3;
    default: return PixelEncoding::Other;
    }
}
}
