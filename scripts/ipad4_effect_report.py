"""Generate a local, self-contained comparison from a verified --effect-split run."""
import argparse
import base64
import json
from pathlib import Path
import subprocess
import zlib

from ipad4_isolate import records, samples, summary

LABELS = {'maskhud':'Маска в HUD', 'maskworld':'Маска в мире', 'both':'Маска в HUD и мире',
          'stock': 'Штатная графика', 'test': 'Без discard везде',
          'hudtest': 'Без discard в HUD', 'planttest': 'Без discard у деревьев и листвы',
          'other': 'Без discard у остальных материалов', 'blend': 'Без смешивания',
          'plants': 'Без деревьев и листвы', 'hud': 'Без HUD', 'particles': 'Без частиц'}


def report(folder):
    log = (folder/'session.log').read_text(errors='replace')
    rows = samples(log)
    if not records(log, '[EFFECT] mode='):
        raise ValueError('Expected an effect split session')
    crcs = {(r['check'], int(r['frame'])): int(r['crc'], 16) for r in records(log, '[LIMIT] check=')}
    results = []
    for mode, frames, stats in summary(rows):
        if frames != 96:
            raise ValueError('Incomplete session')
        images = []
        for i in range(2):
            raw = folder/f'stage-{mode}-{i}.rgba'
            data = raw.read_bytes()
            if len(data) != 960*540*4 or zlib.crc32(data) != crcs[mode, i]:
                raise ValueError(f'Unexpected capture {raw}')
            png = raw.with_suffix('.png')
            subprocess.run(['ffmpeg', '-y', '-loglevel', 'error', '-f', 'rawvideo', '-pixel_format', 'rgba',
                            '-video_size', '960x540', '-i', raw, '-frames:v', '1', '-pix_fmt', 'rgb24', png],
                           check=True)
            images.append('data:image/png;base64,' + base64.b64encode(png.read_bytes()).decode())
        results.append([LABELS[mode], stats['fps'], stats['drawsPerFrame'], *images])
    html = """<!doctype html><html lang="ru"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Forest 1 · Сравнение эффектов</title>
<style>body{background:#12161a;color:#eee;font:16px system-ui;max-width:960px;margin:3vw auto;padding:0 12px}
h1{font-size:26px}p{color:#bec6ca;line-height:1.55}button,select{background:#253039;color:white;padding:9px;
font:inherit;border:1px solid #54616b;border-radius:6px;max-width:100%}section{display:flex;
justify-content:space-between;gap:8px;flex-wrap:wrap;margin:15px 0}main{position:relative;aspect-ratio:16/9}
img{position:absolute;width:100%;height:100%}input{width:100%;accent-color:orange}
table{width:100%}td,th{padding:5px;text-align:right}td:first-child,th:first-child{text-align:left}</style>
<h1>Forest 1 · iPad 4</h1><p>960 × 540 · 96 кадров на режим · Повтор без симуляции</p>
<section><select id="a"></select><button id="frame"></button><select id="b"></select></section>
<main><img id="rhs" alt="Справа"><img id="lhs" alt="Слева">
<div id="bar" style="position:absolute;height:100%;width:2px;background:orange"></div></main>
<input type="range" id="slider" aria-label="Граница сравнения">
<section><button id="difference">Показать разницу</button><span id="changed"></span></section>
<p>Передвиньте ползунок, чтобы сравнить снимки. В каждом тесте отключён один эффект.
Число вызовов отрисовки усреднено по двум кадрам. На карте разницы чёрным показаны совпавшие пиксели.
Цветовые различия усилены в четыре раза.</p>
<table id="results"><tr><th>Режим</th><th>FPS</th><th>мс/кадр</th><th>Вызовов</th></tr></table>
<script>const d=DATA;
const el=id=>document.getElementById(id);
let n=3;
for(const s of [el('a'),el('b')])d.forEach(([l,f],i)=>s.add(new Option(l+' · '+f.toFixed(2)+' FPS',i)));
el('b').value=1;
let diff=false;
const canvas=document.createElement('canvas');canvas.width=960;canvas.height=540;
canvas.style.cssText='width:100%;position:absolute;display:none';
document.querySelector('main').appendChild(canvas);
function delta(){
 const ctx=canvas.getContext('2d');
 const pixels=id=>{ctx.drawImage(el(id),0,0);return ctx.getImageData(0,0,960,540)};
 const left=pixels('lhs'), right=pixels('rhs');
 let changed=0;
 for(let i=0;i<left.data.length;i+=4){
   let any=false;
   for(let c=i;c<i+3;c++){
     const v=Math.abs(left.data[c]-right.data[c]);
     if(v)any=true;
     left.data[c]=4*v;
   }
   if(any)changed++;
 }
 ctx.putImageData(left,0,0);
 el('changed').textContent='Различаются '+(changed/5184).toFixed(2)+'% пикселей';
}
el('difference').onclick=()=>{diff=!diff;canvas.style.display=diff?'block':'none';
 el('slider').disabled=diff;el('difference').textContent=diff?'Вернуть ползунок':'Показать разницу'};
function update(){el('lhs').src=d[el('a').value][n];el('rhs').src=d[el('b').value][n];
Promise.all([el('lhs').decode(),el('rhs').decode()]).then(delta);
el('frame').textContent='Кадр '+(n-2)+' / 2'}
el('a').onchange=el('b').onchange=update;el('frame').onclick=()=>{n=7-n;update()};
const range=el('slider');
range.oninput=()=>{el('lhs').style.clipPath='inset(0 '+(100-range.value)+'% 0 0)';el('bar').style.left=range.value+'%'};
range.oninput();update();
for(const [l,f,c] of d){const r=el('results').insertRow();
for(const value of [l,f.toFixed(2),(1000/f).toFixed(2),c])r.insertCell().textContent=value}
</script></html>"""
    if ('maskhud', 0) in crcs:
        html = html.replace("el('b').value=1", "el('b').value=3").replace(
            'В каждом тесте отключён один эффект.',
            'Вместо discard шейдер выводит прозрачный чёрный там, где смешивание сохраняет фон.')
    if ('hudtest', 0) in crcs:
        html = html.replace("el('b').value=1", "el('b').value=3").replace(
            'В каждом тесте отключён один эффект.',
            'Варианты отключают discard в одной группе или во всех сразу. '
            'Группа деревьев включает материалы с признаком tree и спрайты листвы. '
            'Часть дальней растительности попала в остальные материалы.')
    (folder/'effects.html').write_text(html.replace('DATA', json.dumps(results, ensure_ascii=False)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    report(parser.parse_args().folder)
