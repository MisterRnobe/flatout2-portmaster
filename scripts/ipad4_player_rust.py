"""Opt-in replacements for the Forest player. Leave production objects untouched."""
from pathlib import Path
import shlex
import subprocess
from ipad4_world import VEHICLE_KERNELS, physics_object, ROOT


def integrate(build, out, commands, args):
    units = {
        'collision/recomp_0001.c': [(3, '0042BCC0')],
        'packed/recomp_0003.c': [(2, '0044E0F0')],
        'collision/recomp_0022.c': [(0, '00570040'), (1, '00573780')],
        'guest_runtime.cpp': [], 'ios_host.mm': [], 'gles_session.cpp': [],
    }
    for suffix, hooks in units.items():
        rule, = [shlex.split(line) for line in commands.splitlines()
                 if ' -c ' in line and line.endswith('/'+suffix)]
        src = Path(rule[-1])
        obj = str(out/(src.stem+'.o'))
        flags = [*rule[:rule.index('-MD')], '-DFO2_RUST_PHYSICS']
        if hooks:
            code = src.read_text()
            for index, name in hooks:
                entry = f'void sub_{name}(void) {{'
                if code.count(entry) != 1:
                    raise ValueError(f'Unexpected entry {name}')
                code = code.replace(entry, f'static void lift_{name}(void) {{')
                code += ('\nextern void fo2RustDispatch(unsigned, void (*)(void));\n'
                         f'{entry} fo2RustDispatch({index}, lift_{name}); }}\n')
            src = out/src.name
            src.write_text(code)
            args.insert(args.index('libfo2_guest.a'), obj)
            guest_flags = flags[:flags.index('-include') + 2]
        else:
            args[args.index(rule[rule.index('-o')+1])] = obj
        subprocess.run([*flags, '-o', obj, '-c', src], cwd=build, check=True)
    bridge = out/'bridge.o'
    subprocess.run([*guest_flags, '-o', bridge, '-x', 'c', '-c', ROOT/'runtime/guest/rust/player.c'],
                   cwd=build, check=True)
    cache = build.parent/'rust-tree-ios/tree/rust/target'
    objects = [physics_object(out/k, k, True, target_dir=cache) for k in VEHICLE_KERNELS]
    pos = args.index('libfo2_guest.a')
    args[pos:pos] = map(str, [bridge, *objects])
    args.append('-Wl,-map,'+str(out/'physics.map'))


def verify_player(out):
    from shutil import copyfile
    live = (out/'physics.map').read_text(errors='replace').split('# Dead Stripped Symbols:')[0]
    names = {line.split()[-1] for line in live.splitlines() if line.startswith('0x')}
    for name in ('fo2RustDispatch', 'fo2RustReport', 'query_terrain_contacts',
                 'step_rigid_bodies', 'update_tire_forces', 'update_wheel_suspension'):
        if '_'+name not in names:
            raise ValueError(f'Missing live symbol {name}')
    for name in ('ipad4_race.sh','ipad4_physics_series.sh'):
        copyfile(ROOT/'scripts'/name, out/name)
