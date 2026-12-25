"""Validate Forest 1 physics audits and compare two or four cold launches."""
import argparse
from math import ceil
from pathlib import Path
import re
from statistics import mean

if __package__:
    from .ipad4_pipeline import blocks, frames, step_costs
    from .ipad4_gles_profile import summary
else:
    from ipad4_pipeline import blocks, frames, step_costs
    from ipad4_gles_profile import summary

MODES = {'base':'00000', 'check':'00131', 'contacts':'11240', 'native':'11242', 'safe':'11242'}
PARTS = {'decode','contact','terrain','plane','face','edge'}


def preset(log):
    markers = re.findall(r'\[FO2 PHYSICS\] preset=physics-(\w+) tree=(\d) readers=(\d) '
                         r'decode=(\d) contact=(\d) wheels=(\d)\s*$', log, re.M)
    if len(markers)!=1 or MODES.get(markers[0][0])!=''.join(markers[0][1:]):
        raise ValueError('Missing or inconsistent physics preset')
    if log.count('[FO2 IOS] one-shot race 960x540 30 FPS autopilot=1')!=1:
        raise ValueError('Expected one autopilot race')
    if '[FO2 RUST]' in log:
        modes = re.findall(r'\[FO2 RUST\] preset=physics-(rcheck|rbase|rust)\s*$',log,re.M)
        if (len(modes)!=1 or markers[0][0]!='safe' or
                log.count('[FO2 FOREST] isolated profile 1, level 1, videos off')!=1):
            raise ValueError('Expected Forest 1 with physics-safe')
        return modes[0]
    return markers[0][0]


def rust_counts(log):
    mode=preset(log)
    rows=re.findall(r'\[FO2 RUST\] part=(\w+) calls=(\d+) used=(\d+) fallback=(\d+) errors=(\d+)\s*$',log,re.M)
    if (len(rows)!=4 or {r[0] for r in rows}!={'query','island','tire','suspension'} or
            '[FO2 RUST] mismatch=' in log):
        raise ValueError('Missing Rust coverage or mismatch')
    coverage={}
    for part,*values in rows:
        calls,used,fallback,errors=map(int,values)
        if not calls or errors or (used+fallback!=calls or not used if mode!='rbase' else used or fallback):
            raise ValueError('Invalid Rust counters: '+part)
        coverage[part]=(used,calls)
    return coverage


def audit(log, lifted_face=False):
    if preset(log)=='rcheck':
        frames(log)
        return rust_counts(log)
    if preset(log)!='check':
        raise ValueError('Expected physics-check')
    seen = set()
    for line in log.splitlines():
        marker = re.search(r'\[FO2 (DECODE|CONTACT|WHEEL)\]',line)
        if not marker:
            continue
        fields = dict(re.findall(r'(\w+)=(\S+)',line))
        part = fields.get('part',marker[1].lower())
        errors=int(fields.get('errors',-1))
        if (errors<0 or (errors and not (lifted_face and marker[1]=='WHEEL' and part=='face'))
                or int(fields.get('calls',0))<=0):
            raise ValueError('Invalid audit or mismatch: '+line)
        seen.add(part)
    if PARTS-seen:
        raise ValueError('Missing audit: '+str(sorted(PARTS-seen)))
    frames(log)


def pooled(logs):
    pairs=[pair for log in logs for pair in frames(log)]
    game=[g for g,_ in pairs]
    cost=step_costs(game)
    run=summary([block for log in logs for block in blocks(log)])
    return dict(fps=run['fps'],frame=run['ms'],
                p95=sorted(r['wall'] for _,r in pairs)[ceil(.95*len(pairs))-1]/1000,
                gameCPU=mean(g['cpu'] for g in game)/1000,
                renderCPU=mean(r['cpu'] for _,r in pairs)/1000,
                update=mean(g['update'] for g in game)/1000,
                observe=mean(g['observe'] for g in game)/1000,
                steps=mean(g['steps'] for g in game),
                collisionStep=cost['collision'],physicsStep=cost['physics'],
                totalStep=cost['collision']+cost['physics'])


def compare(logs):
    modes = [preset(log) for log in logs]
    if modes[:2]==['rbase','rust']:
        if modes not in (['rbase','rust'],['rbase','rust','rust','rbase']):
            raise ValueError('Expected C/Rust AB or ABBA')
        for log in logs:
            print(preset(log), 'Rust used/calls',rust_counts(log))
    elif (len(modes) not in (2,4) or modes[0] not in ('base','contacts') or
            modes[1] not in ('contacts','native','safe') or modes[0]==modes[1] or
            (len(modes)==4 and modes[2:]!=modes[:2][::-1])):
        raise ValueError('Expected AB or ABBA with base/contacts then contacts/native')
    if len(set(logs))!=len(logs):
        raise ValueError('Repeated session')
    rows = [pooled([log]) for log in logs]
    totals = [pooled([log for log,m in zip(logs,modes) if m==mode]) for mode in modes[:2]]
    print('ms except FPS and steps/frame')
    print('metric', *modes, 'pooled-A pooled-B delta%')
    for key in rows[0]:
        values = [row[key] for row in rows]
        a,b = [r[key] for r in totals]
        print(key, *(f'{v:.3f}' for v in values+[a,b]), f'{100*(b/a-1):+.2f}' if a else 'n/a')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check',type=Path,required=True)
    parser.add_argument('logs',type=Path,nargs='*')
    args = parser.parse_args()
    try:
        logs=[p.read_text(errors='replace') for p in args.logs]
        safe=bool(logs) and {preset(log) for log in logs}=={'base','safe'}
        check=args.check.read_text(errors='replace')
        if logs and (preset(check)=='rcheck') != (preset(logs[0])=='rbase'):
            raise ValueError('Audit does not match comparison')
        coverage=audit(check,lifted_face=safe)
        print(f'Rust audit used/calls {coverage}' if coverage else 'Using lifted 005291D0, five other paths verified' if safe else
              'Complete audit, no reported mismatches in six paths')
        if args.logs:
            compare(logs)
    except (ValueError, KeyError) as error:
        parser.error(str(error))
