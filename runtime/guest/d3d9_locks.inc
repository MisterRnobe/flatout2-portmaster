int32_t lockTexture(uint32_t address,uint32_t level,uint32_t output,const input::Region* rect,uint32_t flags){
    return mapGuestPixels(address,Kind::Texture,0,level,output,rect,flags);
}
int32_t lockCube(uint32_t address,uint32_t face,uint32_t level,uint32_t output,const input::Region* rect,uint32_t flags){
    return mapGuestPixels(address,Kind::Cube,face,level,output,rect,flags);
}
int32_t lockSurface(uint32_t address,uint32_t output,const input::Region* rect,uint32_t flags){
    return mapGuestPixels(address,Kind::Surface,0,0,output,rect,flags);
}
