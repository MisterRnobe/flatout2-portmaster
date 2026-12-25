"""Rebuild the guest address inventory and weighted iPad game-thread profiles."""
import argparse
import csv
import hashlib
import json
import re
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GEN = ROOT/'work/gen'
IPAD = ROOT/'work/ios/ipad4'
OUT = IPAD/'rust-inventory'
SYMBOL = re.compile(r'^_?sub_([0-9A-Fa-f]{8})\b')


def address(name):
    m = SYMBOL.match(name)
    return m[1].upper() if m else None


def stack_rows(body, pattern, names):
    stack = []
    for line in body.splitlines():
        match = re.match(r'^(\s*\*?)(\d+)\s+(.*)',line)
        if not match:
            continue
        indent, weight, text = match.groups()
        while stack and stack[-1][0] >= len(indent):
            stack.pop()
        hit = pattern.search(text)
        stack.append((len(indent),names[hit[1]] if hit else ''))
        if text.endswith('(running)'):
            yield int(weight), [s for _,s in stack if s], stack[-1][1]


def decode(path):
    if __package__:
        from .ipad4_profile import symbols
    else:
        from ipad4_profile import symbols
    library = path.parent/'libFlatOut2.dylib'
    if not library.exists():
        return None
    data = path.read_bytes().split(b'\0')[0]
    digest = hashlib.sha256(data+library.read_bytes()).hexdigest()
    cache = OUT/(digest+'.json')
    if cache.exists():
        return json.loads(cache.read_text())
    report = data.decode(errors='replace')
    pattern,names = symbols(report,library)
    options = []
    for thread in report.split('\n  Thread ')[1:]:
        header,_,body = thread.partition('\n')
        rows = list(stack_rows(body,pattern,names))
        score = sum(w for w,frames,_ in rows if any(address(f) for f in frames))
        if score:
            options.append((score,header.split()[0],rows))
    if not options:
        raise ValueError(f'No guest thread in {path}')
    score,tid,rows = max(options)
    if score*2 <= sum(w for w,_,_ in rows):
        raise ValueError(f'Ambiguous game thread in {path}')
    result = dict(tid=tid,rows=rows)
    cache.write_text(json.dumps(result))
    return result


def profiles():
    for path in sorted(IPAD.glob('[0-9]*-*/*.spin')):
        key = path.parent.name+'/'+path.stem
        result = decode(path)
        if result is None:
            print('Excluded (no matching library)',key)
            continue
        yield key,result

# These are source entry points, not a count of complete subsystems. Shared
# helpers may still be called by lifted parents outside the new query.
PORTS = {
    # Contact-specific path through 00572FB0. Only the 1/3-row contact LCP is specialized.
    'solver': {'573780':'step_rigid_bodies', '572C10':'world_inertia',
               '52AC80':'multiply_transposed', '572CE0':'gyroscopic_torque',
               '564640':'integrate_body', '52A170':'rotation_matrix',
               '572FB0':'solve_contact', '56F2B0':'contact_rows', '56F2D0':'contact_jacobian',
               '572DA0':'weighted_jacobian', '572E60':'weighted_jacobian',
               '5720A0':'constraint_matrix', '572250':'constraint_matrix',
               '572420':'subtract_velocity', '5725B0':'subtract_velocity',
               '572850':'apply_contact_force', '574A50':'solve_contact_lcp',
               '574030':'contact_direction', '573B80':'extend_factor'},
    'box_pair': {'5692B0':'process_vehicle_contacts','5691C0':'collide_vehicle_pair','566C40':'collide_oriented_boxes','566260':'clip_box_face','566840':'select_face_contacts'},
    'query': {'570040':'query_terrain_contacts'},
    'wheel': {'5630D0':'query_wheel_triangles','562DA0':'overlaps_wheel_box'},
    'tire': {'44E0F0':'update_tire_forces'},
    'suspension': {'42BCC0':'update_wheel_suspension'},
    'sweep': {'5639E0':'sweep_wheel_sphere', '5291D0':'inside_face', '5298B0':'sweep_edge',
              '563FF0':'stationary', '529300':'closest_point'},
    'tree': {},  # two loops within query_terrain_contacts
    'bounds': {'56D6D0':'transform_box_bounds_simd'},
    'leaf': {'562BB0':'intersects_leaf_bounds_simd'},
    'contact': {'571080':'fo2_triangle_box_contact','570910':'penetration_depth'},
    'readers': {k:'expand_collision_leaves' for k in
                '56D3D0 56CE10 56CFA0 56D120 56D1C0 56D250 56D330'.split()},
    'reduce': {'56F7D0':'reduce_contacts','5B1940':'tangent_basis'},
}
RUST = {'00'+a:(module,fn) for module,items in PORTS.items() for a,fn in items.items()}
LATEST = '1797949772-21315'
CPU = '1797941132-15058'
UNKNOWN = 'Не определено'
PHYS = 'Физика мира'
WHEELS = 'Колёса и поверхность'
SCENE = 'Графика и сцена'
SOUND = 'Звук'
VIDEO = 'Видео'
UPDATE = 'Обновление мира'
NET = 'Сеть и чат'
UI = 'Меню и интерфейс'
AI = 'Управление и AI'
LUA = 'Скрипты'
FILES = 'Файлы и ресурсы'
SYSTEM = 'Системный код'
COMMON = 'Общие функции'
RACE = 'Управление гонкой'
CAR = 'Автомобили'
MANUAL = {}
def mark(group, addresses):
    for a in addresses.split():
        MANUAL['00'+a]=group

mark(PHYS, '56C850 5692B0 5691C0 573780 572FB0 56A850 566C40 56A6B0 56F770')
mark(WHEELS, '42B440 42BCC0 5630D0 562DA0 5639E0 563FF0 5291D0 529300 5298B0')
mark(SCENE, '479200 4C9DC0 553CA0 58EFF0 59ED70 595000 5A0850 5A03A0 5A6170')
mark(UPDATE, '478FC0 48E0B0 4725C0 429640')
mark(RACE, '46A400')
mark(AI, '409520 55B4E0 5C3F90')
mark('Главный цикл', '520ED0 520CF0 521360 45F3F0')
mark(SCENE, '5B0F50 5AD450 5AB5D0 5A7F80')
mark(SOUND, '61D375 61DB85 617A65')
mark(NET,'4E58B0 5070C0 506160')
mark(SOUND,'41A7F0 616483 615830 615B77 6155A8 61AB73 615B31 61BF24 6154FD 61598D')
mark(VIDEO,'4C8320 4C8520 4C8890 4C8F00 520BB0')
mark(SYSTEM,'6042B0 602638')
mark(COMMON,'52AA70 52A250')
MANUAL.update({a:WHEELS if module in ('wheel','sweep','suspension','tire') else PHYS for a,(module,_) in RUST.items()})
HOOKS = {'00524276':LUA,'00524294':LUA,'004207AA':SOUND,'004FF41A':NET,
         '004FF405':NET,'004FF087':NET,'005021D8':NET,'00502185':NET,
         '004622DA':UI,'005B06FA':SCENE,'005B0716':SCENE}
# Address ranges documented in docs/NOTES.md and config/x87_float.txt.
RANGES = [(0x411000,0x422000,SOUND),(0x562000,0x575000,PHYS),(0x63a000,0x64f000,VIDEO)]
TERMS = {
    SOUND:r'fsound|fmod|directsound|\.wav|\.ogg|soundbank|soundeffect|musicvolume',
    NET:r'gamespy|openspy|gpcm|natneg|\\gamename|multiplayer|serverbrowser|lobby|winsock|netplay|peerchat',
    SCENE:r'texture|shader|\.dds|direct3d|d3dx|viewmatrix|projectionmatrix|billboard|renderstate|viewport|vertexbuffer|indexbuffer|drawprimitive|shadowmap|camera',
    VIDEO:r'\.avi|vfw32|vp3|videostream',
    UI:r'menu|widget|listbox|button|textbox|scrollbar|hud_|fontname|tooltip',
    RACE:r'raceevent|racegame|raceresult|racemode|lapcount|checkpoint|racestart|racetrack|career',
    CAR:r'carbody|carparts|carinfo|carname|cardata|cardamage|carmodel|vehicle|gearbox|suspension|steering|enginepower',
    PHYS:r'collision|rigidbody|physics|inertia|friction|impulse',
    LUA:r'lua_|\.lua|lua |\.bed|script error|stack traceback',
    FILES:r'\.bfs|\.bfo|\.zip|file not found|file open|unable to open|archive|decompress',
    AI:r'waypoint|aidriver|aiplayer|aiprofile|aipath|gamepad|joystick|directinput|steerleft|steerright',
}
IMPORTS = {NET:'wsock|ws2_32|wininet', SOUND:'dsound|waveout|midiout', VIDEO:'avifil|avistream',
           AI:'dinput|joystick|keyboardstate',FILES:'createfile|readfile|writefile|findfirstfile|setfilepointer',
           SCENE:'d3d9|direct3d', SYSTEM:'heapalloc|heapfree|virtualalloc|criticalsection|tlsget|tlsset|interlocked|createthread'}
def hints(text,patterns):
    return {k for k,v in patterns.items() if re.search(v,text,re.I)}


def generated():
    stats=json.loads((GEN/'lift_stats.json').read_text())
    declarations=set(re.findall(r'void sub_([A-F0-9]{8})\(void\);',(GEN/'recomp_funcs.h').read_text()))
    imports={int(k,16):v for k,v in re.findall(r'0x(\w+)u, "([^"]+)"',(GEN/'recomp_imports.c').read_text())}
    image=(IPAD/'player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    # Only use the matching image's identity-mapped .rdata and .data prefix.
    import struct
    pe = struct.unpack_from('<I',image,60)[0]
    if struct.unpack_from('<I',image,pe+52)[0]!=0x400000:
        raise ValueError('Unexpected image base')
    strings={}
    for i in (1,2):
        section,_,addr,size,offset=struct.unpack_from('<8s4I',image,pe+248+40*i)
        if addr!=offset or section.rstrip(b'\0') not in (b'.data',b'.rdata'):
            raise ValueError('Unexpected PE sections')
        for match in re.finditer(rb'[ -~]{4,}\x00',image[offset:offset+size]):
            found=hints(match[0].decode('ascii'),TERMS)
            if found:
                strings[0x400000+addr+match.start()]=found
    rows={}
    files=sorted(GEN.glob('recomp_[0-9][0-9][0-9][0-9].c'))
    for path in files:
        text=path.read_text()
        bodies=re.split(r'^void sub_([0-9A-F]{8})\(void\) \{',text,flags=re.M)
        for a,body in zip(bodies[1::2],bodies[2::2]):
            if a in rows: raise ValueError('Duplicate entry '+a)
            calls=set(re.findall(r'\bRECOMP_CALL(?:_LW)?\([^;\n]*?sub_([A-F0-9]{8})\)',body)) & declarations
            sites=set(re.findall(r'/\* 0x([A-F0-9]{8}):',body))
            graphics=set(re.findall(r'\b(fo2_\w+)\(',body))
            refs={int(x,16) for x in re.findall(r'\b0x(0*6[5-9A-Fa-f][\da-fA-F]{4})[uU]?\b',body)}
            tags=set().union(*(strings[x] for x in refs if x in strings))
            api=set().union(*(hints(imports[x],IMPORTS) for x in refs if x in imports))
            row=dict(file=path.name,sites=len(sites),calls=sorted(calls),indirect=body.count('RECOMP_ICALL(')+body.count('RECOMP_ITAIL('),
                     graphics=sorted(graphics),tags=sorted(tags),api=sorted(api),hooks=sorted(sites & HOOKS.keys()))
            rows[a]=row
    dispatch=set(re.findall(r'\bsub_([A-F0-9]{8})\b',(GEN/'recomp_dispatch.c').read_text()))
    retired={'005FFA80','005FFA86','005FFA8C','005FFA92'}
    if dispatch!=set(rows) or declarations-set(rows)!=retired:
        raise ValueError(f'Unexpected dispatch: {len(dispatch)} vs {len(rows)}, delta {sorted(dispatch^set(rows))[:8]}')
    for a in sorted(retired):
        rows[a]=dict(file='',sites=0,calls=[],indirect=0,graphics=[],tags=[],api=[],hooks=[],retired=True)
    if set(rows)!=declarations or len(rows)!=stats['functions'] or len(files)!=stats['files']:
        raise ValueError('Incomplete generated set')
    if not RUST.keys()<=rows.keys(): raise ValueError('Missing Rust origins')
    return rows

QUERY='00570040'
WHEEL='0042BCC0'
STEP='0056C850'
SOLVER='00573780'
FRAME='004C9DC0'
RANK=['00570040','0042BCC0','005630D0','005639E0','00573780','00572FB0',
      '00565F10','0044E0F0','00429BE0','0056AD90','004094E0','004D6E70','004C9DC0']
# A branch is counted once, including all its descendants. First matching
# category wins, including native frames below a lifted parent.
BRANCHES = {
    'Контакты с трассой':QUERY, 'Четыре колеса':WHEEL,
    'Ветка физики 00573780':SOLVER, 'Остальная физика 0056C850':STEP,
    'Сцена 004C9DC0':FRAME, 'Остальной кадр 00479200':'00479200',
    'Остальное обновление 00478FC0':'00478FC0',
}
REST='Прочие стеки'
def summarize(rows, known):
    inc,inner,branches,shared=Counter(),Counter(),Counter(),Counter()
    other_symbols=Counter()
    total=0
    for weight,frames,_ in rows:
        path={a for f in frames if (a:=address(f)) in known}
        for a in path:
            inc[a]+=weight
        deepest=address(frames[-1]) if frames else None
        inner[deepest if deepest in known else None]+=weight
        if deepest not in known:
            other_symbols[frames[-1] if frames else "—"]+=weight
        branches[next((k for k,a in BRANCHES.items() if a in path),REST)]+=weight
        if QUERY not in path:
            for a in path & RUST.keys():
                shared[a]+=weight
        total+=weight
    if sum(inner.values())!=total or sum(branches.values())!=total:
        raise ValueError('Sample accounting mismatch')
    return dict(total=total,other_symbols=other_symbols,inner=inner,inc=inc,branches=branches,shared=shared)


def label_static(rows):
    for a,r in rows.items():
        def set_group(group,why):
            r.update(group=group,source=why)
        if r.get('retired'):
            set_group(SCENE,'Замена в refresh_guest_hooks.py')
        elif a in RUST:
            set_group(MANUAL[a],'Rust / '+RUST[a][0]+'.rs')
        elif a in MANUAL:
            set_group(MANUAL[a],'Код и документация проекта')
        elif r['hooks']:
            set_group(HOOKS[r['hooks'][0]],'Перехват '+r['hooks'][0])
        elif r['graphics']:
            set_group(SCENE,'Вызов '+r['graphics'][0])
        else:
            region=next((group for lo,hi,group in RANGES if lo<=int(a,16)<hi),None)
            if region:
                set_group(region,'Диапазон из NOTES.md / x87_float.txt')
            elif len(r['tags'])==1:
                set_group(r['tags'][0],'Гипотеза по строкам EXE')
            elif len(r['api'])==1:
                set_group(r['api'][0],'Гипотеза по импорту')
            else:
                set_group(UNKNOWN,'Нет однозначной метки')


def classify(rows, traces):
    label_static(rows)
    # Activity context is a hint, not proof of function ownership.
    contexts=defaultdict(Counter)
    for weight,frames,_ in traces:
        group=None
        for frame in frames:
            a=address(frame)
            if a not in rows:
                continue
            if a in MANUAL and MANUAL[a] not in (SYSTEM,COMMON,RACE,'Главный цикл'):
                group=MANUAL[a]
            if group:
                contexts[a][group]+=weight
    for a,c in contexts.items():
        if rows[a]['group']==UNKNOWN and len(c)==1 and sum(c.values())>=2:
            rows[a].update(group=next(iter(c)),source='Гипотеза по стеку Forest 1')
    callers=defaultdict(set)
    for a,r in rows.items():
        for b in r['calls']:
            callers[b].add(a)
    for a,r in rows.items():
        r['callers']=sorted(callers[a])
    # Require two independent neighbours. Simultaneous passes avoid
    # dependence on the order of the generated translation units.
    for depth in (1,2):
        updates={}
        for a,r in rows.items():
            if r['group']!=UNKNOWN:
                continue
            near=(set(r['calls'])|callers[a])-{a}
            c=Counter(rows[b]['group'] for b in near
                      if rows[b]['group'] not in (UNKNOWN,COMMON,SYSTEM))
            if len(c)==1 and sum(c.values())>=2 and sum(c.values())*3>=len(near):
                updates[a]=next(iter(c))
        for a,g in updates.items():
            rows[a].update(group=g,source=f'Гипотеза по прямым вызовам, шаг {depth}')


def collect(rows, reports):
    all_rows=[]
    sessions=defaultdict(list)
    for key,report in reports.items():
        sessions[key.split('/')[0]].extend(report['rows'])
        all_rows.extend(report['rows'])
    classify(rows,all_rows)
    sets={name:summarize(data,rows) for name,data in sessions.items()}
    sets['all']=summarize(all_rows,rows)
    for a,r in rows.items():
        r['address']=a
        r['module'],r['function']=RUST.get(a,('',''))
        r['sessions']=sum(s['inc'][a]>0 for name,s in sets.items() if name!='all')
        for label,name in [('all','all'),('latest',LATEST),('cpu',CPU)]:
            for metric in ('inc','inner','shared'):
                r[label+'_'+metric]=sets[name][metric][a] if name in sets else 0
    return sets


def clusters(rows):
    # Group unknown addresses for follow-up. Omit high-fan-in helpers from
    # the graph to avoid grouping the whole program around allocators.
    # Greedy local modularity moves, then repeat on the contracted graph.
    graph={a:Counter() for a in rows}
    for a,r in rows.items():
        for b in r['calls']:
            if a!=b and len(rows[b]['callers'])<=48:
                graph[a][b]+=1
                graph[b][a]+=1
    owner={a:a for a in graph}
    for _ in range(3):
        mass={a:sum(adj.values()) for a,adj in graph.items()}
        total=sum(mass.values())
        if not total:
            break
        labels={a:a for a in graph}
        volumes=mass.copy()
        for step in range(12):
            moved=False
            for a in sorted(graph,reverse=bool(step%2)):
                prev=labels[a]
                volumes[prev]-=mass[a]
                links=Counter({prev:0})
                for b,w in graph[a].items():
                    if b!=a:
                        links[labels[b]]+=w
                def score(k):
                    return (total*links[k]-mass[a]*volumes[k],k==prev,k)
                best=max(links,key=score)
                labels[a]=best
                moved |= best!=prev
                volumes[best]+=mass[a]
            if not moved:
                break
        small={k:Counter() for k in set(labels.values())}
        for a,adj in graph.items():
            for b,w in adj.items():
                small[labels[a]][labels[b]]+=w
        owner={a:labels[k] for a,k in owner.items()}
        if len(small)==len(graph):
            break
        graph=small
    groups=defaultdict(list)
    for a,k in owner.items():
        groups[k].append(a)
    for members in groups.values():
        members.sort()
        votes=Counter(rows[a]['group'] for a in members if rows[a]['group'] not in
                      (UNKNOWN,SYSTEM,COMMON) and 'по прямым вызовам' not in rows[a]['source'])
        group,n=votes.most_common(1)[0] if votes else ('',0)
        candidate=group if n>=4 and n>=sum(votes.values())*.8 and n>=len(members)*.12 else ''
        for a in members:
            rows[a]['cluster']=members[0] if len(members)>1 else ''
            rows[a]['cluster_size']=len(members)
            rows[a]['hint']=candidate if rows[a]['group']==UNKNOWN else ''
    return groups


def verify_ports():
    for module, entries in PORTS.items():
        src=(ROOT/'runtime/guest/rust'/f'{module}.rs').read_text()
        names=set(entries.values()) if module!='tree' else {'collect_collision_leaves','collect_triangle_contacts'}
        for name in names:
            if not re.search(r'\bfn\s+'+re.escape(name)+r'\s*(?:<[^{};()]*>\s*)?\(',src):
                raise ValueError(f'Missing Rust implementation {module}::{name}')


def write_csv(name, records):
    with (OUT/name).open('w', newline='', encoding='utf-8-sig') as file:
        writer=None
        for record in records:
            if writer is None:
                writer=csv.DictWriter(file,fieldnames=list(record))
                writer.writeheader()
            writer.writerow({k:' '.join(v) if isinstance(v,list) else v for k,v in record.items()})


def export(rows, sets, reports):
    fields='address group source module function sessions all_inc all_inner all_shared latest_inc latest_inner latest_shared cpu_inc cpu_inner cpu_shared sites file cluster cluster_size hint retired'.split()
    data=[]
    for a,r in sorted(rows.items()):
        r.setdefault('retired',False)
        data.append({k:r[k] for k in fields})
    write_csv('functions.csv',({**d,**rows[d['address']]} for d in data))
    write_csv('profiles.csv',(
        dict(profile=key,thread=report['tid'],running=s['total'],other=s['inner'][None],
             **{a:s['inc'][a] for a in RANK},**{k:s['branches'][k] for k in [*BRANCHES,REST]})
        for key,report in reports.items() for s in [summarize(report['rows'],rows)]))
    write_csv('sessions.csv',(
        dict(session=name,address=a,inclusive=s['inc'][a],deepest=s['inner'][a],outside_query=s['shared'][a])
        for name,s in sets.items() for a in sorted(s['inc'])))
    write_csv('other.csv',(
        dict(session=name,symbol=symbol,deepest=n)
        for name,s in sets.items() for symbol,n in s['other_symbols'].most_common()))
    write_csv('runtime.csv',(
        dict(component=path.relative_to(ROOT).parts[1],file=str(path.relative_to(ROOT)))
        for path in sorted((ROOT/'runtime').rglob('*'))
        if path.suffix in {'.c','.cpp','.h','.hpp','.mm','.m','.inc','.rs','.metal','.glsl'} and path.is_file()))
    groups=defaultdict(list)
    for r in data:
        groups[r['group']].append(r)
    stats=[]
    for g,items in groups.items():
        stats.append(dict(group=g,active=sum(not r['retired'] for r in items),
                          hypotheses=sum(r['source'].startswith('Гипотеза') for r in items),
                          rust=sum(bool(r['module']) for r in items),
                          observed=sum(bool(r['sessions']) for r in items),
                          **{k:sum(r[k] for r in items) for k in ('all_inner','latest_inner','cpu_inner')}))
    write_csv('groups.csv',sorted(stats,key=lambda d:-d['all_inner']))
    samples={label:dict(total=sets[k]['total'],other=sets[k]['inner'][None],branches=sets[k]['branches'],
                        symbols=sets[k]['other_symbols'].most_common(10))
             for label,k in [('latest',LATEST),('cpu',CPU),('all','all')] if k in sets}
    template=Path(__file__).with_suffix('.html').read_text()
    payload=json.dumps(dict(rows=[list(d.values()) for d in data],fields=fields,stats=stats,samples=samples),
                       ensure_ascii=False,separators=(',',':')).replace('<',r'\u003c')
    (OUT/'index.html').write_text(template.replace('/*DATA*/',payload))
    print(len(data),'addresses,',len(RUST),'Rust,',len(reports),'profiles,',len(sets)-1,'sessions')
    print(len(sets['all']['inc']),'observed,',len(RUST.keys() & sets['all']['inc'].keys()),'Rust observed')
    print({k:s['total'] for k,s in samples.items()})
    print(OUT/'index.html')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--static-only',action='store_true',help='Ignore local spindumps')
    args=parser.parse_args()
    OUT.mkdir(parents=True,exist_ok=True)
    verify_ports()
    rows=generated()
    reports={} if args.static_only else dict(profiles())
    sets=collect(rows,reports)
    clusters(rows)
    export(rows,sets,reports)


if __name__=='__main__':
    main()
