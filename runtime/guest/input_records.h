#pragma once
#include <cstdint>

namespace fo2guest::input {
constexpr bool failed(int32_t result) { return result<0; }
constexpr bool succeeded(int32_t result) { return result>=0; }

// Byte layouts consumed by existing lifted call sites.
struct Region { int32_t left,top,right,bottom; };
struct VertexField { uint16_t Stream,Offset; uint8_t Type,Method,Usage,UsageIndex; };
struct SurfaceRecord {
    uint32_t Format,Type,Usage,Pool,MultiSampleType,MultiSampleQuality,Width,Height;
};
struct Point { int32_t x,y; };
static_assert(sizeof(Region)==16 && sizeof(Point)==8);
static_assert(sizeof(SurfaceRecord)==32 && sizeof(VertexField)==8);
}
