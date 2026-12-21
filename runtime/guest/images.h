#pragma once
#include "surface_bitmap.h"
#include "surface_upload.h"
// A zero texture selects the original standalone surface argument.
struct UploadMip { uint32_t texture=0,face=0,level=0; };
bool fo2CanUploadMip(UploadMip mip);
bool transferPackedSurface(uint32_t handle,UploadMip mip,fo2guest::SurfaceInfo dst,std::vector<uint8_t>& bytes,bool upload);
fo2guest::SurfaceInfo guestSurfaceInfo(uint32_t handle,UploadMip mip);
uint32_t guestFrameBitmap(const fo2guest::BitmapRect* crop,std::vector<uint8_t>& out);
// Transfer a full compressed startup texture level.
bool uploadStartupBlocks(uint32_t surface,UploadMip mip,uint32_t format,const std::vector<uint8_t>& bytes);
