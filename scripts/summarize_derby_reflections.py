"""Measure the visible contribution of recognized car materials in Derby Bowl 2 F6 marks."""
import argparse
import json
from pathlib import Path
import struct
import zlib


def read_image(path, magic, channels):
    # These are the renderer's own P5/P6 dumps. The first pixel can be whitespace.
    with path.open('rb') as stream:
        if stream.readline().strip() != magic:
            raise ValueError(f'Unexpected image format in {path.name}')
        width, height = map(int, stream.readline().split())
        if min(width, height) <= 0 or stream.readline().strip() != b'255':
            raise ValueError(f'Invalid image header in {path.name}')
        data = stream.read()
    if len(data) != width * height * channels:
        raise ValueError(f'Incomplete {path.name}')
    return (width, height), data


def write_contrast_png(path, width, height, image):
    def chunk(name, data):
        return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))

    rows = b''.join(b'\0' + image[y:y + width] for y in range(0, len(image), width))
    header = struct.pack('>2I5B', width, height, 8, 0, 0, 0, 0)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
                     chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def measure(size, grid, sources, gates, before, after):
    width, height = size
    cols, rows = grid
    # Match the pixel centers in ssrResolve. Requiring every candidate tap to
    # be a car deliberately omits mixed silhouettes, even if a tap is rejected
    # by its depth or normal. This makes the visible-pixel count a lower bound.
    def neighbors(p, full, low):
        first = ((2*p + 1)*low - full) // (2*full)
        return max(0, first), min(low - 1, first + 1)

    centers = [((2*x + 1)*width) // (2*cols) for x in range(cols)]
    car_rays = 0
    for y in range(rows):
        screen_row = (((2*y + 1)*height) // (2*rows))*width
        for x, center in enumerate(centers):
            if sources[y*cols+x] == 2 and gates[(screen_row+center)*4+3]:
                car_rays += 1

    footprint = changed = visible = peak = 0
    contrast = bytearray(width*height)
    x_neighbors = [neighbors(x, width, cols) for x in range(width)]
    for y in range(height):
        y0, y1 = neighbors(y, height, rows)
        top, bottom = y0*cols, y1*cols
        for x, (left, right) in enumerate(x_neighbors):
            p = y*width+x
            if not gates[4*p+3]:
                continue
            if not (sources[top+left] == sources[top+right] ==
                    sources[bottom+left] == sources[bottom+right] == 2):
                continue
            footprint += 1
            i = p*3
            delta = max(abs(after[i+k] - before[i+k]) for k in range(3))
            contrast[p] = min(255, delta*8)
            changed += delta > 0
            visible += delta >= 3
            peak = max(peak, delta)
    return dict(car_material_rays_on_water=car_rays, water_pixels_with_only_car_samples=footprint,
                changed_pixels=changed, changed_pixels_at_least_3_levels=visible, max_channel_delta=peak), contrast


def inspect_mark(mark, folder, export_image):
    report = json.loads((folder/'inspection.json').read_text())
    frame = mark['captured_renderer_frame']
    if not (mark['reflection_ready'] and mark['ssr_enabled'] and mark['debug_view'] == 'ssr'
            and report['rt_same_frame_compared'] and frame == report['frame'] == report['rt_source_frame']
            and report['water_layer_matched'] and report['rt_reference'] == 'native-base'
            and not report['ssr_trace_enabled'] and report['changed_pixels'] == 0
            and not report.get('refraction_pool_plane') and not report.get('submerged_tile_receivers')
            and report['ssr_resolve'] == 'confidence-weighted-surface-bilinear-v1'
            and report['rt_hit_source_codes'][2:3] == ['car material']):
        raise ValueError('No matching active puddle RT frame and native reference')
    grid, sources = read_image(folder/'rt-hit-source.pgm', b'P5', 1)
    size, before = read_image(folder/'base.ppm', b'P6', 3)
    after_size, after = read_image(folder/'rt-composite.ppm', b'P6', 3)
    gates = (folder/'water-composite-gates.rgba8').read_bytes()
    if (size != (report['width'], report['height']) or after_size != size or
            grid[0] > size[0] or grid[1] > size[1] or len(gates) != size[0]*size[1]*4):
        raise ValueError('Inconsistent capture dimensions')
    result, contrast = measure(size, grid, sources, gates, before, after)
    if export_image:
        write_contrast_png(folder/'puddle-car-contrast-x8.png', *size, contrast)
    return result


def summarize(run, export_image=False):
    settings = dict(line.split('=', 1) for line in (run/'run-info.txt').read_text().splitlines() if '=' in line)
    if settings.get('test_scene') != 'derby-puddle' or settings.get('reflection_mode') != 'rt':
        raise ValueError('Expected a derby-puddle RT session')
    results = []
    for path in sorted((run/'marks').glob('slot-*/mark.json')):
        if not path.parent.name.removeprefix('slot-').isdigit():
            continue
        row = {'slot': path.parent.name}
        try:
            mark = json.loads(path.read_text())
            row.update(mark=mark['id'], frame=mark['captured_renderer_frame'])
            captures = list((path.parent/'reflection').glob('slot-*/inspection.json'))
            if len(captures) != 1:
                raise ValueError('Missing or ambiguous reflection capture')
            row.update(inspect_mark(mark, captures[0].parent, export_image))
        except (OSError, ValueError, KeyError) as error:
            row['unavailable'] = str(error)
        results.append(row)
    return sorted(results, key=lambda row: row.get('mark', 0))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path)
    parser.add_argument('--images', action='store_true', help='Save the car-only contrast at 8x in each capture')
    parser.add_argument('--output', type=Path, help='Write the JSON summary to this file')
    args = parser.parse_args()
    summary = json.dumps(summarize(args.run, args.images), indent=2) + '\n'
    if args.output:
        args.output.write_text(summary)
    else:
        print(summary, end='')
