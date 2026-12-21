#pragma once
#include <stdint.h>

// Original value bits are retained for state queries and block replay.
typedef enum {
    FO2_RASTER_DEPTH_TEST,
    FO2_RASTER_FILL,
    FO2_RASTER_SHADE,
    FO2_RASTER_DEPTH_WRITE,
    FO2_RASTER_ALPHA_TEST,
    FO2_RASTER_SOURCE_BLEND,
    FO2_RASTER_DESTINATION_BLEND,
    FO2_RASTER_CULL,
    FO2_RASTER_DEPTH_FUNC,
    FO2_RASTER_ALPHA_REF,
    FO2_RASTER_ALPHA_FUNC,
    FO2_RASTER_DITHER,
    FO2_RASTER_BLEND,
    FO2_RASTER_SPECULAR,
    FO2_RASTER_TEXTURE_FACTOR,
    FO2_RASTER_CLIPPING,
    FO2_RASTER_LIGHTING,
    FO2_RASTER_AMBIENT,
    FO2_RASTER_LOCAL_VIEWER,
    FO2_RASTER_NORMALIZE_NORMALS,
    FO2_RASTER_DIFFUSE_SOURCE,
    FO2_RASTER_SPECULAR_SOURCE,
    FO2_RASTER_AMBIENT_SOURCE,
    FO2_RASTER_EMISSIVE_SOURCE,
    FO2_RASTER_SLOPE_DEPTH_BIAS,
    FO2_RASTER_DEPTH_BIAS,
    FO2_RASTER_COUNT
} Fo2RasterProperty;

#ifdef __cplusplus
namespace fo2render {
void submitRaster(Fo2RasterProperty property,uint32_t value);
}
extern "C"
#endif
void fo2_set_raster(Fo2RasterProperty property,uint32_t value);
