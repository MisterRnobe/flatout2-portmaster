#include "sky.h"
#include "../render/pixel_input.h"
#include "../render/dxt_shadow.h"
#include <mutex>

using namespace fo2render;

namespace {
// CPU uploads can be queued before the render thread has an EAGL context.
// Keep decoded RGBA in the shared image. Only packed formats need a second
// representation for exact reads and partial video updates.
struct Texture final : BackendTexture {
    TextureDescriptor spec;
    std::shared_ptr<Image> image = std::make_shared<Image>();
    std::vector<Bytes> packed;
    std::vector<bool> mapped;
    std::mutex mutex;
    std::vector<std::weak_ptr<BackendSurface>> surfaces;

    Texture(uint32_t w, uint32_t h, unsigned levels, unsigned faces, TextureDescriptor desc)
        : spec(desc), packed(levels*faces), mapped(levels*faces), surfaces(levels*faces) {
        image->width = w;
        image->height = h;
        image->levels = levels;
        image->faces = faces;
        image->depth = spec.depth;
        image->rgba.resize(levels*faces);
    }

    unsigned width(unsigned level) const { return std::max(1u, image->width >> level); }
    unsigned height(unsigned level) const { return std::max(1u, image->height >> level); }
    unsigned index(unsigned face, unsigned level) const { return face*image->levels + level; }
    bool valid(unsigned face, unsigned level) const {
        return face < image->faces && level < image->levels;
    }
    unsigned unit() const { return compressed(spec.encoding) ? 4 : 1; }
    unsigned bytes() const {
        if (compressed(spec.encoding)) return spec.encoding == PixelEncoding::BC1 ? 8 : 16;
        return bytesPerPixel(spec.encoding);
    }
    unsigned pitch(unsigned level) const { return ((width(level)+unit()-1)/unit())*bytes(); }
    unsigned rows(unsigned level) const { return (height(level)+unit()-1)/unit(); }

    void useShadow() {
        image->blocks = std::shared_ptr<const std::vector<Bytes>>(guestDXT, &guestDXT->data);
        image->blockFormat = guestDXT->mode() == 1 ? BlockFormat::BC1 :
                             guestDXT->mode() == 3 ? BlockFormat::BC2 : BlockFormat::BC3;
    }

    Bytes& storage(unsigned face, unsigned level) {
        auto slot = index(face, level);
        auto& data = spec.encoding == PixelEncoding::RGBA8 ? image->rgba[slot] : packed[slot];
        if (image->blocks && data.empty()) {
            const auto& raw = guestDXT->bytes(face,level);
            data = decodeDXT(guestDXT->mode(),width(level),height(level),raw.data(),raw.size());
        }
        data.resize(size_t(pitch(level))*rows(level));
        return data;
    }

    void commit(unsigned face, unsigned level) {
        auto slot = index(face, level);
        if (spec.encoding != PixelEncoding::RGBA8) {
            const auto& src = packed[slot];
            auto& dst = image->rgba[slot];
            if (compressed(spec.encoding)) {
                const auto mode = spec.encoding == PixelEncoding::BC1 ? 1 :
                    spec.encoding <= PixelEncoding::BC2 ? 3 : 5;
                dst = decodeDXT(mode, width(level), height(level), src.data(), src.size());
                if (!level && mode==1) gles2::skies.observe(image,src,dst.data());
            } else {
                dst.resize(size_t(width(level))*height(level)*4);
                convertRowToRGBA8(spec.encoding, src.data(), dst.data(), width(level)*height(level));
            }
        }
        ++image->version;
    }

    bool fits(unsigned face, unsigned level, PixelRows r) const {
        return valid(face, level) && !spec.depth && !mapped[index(face,level)] &&
            r.rows && r.first < rows(level) && r.rows <= rows(level)-r.first &&
            r.rowBytes && r.leftBytes < pitch(level) && r.rowBytes <= pitch(level)-r.leftBytes &&
            r.leftBytes%bytes() == 0 && r.rowBytes%bytes() == 0;
    }

    bool uploadRows(unsigned face, unsigned level, PixelRows r, const PixelUpload& src) override {
        if (!fits(face,level,r) || src.rowBytes != r.rowBytes || src.rows != r.rows) return false;
        auto& dst = storage(face, level);
        const size_t offset = size_t(r.first)*pitch(level)+r.leftBytes;
        copyUploadRows(dst.data()+offset, dst.size()-offset, pitch(level), src.pixels, src.bytes,
                       src.pitch, r.rowBytes, r.rows);
        commit(face, level);
        return true;
    }
    bool uploadLevel(unsigned face, unsigned level, const PixelUpload& src) override {
        return valid(face,level) && uploadRows(face,level,{0,0,pitch(level),rows(level)},src);
    }
    bool uploadRGBA(unsigned level, unsigned w, unsigned h, const uint8_t* data, size_t size) override {
        if (spec.encoding != PixelEncoding::RGBA8 || !valid(0,level) || !data ||
            w != width(level) || h != height(level) || size != size_t(w)*h*4 || mapped[level])
            return false;
        // The ordered consumer has already copied this mip into the guest DXT
        // shadow. Retain the blocks instead of another full RGBA chain.
        if (guestDXT && image->faces == 1 && guestDXT->width == image->width &&
            guestDXT->height == image->height && guestDXT->levels == image->levels) {
            useShadow();
            if (!level && guestDXT->mode()==1) gles2::skies.observe(image,guestDXT->bytes(0,0),data);
            Bytes().swap(image->rgba[level]);
            ++image->version;
            return true;
        }
        return uploadLevel(0,level,{data,size,w*4,h,w*4});
    }
    bool readRows(unsigned face, unsigned level, PixelRows r, void* dst, size_t size, unsigned stride) override {
        if (!fits(face,level,r)) return false;
        const auto& src = storage(face, level);
        const size_t offset = size_t(r.first)*pitch(level)+r.leftBytes;
        copyUploadRows(dst,size,stride,src.data()+offset,src.size()-offset,pitch(level),r.rowBytes,r.rows);
        return true;
    }
    bool readLevel(unsigned face, unsigned level, void* dst, size_t size, unsigned stride) override {
        return valid(face,level) && readRows(face,level,{0,0,pitch(level),rows(level)},dst,size,stride);
    }
};

struct Mapping final : MappedPixels {
    std::shared_ptr<Texture> texture;
    unsigned face, level;
    bool writable;
    Mapping(std::shared_ptr<Texture> owner, unsigned f, unsigned l, bool write)
        : texture(std::move(owner)), face(f), level(l), writable(write) {
        texture->mapped[texture->index(face,level)] = true;
    }
    ~Mapping() override {
        if (texture) texture->mapped[texture->index(face,level)] = false;
    }
    bool finish() override {
        if (!texture) return false;
        if (writable) texture->commit(face,level);
        texture->mapped[texture->index(face,level)] = false;
        texture.reset();
        return true;
    }
};

struct Surface final : BackendSurface {
    PixelTarget target;
    Surface(std::shared_ptr<Image> view, PixelTarget pixels)
        : BackendSurface(std::move(view)), target(std::move(pixels)) {}
};
}

TexturePolicy backendTexturePolicy(CommandContext*) {
    return texturePolicy(DeviceCapabilities{}, false, true);
}

std::shared_ptr<BackendTexture> backendAllocateTexture(CommandContext*, uint32_t w, uint32_t h,
    uint32_t levels, uint32_t faces, TextureDescriptor spec, TextureInit init) {
    if (!profileLimits(RenderProfile::GLES2).fitsTexture(w,h) || (faces != 1 && faces != 6) ||
        spec.encoding == PixelEncoding::Palette8 || init == TextureInit::BlockChain) return {};
    unsigned full = 1;
    for (auto side = std::max(w,h); side > 1; side >>= 1) ++full;
    if (levels > full) return {};
    return std::make_shared<Texture>(w,h,levels ? levels : full,faces,spec);
}

std::shared_ptr<Image> backendImage(BackendTexture* resource) {
    return resource ? static_cast<Texture*>(resource)->image : nullptr;
}

std::shared_ptr<BackendSurface> backendMip(BackendTexture* raw, unsigned face, unsigned level) {
    auto* texture = static_cast<Texture*>(raw);
    if (!texture || !texture->valid(face,level)) return {};
    std::lock_guard<std::mutex> lock(texture->mutex);
    auto& cached = texture->surfaces[texture->index(face,level)];
    if (auto existing = cached.lock()) return existing;
    auto view = std::make_shared<Image>();
    view->parent = texture->image;
    view->baseFace = face;
    view->baseLevel = level;
    view->width = texture->width(level);
    view->height = texture->height(level);
    view->depth = texture->spec.depth;
    auto surface = std::make_shared<Surface>(view,PixelTarget{texture->shared_from_this(),face,level});
    cached = surface;
    return surface;
}

std::shared_ptr<BackendSurface> backendAllocateSurface(CommandContext* device, uint32_t w, uint32_t h,
                                                      TextureDescriptor spec) {
    auto texture = backendAllocateTexture(device,w,h,1,1,spec);
    return backendMip(texture.get(),0,0);
}

PixelTarget backendSurfacePixels(BackendSurface* surface) {
    return surface ? static_cast<Surface*>(surface)->target : PixelTarget{};
}

bool backendPixelInfo(const PixelTarget& target, PixelInfo& info) {
    auto* texture = static_cast<Texture*>(target.storage.get());
    if (!texture || !texture->valid(target.face,target.level)) return false;
    info = {texture->spec,texture->width(target.level),texture->height(target.level)};
    return true;
}

std::unique_ptr<MappedPixels> backendMapPixels(const PixelTarget& target, PixelAccess& access,
                                              const PixelRegion* rect, bool writable) {
    auto texture = std::static_pointer_cast<Texture>(target.storage);
    const auto face = target.face, level = target.level;
    if (!texture || !texture->valid(face,level) || texture->spec.depth ||
        texture->mapped[texture->index(face,level)]) return {};
    size_t offset = 0;
    if (rect) {
        if (rect->left < 0 || rect->top < 0 || rect->right <= rect->left || rect->bottom <= rect->top ||
            unsigned(rect->right) > texture->width(level) || unsigned(rect->bottom) > texture->height(level) ||
            rect->left%texture->unit() || rect->top%texture->unit()) return {};
        offset = size_t(rect->top/texture->unit())*texture->pitch(level) +
                 rect->left/texture->unit()*texture->bytes();
    }
    access = {texture->storage(face,level).data()+offset, texture->pitch(level)};
    return std::make_unique<Mapping>(texture,face,level,writable);
}

bool backendCanCopyTexture(const BackendTexture* source, const BackendTexture* destination) {
    if (!source || !destination) return false;
    const auto& a = *static_cast<const Texture*>(source);
    const auto& b = *static_cast<const Texture*>(destination);
    return !a.spec.depth && !b.spec.depth && !a.spec.renderTarget && !b.spec.renderTarget &&
           a.spec.encoding == b.spec.encoding && a.spec.formatTag == b.spec.formatTag &&
           a.image->width == b.image->width && a.image->height == b.image->height &&
           a.image->levels == b.image->levels && a.image->faces == b.image->faces &&
           (!b.guestDXT || (a.guestDXT && a.guestDXT->format == b.guestDXT->format));
}

bool backendCopyTexture(const BackendTexture* source, BackendTexture* destination) {
    if (!backendCanCopyTexture(source,destination)) return false;
    if (source == destination) return true;
    const auto& a = *static_cast<const Texture*>(source);
    auto& b = *static_cast<Texture*>(destination);
    for (size_t i=0; i<a.mapped.size(); ++i)
        if (a.mapped[i] || b.mapped[i]) return false;
    if (b.guestDXT && a.guestDXT != b.guestDXT) {
        const auto& from = a.guestDXT->data;
        auto& to = b.guestDXT->data;
        if (from.size() != to.size()) return false;
        for (size_t i=0; i<from.size(); ++i)
            if (from[i].size() != to[i].size()) return false;
        for (size_t i=0; i<from.size(); ++i)
            std::copy(from[i].begin(),from[i].end(),to[i].begin());
    }
    b.packed = a.packed;
    b.image->rgba = a.image->rgba;
    b.image->blocks.reset();
    if (a.image->blocks) {
        if (b.guestDXT) b.useShadow();
        else for (unsigned level=0; level<a.image->levels; ++level) {
            if (!b.image->rgba[level].empty()) continue;
            const auto& raw = a.guestDXT->bytes(0,level);
            b.image->rgba[level] = decodeDXT(a.guestDXT->mode(),a.width(level),a.height(level),
                                             raw.data(),raw.size());
        }
    }
    ++b.image->version;
    return true;
}

bool backendCanTransfer(const SurfaceTransfer& transfer, const BackendSurface* source,
                        const BackendSurface* destination) {
    if (!source || !destination || source == destination ||
        !transfer.valid(*source->view,*destination->view)) return false;
    const auto& src = static_cast<const Surface*>(source)->target;
    const auto& dst = static_cast<const Surface*>(destination)->target;
    const auto& a = *static_cast<const Texture*>(src.storage.get());
    const auto& b = *static_cast<const Texture*>(dst.storage.get());
    if (a.spec.renderTarget || b.spec.renderTarget || a.guestDXT || b.guestDXT ||
        compressed(a.spec.encoding) || a.spec.encoding != b.spec.encoding) return false;
    return transfer.kind == SurfaceTransfer::Kind::Readback ||
           (transfer.source[2] == transfer.destination[2] && transfer.source[3] == transfer.destination[3]);
}

bool backendTransfer(const SurfaceTransfer& transfer, BackendSurface* source, BackendSurface* destination) {
    if (!backendCanTransfer(transfer,source,destination)) return false;
    const auto src = backendSurfacePixels(source), dst = backendSurfacePixels(destination);
    auto& a = *static_cast<Texture*>(src.storage.get());
    auto& b = *static_cast<Texture*>(dst.storage.get());
    if (a.mapped[a.index(src.face,src.level)]) return false;
    auto r = transfer.source, d = transfer.destination;
    if (transfer.kind == SurfaceTransfer::Kind::Readback)
        r = d = {0,0,source->view->width,source->view->height};
    const auto& bytes = a.storage(src.face,src.level);
    const auto pitch = a.pitch(src.level);
    const size_t start = size_t(r[1])*pitch+r[0]*a.bytes();
    const auto row = r[2]*a.bytes();
    return b.uploadRows(dst.face,dst.level,{d[1],d[0]*b.bytes(),row,r[3]},
                        {bytes.data()+start,bytes.size()-start,pitch,r[3],row});
}
