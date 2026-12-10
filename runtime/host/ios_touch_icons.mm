#include "ios_touch_icons.h"
#include "../guest/dxt_decode.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <zlib.h>

namespace fo2ios {
namespace {
struct Sprite {
    TouchIcon icon;
    CGRect rect;
};

std::array<UIImage*, static_cast<size_t>(TouchIcon::Count)> icons;

bool readAt(std::ifstream& file, uint64_t offset, void* out, size_t bytes) {
    file.seekg(offset);
    return bool(file.read(reinterpret_cast<char*>(out), bytes));
}

uint32_t word(const uint8_t* bytes) {
    uint32_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

class IconArchive {
public:
    explicit IconArchive(const char* path) : file(path, std::ios::binary | std::ios::ate) {
        if (!file) return;
        size = file.tellg();
        uint32_t header[6];
        if (!readAt(file, 0, header, sizeof(header)) || header[0] != 0x31736662) return;
        const auto payloadStart = header[2], count = header[3], table = header[5];
        if (count > 65536 || table < sizeof(header) || payloadStart > size ||
            uint64_t(table) + uint64_t(count) * sizeof(Record) > payloadStart) return;
        records.resize(count);
        if (!readAt(file, table, records.data(), records.size() * sizeof(Record))) records.clear();
        dataStart = payloadStart;
    }

    std::vector<uint8_t> read(uint32_t key) {
        for (const auto& record : records) {
            if (record.key != key) continue;
            constexpr size_t maxAtlasBytes = 1024 * 1024;
            if (record.flags > 1 || !record.bytes || !record.packed || record.bytes > maxAtlasBytes ||
                record.packed > maxAtlasBytes || record.offset < dataStart ||
                uint64_t(record.offset) + record.packed > size) return {};
            std::vector<uint8_t> payload(record.packed);
            if (!readAt(file, record.offset, payload.data(), payload.size())) return {};
            if (!record.flags) return record.packed == record.bytes ? std::move(payload) : std::vector<uint8_t>{};

            std::vector<uint8_t> decoded(record.bytes);
            uLongf actualSize = decoded.size();
            uLong sourceSize = payload.size();
            if (uncompress2(decoded.data(), &actualSize, payload.data(), &sourceSize) != Z_OK ||
                actualSize != decoded.size() || sourceSize != payload.size()) return {};
            return decoded;
        }
        return {};
    }

private:
    struct Record { uint32_t flags, offset, bytes, packed, reserved, key; };
    std::ifstream file;
    uint64_t size = 0;
    uint32_t dataStart = 0;
    std::vector<Record> records;
};

UIImage* spriteImage(const std::vector<uint8_t>& rgba, unsigned atlasWidth, CGRect rect, bool additive) {
    const auto x = size_t(rect.origin.x), y = size_t(rect.origin.y);
    const auto width = size_t(rect.size.width), height = size_t(rect.size.height);
    const size_t stride = width * 4;
    std::vector<uint8_t> pixels(stride * height);
    for (size_t row = 0; row < height; ++row)
        std::memcpy(pixels.data() + row * stride, rgba.data() + ((y + row) * atlasWidth + x) * 4, stride);
    if (additive) {
        // The HUD samples the flame additively over black. Its brightest
        // channel supplies alpha for a premultiplied UIKit image.
        for (size_t i = 0; i < pixels.size(); i += 4)
            pixels[i + 3] = std::max({pixels[i], pixels[i + 1], pixels[i + 2]});
    }

    CFDataRef data = CFDataCreate(kCFAllocatorDefault, pixels.data(), pixels.size());
    if (!data) return nil;
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    if (!provider) return nil;
    CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const auto alpha = additive ? kCGImageAlphaPremultipliedLast : kCGImageAlphaLast;
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, colorSpace,
                                     CGBitmapInfo(alpha) | kCGBitmapByteOrder32Big, provider, nullptr, true,
                                     kCGRenderingIntentDefault);
    CGColorSpaceRelease(colorSpace);
    CGDataProviderRelease(provider);
    if (!image) return nil;
    UIImage* result = [UIImage imageWithCGImage:image];
    CGImageRelease(image);
    return result;
}

void loadAtlas(IconArchive& archive, uint32_t key, unsigned width, unsigned height,
               unsigned mode, std::initializer_list<Sprite> sprites, bool additive = false) {
    auto bytes = archive.read(key);
    const size_t ddsHeader = 128;
    const size_t blocks = size_t((width + 3) / 4) * ((height + 3) / 4);
    if (bytes.size() < ddsHeader + blocks * (mode == 1 ? 8 : 16) ||
        std::memcmp(bytes.data(), "DDS ", 4) != 0 || word(bytes.data() + 4) != 124 ||
        word(bytes.data() + 12) != height || word(bytes.data() + 16) != width ||
        std::memcmp(bytes.data() + 84, "DXT", 3) != 0 || bytes[87] != '0' + mode) return;
    const auto rgba = decodeDXT(mode, width, height, bytes.data() + ddsHeader, bytes.size() - ddsHeader);
    for (const auto& sprite : sprites)
        icons[static_cast<size_t>(sprite.icon)] = spriteImage(rgba, width, sprite.rect, additive);
}
}

void loadTouchIcons(const char* archivePath) {
    icons.fill(nil);
    IconArchive archive(archivePath);
    // BFS keys for the game atlases, with crop rectangles in DDS pixels.
    loadAtlas(archive, 0x098f0469, 256, 128, 3, { // pc_buttons
        {TouchIcon::Enter, {{0, 0}, {58, 48}}},
        {TouchIcon::Ragdoll, {{58, 0}, {50, 48}}},
        {TouchIcon::Escape, {{58, 48}, {50, 46}}},
    });
    loadAtlas(archive, 0x03d90469, 1024, 512, 3, { // common
        {TouchIcon::Left, {{580, 50}, {32, 34}}},
        {TouchIcon::Right, {{614, 50}, {32, 34}}},
        {TouchIcon::Up, {{672, 56}, {34, 30}}},
        {TouchIcon::Down, {{672, 88}, {34, 30}}},
    });
    loadAtlas(archive, 0x03f80469, 512, 256, 3, { // control_keys
        {TouchIcon::Reset, {{82, 80}, {82, 88}}},
        {TouchIcon::Pause, {{246, 170}, {82, 86}}},
    });
    loadAtlas(archive, 0x072d0464, 256, 64, 1, { // HUD_nitro_flame
        {TouchIcon::Nitro, {{102, 47}, {32, 17}}},
    }, true);
    const auto loaded = std::count_if(icons.begin(), icons.end(), [](UIImage* image) { return image != nil; });
    std::printf("[FO2 IOS ICONS] loaded %zu/%zu game icons\n", size_t(loaded), icons.size());
}

void applyTouchIcon(UIButton* button, TouchIcon icon, NSString* title) {
    button.accessibilityLabel = title;
    if ([title isEqualToString:@"◀"]) button.accessibilityLabel = NSLocalizedString(@"Left", nil);
    else if ([title isEqualToString:@"▶"]) button.accessibilityLabel = NSLocalizedString(@"Right", nil);
    else if ([title isEqualToString:@"▲"]) button.accessibilityLabel = NSLocalizedString(@"Up", nil);
    else if ([title isEqualToString:@"▼"]) button.accessibilityLabel = NSLocalizedString(@"Down", nil);

    UIImage* image = icons[static_cast<size_t>(icon)];
    if (!image) return;
    [button setTitle:nil forState:UIControlStateNormal];
    UIImageView* artwork = [[UIImageView alloc] initWithImage:image];
    artwork.contentMode = UIViewContentModeScaleAspectFit;
    artwork.isAccessibilityElement = NO;
    artwork.translatesAutoresizingMaskIntoConstraints = NO;
    [button addSubview:artwork];
    [NSLayoutConstraint activateConstraints:@[
        [artwork.centerXAnchor constraintEqualToAnchor:button.centerXAnchor],
        [artwork.centerYAnchor constraintEqualToAnchor:button.centerYAnchor],
        [artwork.widthAnchor constraintEqualToAnchor:button.widthAnchor multiplier:0.68],
        [artwork.heightAnchor constraintEqualToAnchor:button.heightAnchor multiplier:0.68],
    ]];
}
}
