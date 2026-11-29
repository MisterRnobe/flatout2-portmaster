"""Build a private iOS app icon catalog from the owner's Steam executable."""
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def pe_icon(executable):
    data = executable.read_bytes()
    pe, = struct.unpack_from('<I', data, 0x3C)
    optional = pe + 24
    if data[:2] != b'MZ' or data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('invalid Windows executable')
    sections_count, = struct.unpack_from('<H', data, pe + 6)
    optional_bytes, = struct.unpack_from('<H', data, pe + 20)
    magic, = struct.unpack_from('<H', data, optional)
    if magic not in (0x10B, 0x20B):
        raise ValueError('unknown PE optional header')
    resource_rva, resource_size = struct.unpack_from(
        '<II', data, optional + (96 if magic == 0x10B else 112) + 16)
    sections = [
        struct.unpack_from('<III', data, optional + optional_bytes + i * 40 + 12)
        for i in range(sections_count)
    ]

    def file_offset(rva, length):
        for base, size, offset in sections:
            if base <= rva and rva + length <= base + size and offset + rva - base + length <= len(data):
                return offset + rva - base
        raise ValueError('resource falls outside the executable')

    root = file_offset(resource_rva, resource_size)

    def entries(directory):
        if directory + 16 > resource_size:
            raise ValueError('invalid PE resource directory')
        named, numbered = struct.unpack_from('<HH', data, root + directory + 12)
        start = directory + 16
        if start + (named + numbered) * 8 > resource_size:
            raise ValueError('truncated PE resource directory')
        return dict(struct.unpack_from('<II', data, root + start + i * 8)
                    for i in range(named + numbered))

    def resources(kind):
        directory = entries(0).get(kind, 0)
        if not directory & 0x80000000:
            return
        for key, languages in entries(directory & 0x7FFFFFFF).items():
            if not languages & 0x80000000:
                continue
            for entry in entries(languages & 0x7FFFFFFF).values():
                if entry + 16 > resource_size:
                    continue
                rva, size = struct.unpack_from('<II', data, root + entry)
                offset = file_offset(rva, size)
                yield key, data[offset:offset + size]
                break

    bitmaps = dict(resources(3))  # RT_ICON
    candidates = []
    for _, group in resources(14):  # RT_GROUP_ICON
        reserved, kind, count = struct.unpack_from('<HHH', group)
        if reserved or kind != 1:
            continue
        for index in range(count):
            width, height, _, _, _, depth, length, icon_id = struct.unpack_from(
                '<BBBBHHIH', group, 6 + index * 14)
            payload = bitmaps.get(icon_id, b'')
            if width and width == height and depth == 24 and len(payload) == length:
                candidates.append((width, payload))
    if not candidates:
        raise ValueError('no supported icon resource')
    return max(candidates, key=lambda icon: icon[0])


def icon_png(width, bitmap):
    header_bytes, dib_width, dib_height, planes, depth, compression = struct.unpack_from(
        '<IiiHHI', bitmap)
    stride = (width * 3 + 3) & ~3
    mask_stride = ((width + 31) // 32) * 4
    mask_offset = header_bytes + stride * width
    if (header_bytes < 40 or dib_width != width or dib_height != width * 2 or
            planes != 1 or depth != 24 or compression or mask_offset + mask_stride * width > len(bitmap)):
        raise ValueError('unsupported Steam icon bitmap')
    # Leave room for the iOS Home Screen mask. The image itself is the Steam
    # icon, with the original Windows transparency composited over dark gray.
    inset = max(2, width // 12)
    size = width + 2 * inset
    matte = bytes((22, 24, 27))
    rows = [b'\0' + matte * size] * inset
    for row in range(width - 1, -1, -1):
        pixels = bytearray(matte * width)
        for x in range(width):
            if bitmap[mask_offset + row * mask_stride + x // 8] & (0x80 >> (x % 8)):
                continue
            source = header_bytes + row * stride + x * 3
            pixels[x * 3:x * 3 + 3] = bitmap[source:source + 3][::-1]
        rows.append(b'\0' + matte * inset + pixels + matte * inset)
    rows += [b'\0' + matte * size] * inset

    def chunk(kind, payload):
        return struct.pack('>I', len(payload)) + kind + payload + struct.pack('>I', zlib.crc32(kind + payload))

    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))


def build_app_icon(executable, build):
    if not executable.is_file():
        return None
    try:
        source = icon_png(*pe_icon(executable))
    except (ValueError, struct.error) as error:
        print(f'App icon unavailable in {executable.name}: {error}', flush=True)
        return None
    catalog = build / 'GeneratedAppIcon.xcassets'
    iconset = catalog / 'AppIcon.appiconset'
    iconset.mkdir(parents=True, exist_ok=True)
    info = {'author': 'xcode', 'version': 1}
    (catalog / 'Contents.json').write_text(json.dumps({'info': info}) + '\n')
    (iconset / 'Contents.json').write_text(json.dumps({
        'images': [{'filename': 'AppIcon.png', 'idiom': 'universal', 'platform': 'ios', 'size': '1024x1024'}],
        'info': info,
    }) + '\n')
    with tempfile.TemporaryDirectory(dir=build) as temp:
        source_file = Path(temp) / 'steam-icon.png'
        source_file.write_bytes(source)
        subprocess.run(['sips', '--resampleHeightWidth', '1024', '1024', str(source_file),
                        '--out', str(iconset / 'AppIcon.png')], check=True, stdout=subprocess.DEVNULL)
    return catalog
