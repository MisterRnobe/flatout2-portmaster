"""Build an offline wipe from two independently captured PNG frames."""
import argparse
import base64
import html
from pathlib import Path
import struct


def frame(path):
    data = path.read_bytes()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError(f'Expected a PNG capture: {path}')
    w, h = struct.unpack_from('>II', data, 16)
    return w, h, 'data:image/png;base64,' + base64.b64encode(data).decode('ascii')


def compare(reference, device, caption, before=False, paired=False):
    w, h, ref = frame(reference)
    x, y, test = frame(device)
    note = '' if paired else 'Кадры из отдельных заездов совмещены по центру и высоте без растяжения. Боковые поля более широкого кадра скрыты.'
    aspect = min(w/h,x/y)
    left = 'iPad 4 · До' if before else 'Metal · Mac'
    right = 'iPad 4 · После' if before else 'GLES2 · iPad 4'
    return f"""<!doctype html>
<html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>FlatOut 2 · Сравнение кадров</title>
<style>
body{{margin:4vh auto;width:min(96vw,1280px);background:#14171c;color:white;font:16px system-ui}}
header{{display:flex;justify-content:space-between;margin:1em 0}}
main{{position:relative;aspect-ratio:{aspect};--cut:50%;overflow:hidden}}
img{{width:100%;height:100%;object-fit:cover;position:absolute;inset:0}}
#left{{clip-path:inset(0 calc(100% - var(--cut)) 0 0)}}
main:after{{content:'';position:absolute;top:0;bottom:0;left:var(--cut);border-left:2px solid white;pointer-events:none}}
input{{width:100%;margin:16px 0;accent-color:#ffc344}}
p{{color:#c3cdd8;line-height:1.55}}
</style>
<h2>FlatOut 2 · Сравнение кадров</h2>
<header><b>{left} · {w}×{h}</b><b>{right} · {x}×{y}</b></header>
<main id="view"><img src="{test}" alt="iPad"><img id="left" src="{ref}" alt="{left}"></main>
<input type="range" min="0" max="100" step="0.1" value="50" aria-label="Граница сравнения"
 oninput="document.querySelector('main').style.setProperty('--cut',this.value+'%')">
<p>{html.escape(caption)}</p>
<p>Передвиньте ползунок для сравнения. {note}</p>
</html>"""


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('--before', action='store_true', help='Use an earlier iPad capture as reference')
    parser.add_argument('ipad', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--caption', required=True)
    args = parser.parse_args()
    args.output.write_text(compare(args.reference, args.ipad, args.caption, args.before), encoding='utf-8')
