// Adopt the reference returned by a diagnostic interface. The producer
// retains one owner and uses the same retirement path for all resources.
namespace {
static_assert(sizeof(WINBOOL)==sizeof(int32_t));
static_assert(sizeof(D3DVIEWPORT9)==sizeof(fo2render::Viewport));
static_assert(sizeof(RECT)==sizeof(fo2render::Scissor) && sizeof(D3DRECT)==sizeof(fo2render::Scissor));
static_assert(sizeof(D3DMATRIX)==sizeof(fo2render::TransformMatrix));
static_assert(sizeof(D3DMATERIAL9)==sizeof(fo2render::SurfaceMaterial));
static uint32_t wrap(GraphicsObject* native,Kind kind) {
    if (!native) return 0;
    Object object{dynamic_cast<fo2render::CommandContext*>(native),kind};
    object.fixture=true;
    object.owner=std::shared_ptr<GraphicsObject>(native,[](GraphicsObject* p){p->release();});
    if (kind==Kind::Texture || kind==Kind::Cube) object.texture=backendTexture(native);
    if (kind==Kind::Surface) object.surface=backendSurface(native);
    return publish(std::move(object));
}
uint32_t wrapTexture(TextureHandle* texture){if(!texture)return 0;switch(texture->GetType()){case D3DRTYPE_TEXTURE:return wrap(texture,Kind::Texture);case D3DRTYPE_CUBETEXTURE:return wrap(texture,Kind::Cube);case D3DRTYPE_VOLUMETEXTURE:return wrap(texture,Kind::VolumeTexture);default:throw std::runtime_error("Unknown D3D9 base texture type");}}
}
