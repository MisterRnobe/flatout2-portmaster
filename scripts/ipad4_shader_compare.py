"""Compare matching RGBA8 framebuffer dumps from --shader-ab or --shader-first."""
import argparse
from pathlib import Path
import struct
import zlib

if __package__:
    from .ipad4_compare import compare
else:
    from ipad4_compare import compare


def framebuffer(path, width, height):
    rgba = path.read_bytes()
    if len(rgba) != width*height*4:
        raise ValueError(f'Unexpected framebuffer dimensions for {path}')
    # The game's presentation pass displays RGB. Alpha is internal to blending.
    return b''.join(rgba[i:i+3] for i in range(0,len(rgba),4))


def png(rgb, width, height):
    def chunk(tag, data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    header = struct.pack('>IIBBBBB',width,height,8,2,0,0,0)
    stride = width*3
    rows = b''.join(b'\0'+rgb[i:i+stride] for i in range(0,len(rgb),stride))
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',header)+chunk(b'IDAT',zlib.compress(rows))+chunk(b'IEND',b''))


def analyze(folder, index, width=960, height=540):
    paths = [folder/f'shader-{mode}-{index}.rgba' for mode in ('stock','fast')]
    a,b = [framebuffer(path,width,height) for path in paths]
    diff = bytes(abs(x-y) for x,y in zip(a,b))
    maxima = [max(diff[i:i+3]) for i in range(0,len(diff),3)]
    changed = len(maxima)-maxima.count(0)
    large = sum(x>8 for x in maxima)
    for path, pixels in zip(paths,(a,b)):
        path.with_suffix('.png').write_bytes(png(pixels,width,height))
    caption = (f'Forest 1 · Один кадр, два шейдера. Отличаются {changed} из {len(maxima)} пикселей. '
               f'Разница больше 8 из 255 хотя бы в одном канале у {large} пикселей.')
    html = compare(*(p.with_suffix('.png') for p in paths), caption, before=True, paired=True)
    (folder/f'shader-{index}.html').write_text(html,encoding='utf-8')
    return dict(pixels=len(maxima), changed=changed, above8=large, maximum=max(diff), mae=sum(diff)/len(diff))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder',type=Path)
    args = parser.parse_args()
    for path in sorted(args.folder.glob('shader-stock-*.rgba')):
        print(path.name, analyze(args.folder, int(path.stem.split('-')[-1])))
