#pragma once
#include <stdint.h>

// Native frame calls from the lifted game. No receiver, method table or
// HRESULT. A reset request resumes the game's resource recovery routine.
typedef enum { FO2_FRAME_QUEUED, FO2_FRAME_UNAVAILABLE, FO2_FRAME_RESET } Fo2FrameResult;
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    FO2_MATRIX_WORLD, FO2_MATRIX_VIEW, FO2_MATRIX_PROJECTION,
    FO2_MATRIX_TEXTURE0, FO2_MATRIX_TEXTURE1
} Fo2TransformSlot;
typedef enum { FO2_CONSTANT_VERTEX, FO2_CONSTANT_PIXEL } Fo2ConstantStage;
// Each row is four floats. Submission snapshots the bytes before returning.
void fo2_set_float_constants(Fo2ConstantStage stage, uint32_t first, uint32_t rows, const void* data);
// Copy 16 floats immediately. The source can be an unaligned guest local.
void fo2_set_transform(Fo2TransformSlot slot, const void* matrix);
void fo2_validate_driver_bones(uint32_t bones);
// Copy a terminated element list from the engine and return an opaque key.
uint32_t fo2_create_declaration(uint32_t elements);
uint32_t fo2_load_material(uint32_t text,uint32_t length);
uint32_t fo2_describe_material(uint32_t key,uint32_t wrapper);
void fo2_suspend_material(uint32_t key);
void fo2_release_material(uint32_t key);
uint32_t fo2_release_declaration(uint32_t declaration);
void fo2_set_declaration(uint32_t declaration);
void fo2_save_attachments(void);
int fo2_restore_attachments(void);
typedef enum { FO2_COPY_READY, FO2_COPY_NO_COLOR, FO2_COPY_INVALID } Fo2CopyResult;
Fo2CopyResult fo2_copy_color_to_mip(uint32_t texture, uint32_t width, uint32_t height);
// Vertex storage uses zero index bytes. Index storage uses two or four.
uint32_t fo2_geometry_ready(void);
// Returns zero when no frame context is active. Leaves other streams alone.
int fo2_unbind_geometry(void);
uint32_t fo2_create_geometry(uint32_t output,uint32_t bytes,uint32_t indexBytes,uint32_t usage);
uint32_t fo2_map_geometry(uint32_t handle,uint32_t offset,uint32_t bytes,uint32_t output,uint32_t flags);
uint32_t fo2_unmap_geometry(uint32_t handle);
uint32_t fo2_release_geometry(uint32_t handle);
uint32_t fo2_bind_geometry(uint32_t indices,uint32_t handle,uint32_t stride);
uint32_t fo2_submit_range(uint32_t indexed,uint32_t topology,uint32_t start,uint32_t primitives,
                          uint32_t base,uint32_t minimum,uint32_t vertices);
// Image keys fit existing engine fields. No guest method table is required.
uint32_t fo2_create_image(uint32_t output,uint32_t width,uint32_t height,uint32_t levels,
                          uint32_t faces,uint32_t usage,uint32_t format,uint32_t pool);
uint32_t fo2_image_levels(uint32_t handle);
uint64_t fo2_image_extent(uint32_t handle,uint32_t level);
uint32_t fo2_update_image(uint32_t source,uint32_t destination);
uint32_t fo2_map_image(uint32_t handle,uint32_t face,uint32_t level,uint32_t out,uint32_t rect,uint32_t flags);
uint32_t fo2_unmap_image(uint32_t handle,uint32_t face,uint32_t level);
uint32_t fo2_release_image(uint32_t handle);
uint32_t fo2_map_surface(uint32_t handle,uint32_t output,uint32_t rect,uint32_t flags);
uint32_t fo2_unmap_surface(uint32_t handle);
uint32_t fo2_save_frame(uint32_t filename,uint32_t crop);
uint32_t fo2_select_upload(uint32_t handle,uint32_t face,uint32_t level,uint32_t output,uint32_t* local);
uint32_t fo2_upload_mip(uint32_t stack,const uint32_t* local);
void fo2_set_mip_target(uint32_t texture, uint32_t cube, uint32_t face);
uint32_t fo2_create_depth(uint32_t output,uint32_t formatOut,uint32_t width,uint32_t height,uint32_t wide);
void fo2_set_depth_attachment(uint32_t surface);
void fo2_set_viewport(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
void fo2_reset_surface_material(void);
void fo2_frame_clear(uint32_t flags, uint32_t argb, uint32_t depthBits);
Fo2FrameResult fo2_frame_present(void);
// Returns true only after the new attachments are ready.
int fo2_frame_reset(uint32_t settings);
int fo2_session_probe(void);
// Returns the texture budget in bytes, or zero when startup failed.
uint32_t fo2_session_open(uint32_t settings);
void fo2_session_close(void);

// Display discovery before frame context creation. Outputs are guest addresses.
uint32_t fo2_display_count(void);
uint32_t fo2_display_mode_count(void);
uint32_t fo2_display_mode(uint32_t index,uint32_t format,uint32_t address);
uint32_t fo2_display_current(uint32_t address);
uint32_t fo2_display_identity(uint32_t address);
uint32_t fo2_display_caps(uint32_t index,uint32_t type,uint32_t address);
uint32_t fo2_display_format(uint32_t tag,uint32_t kind,uint32_t usage);
uint32_t fo2_display_samples(uint32_t type);
uint32_t fo2_display_presentation(void);
#ifdef __cplusplus
}

namespace fo2render {
void submitFloatConstants(Fo2ConstantStage, uint32_t first, uint32_t rows, const void* data);
struct TransformMatrix;
void submitTransform(Fo2TransformSlot, const TransformMatrix&);
struct Viewport;
struct SurfaceMaterial;
void submitViewport(const Viewport&);
void submitSurfaceMaterial(const SurfaceMaterial&);
struct ClearRegion;
void submitFrameClear(const ClearRegion&);
Fo2FrameResult submitFramePresent();
bool submitFrameReset(uint32_t settings);
}
#endif
