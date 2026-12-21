#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace fo2render {
enum class PixelEncoding {
    BGRA8, BGRX8, RGBX8, RGBA8,
    RGB565, XRGB1555, ARGB1555, ARGB4444,
    XRGB4444, LA8, Depth16, Depth24Stencil8,
    Depth24FloatStencil8, Alpha8, Luma8, Palette8,
    BC1, BC2Premultiplied, BC2, BC3Premultiplied,
    BC3, Other
};
inline bool compressed(PixelEncoding f) {
    return f>=PixelEncoding::BC1 && f<=PixelEncoding::BC3;
}
inline uint32_t bytesPerPixel(PixelEncoding f) {
  switch (f) {
  case PixelEncoding::RGB565:
  case PixelEncoding::XRGB1555:
  case PixelEncoding::ARGB1555:
  case PixelEncoding::ARGB4444:
  case PixelEncoding::XRGB4444:
  case PixelEncoding::LA8:
  case PixelEncoding::Depth16:
    return 2;
  case PixelEncoding::Alpha8:
  case PixelEncoding::Luma8:
  case PixelEncoding::Palette8:
    return 1;
  default:
    return 4;
  }
}

// Converts one row of a packed format to RGBA8 (GL_RGBA/GL_UNSIGNED_BYTE byte
// order).
inline void convertRowToRGBA8(PixelEncoding f, const uint8_t *src, uint8_t *dst,
                              uint32_t width) {
  switch (f) {
  case PixelEncoding::BGRA8:
    for (uint32_t x = 0; x < width; ++x, src += 4, dst += 4) {
      dst[0] = src[2];
      dst[1] = src[1];
      dst[2] = src[0];
      dst[3] = src[3];
    }
    break;
  case PixelEncoding::BGRX8:
    for (uint32_t x = 0; x < width; ++x, src += 4, dst += 4) {
      dst[0] = src[2];
      dst[1] = src[1];
      dst[2] = src[0];
      dst[3] = 0xFF;
    }
    break;
  case PixelEncoding::RGBX8:
    for (uint32_t x = 0; x < width; ++x, src += 4, dst += 4) {
      dst[0] = src[0];
      dst[1] = src[1];
      dst[2] = src[2];
      dst[3] = 0xFF;
    }
    break;
  case PixelEncoding::RGB565:
    for (uint32_t x = 0; x < width; ++x, src += 2, dst += 4) {
      uint16_t p = static_cast<uint16_t>(src[0] | (src[1] << 8));
      dst[0] = static_cast<uint8_t>(((p >> 11) & 31) * 255 / 31);
      dst[1] = static_cast<uint8_t>(((p >> 5) & 63) * 255 / 63);
      dst[2] = static_cast<uint8_t>((p & 31) * 255 / 31);
      dst[3] = 0xFF;
    }
    break;
  case PixelEncoding::XRGB1555:
  case PixelEncoding::ARGB1555:
    for (uint32_t x = 0; x < width; ++x, src += 2, dst += 4) {
      uint16_t p = static_cast<uint16_t>(src[0] | (src[1] << 8));
      dst[0] = static_cast<uint8_t>(((p >> 10) & 31) * 255 / 31);
      dst[1] = static_cast<uint8_t>(((p >> 5) & 31) * 255 / 31);
      dst[2] = static_cast<uint8_t>((p & 31) * 255 / 31);
      dst[3] = (f == PixelEncoding::XRGB1555 || (p & 0x8000)) ? 0xFF : 0x00;
    }
    break;
  case PixelEncoding::ARGB4444:
  case PixelEncoding::XRGB4444:
    for (uint32_t x = 0; x < width; ++x, src += 2, dst += 4) {
      uint16_t p = static_cast<uint16_t>(src[0] | (src[1] << 8));
      dst[0] = static_cast<uint8_t>(((p >> 8) & 15) * 17);
      dst[1] = static_cast<uint8_t>(((p >> 4) & 15) * 17);
      dst[2] = static_cast<uint8_t>((p & 15) * 17);
      dst[3] = (f == PixelEncoding::XRGB4444)
                   ? 0xFF
                   : static_cast<uint8_t>(((p >> 12) & 15) * 17);
    }
    break;
  case PixelEncoding::Alpha8:
    for (uint32_t x = 0; x < width; ++x, ++src, dst += 4) {
      dst[0] = dst[1] = dst[2] = 0;
      dst[3] = src[0];
    }
    break;
  case PixelEncoding::Luma8:
    for (uint32_t x = 0; x < width; ++x, ++src, dst += 4) {
      dst[0] = dst[1] = dst[2] = src[0];
      dst[3] = 0xFF;
    }
    break;
  case PixelEncoding::LA8:
    for (uint32_t x = 0; x < width; ++x, src += 2, dst += 4) {
      dst[0] = dst[1] = dst[2] = src[0];
      dst[3] = src[1];
    }
    break;
  case PixelEncoding::BC1:
  case PixelEncoding::BC2Premultiplied:
  case PixelEncoding::BC2:
  case PixelEncoding::BC3Premultiplied:
  case PixelEncoding::BC3:
    throw std::invalid_argument("Compressed pixels require block decoding");
  case PixelEncoding::Palette8:
    throw std::invalid_argument("Indexed pixels require a palette");
  case PixelEncoding::Depth16:
  case PixelEncoding::Depth24Stencil8:
  case PixelEncoding::Depth24FloatStencil8:
    throw std::invalid_argument("Depth storage has no RGBA row");
  case PixelEncoding::RGBA8:
  case PixelEncoding::Other:
    std::memcpy(dst, src, size_t(width) * 4);
    break;
  }
}

} // namespace fo2render

namespace fo2render {
struct TextureDescriptor {
  PixelEncoding encoding;
  bool renderTarget,depth;
  // Preserve the original query tags even for equivalent storage encodings.
  uint32_t formatTag,usageTag,poolTag;
};
TextureDescriptor attachmentDescriptor(uint32_t tag,bool depth);
}
