"""Relink the iOS 10 test build with only a small launcher on the system partition."""
from pathlib import Path
import argparse
import plistlib
import shlex
import subprocess

from check_ios_build import platform
from check_renderer_dependencies import check_player
from check_target_build import verify_backend


def simulation_loop(source):
    # The lift has ten overlapping entries into this loop. Bypass the whole
    # graphics interval after game updates, including the Present at 45F7DF.
    start = 'L_0045F719:'
    end = '    /* cmp MEM32(edi + 0x944), ebx */ /* 0x0045F7E2:'
    pieces = source.split(start)
    if len(pieces)!=11:
        raise ValueError('Unexpected main loop entry count')
    for section in pieces[1:]:
        span, sep, _ = section.partition(end)
        if not sep or 'RECOMP_CALL(sub_00479200)' not in span or '0x0045F7DF: call' not in span:
            raise ValueError('Unexpected graphics interval')
    return ('extern int fo2SimulationOnly(void);\n' +
            source.replace(start,start+'\n    if (fo2SimulationOnly()) goto FO2_SIM_END;')
                  .replace(end,'FO2_SIM_END:\n'+end))


def leaf_check(source):
    marker = '    RECOMP_CALL(sub_00562BB0); /* 0x0057057F: call 0x562bb0 */'
    if source.count(marker) != 5:
        raise ValueError('Unexpected number of 57057F leaf sites')
    return source.replace(marker, """    {
        const int32_t *leafLo=(int32_t*)ADDR(esi), *leafHi=(int32_t*)ADDR(edx);
        const float *leafScale=(float*)ADDR(eax), *leafBasis=(float*)ADDR(MEM32(esp));
        const float *leafBounds=(float*)ADDR(MEM32(esp+4));
        int leafC=fo2LeafScalar(leafLo,leafHi,leafScale,leafBasis,leafBounds);
        int leafVec=fo2LeafNeon(leafLo,leafHi,leafScale,leafBasis,leafBounds);
#ifdef FO2_RUST_LEAF
        int leafRust=fo2_leaf_rust(leafLo,leafHi,leafScale,leafBasis,leafBounds);
        int leafSimd=fo2_leaf_rust_simd(leafLo,leafHi,leafScale,leafBasis,leafBounds);
#endif
        RECOMP_CALL(sub_00562BB0);
#ifdef FO2_RUST_LEAF
        fo2RustLeafAudit(eax,leafRust,leafSimd);
#endif
        fo2LeafAudit(eax,leafC,leafVec);
    }""")


def split(build, forest=False, observe=False, stream_cost=False, simulation=False, baked=False, limits=False, stages=False, effects=False, leaf=False, rust_leaf=False, rust_contact=False, rust_physics=False, discard=False, mask=False):
    discard = discard or mask
    effects = effects or discard
    leaf = leaf or rust_leaf
    stages = stages or effects
    limits = limits or stages
    baked = baked or limits
    out = build.parent / ('split-forest' if forest else 'split')
    if observe or stream_cost or simulation:
        if not forest:
            raise ValueError('Observation benchmark requires --forest')
        out = build.parent / ('split-stream-cost' if stream_cost else 'split-observe')
    if baked:
        if not forest:
            raise ValueError('Baked replay requires --forest')
        out = build.parent / ('split-effects' if effects else 'split-stages' if stages else 'split-limits' if limits else 'split-baked')
    if discard:
        out = build.parent / ('split-mask' if mask else 'split-discard')
    if simulation:
        out = build.parent / 'split-simulation'
    if leaf or rust_contact:
        if not forest:
            raise ValueError('Collision check requires --forest')
        out = build.parent / ('split-rust-contact' if rust_contact else 'split-rust-leaf' if rust_leaf else 'split-leaf-check')
    if rust_physics:
        if not forest:
            raise ValueError('Rust physics requires --forest')
        out = build.parent / 'split-rust-physics'
    out.mkdir(exist_ok=True)
    # Reuse the production link inputs, including the generated guest and VP3.
    commands = subprocess.check_output(['ninja', '-t', 'commands', 'FlatOut2'], cwd=build, text=True)
    link, = [shlex.split(line) for line in commands.splitlines() if ' -o FlatOut2.app/FlatOut2 ' in line]
    if link[:2] != [':', '&&'] or link[-2:] != ['&&', ':']:
        raise ValueError('Unexpected CMake link rule')
    args = link[2:-2]
    common = args[:args.index('-miphoneos-version-min=10.0')+1]
    args = [a for a in args if not a.startswith('-Wl,-map,') and a != 'sdl/libSDL2main.a']
    if observe or stream_cost or simulation:
        rule, = [shlex.split(line) for line in commands.splitlines() if line.endswith('/guest_runtime.cpp')]
        old = rule[rule.index('-o')+1]
        define = '-DFO2_STREAM_COST' if stream_cost else '-DFO2_OBSERVE_AB'
        if simulation:
            define = '-DFO2_SIMULATION_ONLY'
            unit, = [shlex.split(line) for line in commands.splitlines()
                     if ' -c ' in line and line.endswith('/observed/recomp_0004.c')]
            copy = out/'simulation.c'
            copy.write_text(simulation_loop(Path(unit[-1]).read_text()))
            loop = str(out/'simulation.o')
            args.insert(args.index('libfo2_guest.a'), loop)
            subprocess.run([*unit[:unit.index('-MD')], '-o', loop, '-c', copy], cwd=build, check=True)
        obj = str(out/'guest.o')
        args[args.index(old)] = obj
        subprocess.run([*rule[:rule.index('-MD')], define, '-o', obj, '-c', rule[-1]],
                       cwd=build, check=True)
    if leaf or rust_contact:
        rule, = [shlex.split(line) for line in commands.splitlines()
                 if ' -c ' in line and line.endswith('/collision/recomp_0022.c')]
        copy = out/('contact.c' if rust_contact else 'leaf.c')
        code = Path(rule[-1]).read_text()
        obj = str(copy.with_suffix('.o'))
        args.insert(args.index('libfo2_guest.a'), obj)
        header = Path(__file__).resolve().parents[1]/'runtime/guest/ipad4_leaf.h'
        rust_flags = ['-DFO2_LEAF_AUDIT']
        if rust_contact:
            from ipad4_contact import combined_call
            from ipad4_rust import physics_object
            copy.write_text(combined_call(code, 'fo2ClipMode == 3'))
            header = header.parent/'rust/contact.h'
            rust_flags = []
            args.insert(args.index('libfo2_guest.a'), str(physics_object(out, 'contact', ios=True)))
        else:
            copy.write_text(leaf_check(code))
        if rust_leaf:
            from ipad4_rust import leaf_object
            args.insert(args.index('libfo2_guest.a'), str(leaf_object(out, ios=True)))
            rust_flags.append('-DFO2_RUST_LEAF')
        subprocess.run([*rule[:rule.index('-MD')], *rust_flags, '-include', header,
                        '-o', obj, '-c', copy], cwd=build, check=True)
    if baked:
        flags = ['-DFO2_REPLAY_LIMITS'] if limits else []
        if stages:
            flags.append('-DFO2_SHADER_STAGES')
        if effects:
            flags.append('-DFO2_EFFECT_SPLIT')
        if discard:
            flags.append('-DFO2_DISCARD_SPLIT')
        if mask:
            flags.append('-DFO2_MASK_SPLIT')
        for name in ('drawable.mm', 'frontend.cpp', 'storage.cpp', 'gles_session.cpp'):
            rule, = [shlex.split(line) for line in commands.splitlines()
                     if ' -c ' in line and line.endswith('/gles2/' + name)]
            obj = str(out / (name + '.o'))
            args[args.index(rule[rule.index('-o')+1])] = obj
            subprocess.run([*rule[:rule.index('-MD')], '-DFO2_BAKED_REPLAY', *flags, '-o', obj,
                            '-c', rule[-1]], cwd=build, check=True)
    if rust_physics:
        from ipad4_player_rust import integrate
        integrate(build, out, commands, args)
    library = out / 'libFlatOut2.dylib'
    launcher = out / 'FlatOut2'
    args[args.index('-o')+1] = library
    entry = out / 'entry.cpp'
    entry.write_text('''#include <stdlib.h>
extern "C" {
int SDL_UIKitRunApp(int, char**, int (*)(int, char**));
int SDL_main(int, char**);
int fo2_main(int argc, char** argv) {
#ifdef FO2_FOREST_BOOT
    setenv("FO2_IPAD4_FOREST_BOOT","1",1);
#endif
    return SDL_UIKitRunApp(argc, argv, SDL_main); }
}
''')
    main = out / 'launcher.cpp'
    main.write_text('''extern "C" int fo2_main(int, char**);
int main(int argc, char** argv) { return fo2_main(argc, argv); }
''')
    if forest:
        args.append('-DFO2_FOREST_BOOT')
    subprocess.run([*args, '-dynamiclib', '-install_name', '/var/FO2GLES/libFlatOut2.dylib',
                    '-Wl,-exported_symbol,_fo2_main', entry], cwd=build, check=True)
    subprocess.run([*common, main, library, '-o', launcher], cwd=build, check=True)
    for binary in (launcher, library):
        if platform(binary, armv7=True, max_ios=10) != 2:
            raise ValueError(f'Expected an iOS device binary: {binary}')
    libs = check_player(library, require_symbols=False, allow_opengles=True)
    verify_backend('ipad4-player', '\n'.join(libs), subprocess.check_output(['nm', '-uj', library], text=True))
    if rust_physics:
        from ipad4_player_rust import verify_player
        verify_player(out)
    info = plistlib.loads((build / 'FlatOut2.app/Info.plist').read_bytes())
    info['CFBundleDisplayName'] = 'FO2 GLES'
    info['CFBundleURLTypes'] = [dict(CFBundleURLName=info['CFBundleIdentifier'],
                                     CFBundleURLSchemes=['fo2glesipad4'])]
    (out / 'Info.plist').write_bytes(plistlib.dumps(info))
    print(f'Unsigned iPad test launcher and library: {out}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--swift', action='store_true', help='Split the A6X player built with --swift')
    out = Path(__file__).resolve().parents[1] / 'work/ios/ipad4'
    parser.add_argument('--forest', action='store_true', help='Boot the isolated Forest 1 race directly')
    profile = parser.add_mutually_exclusive_group()
    profile.add_argument('--stream-cost', action='store_true', help='Measure stream comparisons and sample writes')
    profile.add_argument('--observe-ab', action='store_true', help='Instrument observeScene for a test race')
    profile.add_argument('--rust-physics', action='store_true', help='Compare C and Rust physics on Forest 1')
    profile.add_argument('--rust-contact-check', action='store_true', help='Audit Rust triangle contacts against the lift')
    profile.add_argument('--rust-leaf-check', action='store_true', help='Compare Rust and C leaf kernels against the lift')
    profile.add_argument('--leaf-check', action='store_true', help='Compare 562BB0 against scalar and NEON on Forest 1')
    profile.add_argument('--mask-split', action='store_true', help='Compare blended coverage with discard on Forest 1')
    profile.add_argument('--discard-split', action='store_true', help='Split discard by HUD, foliage and remaining draws with --stream-ab')
    profile.add_argument('--effect-split', action='store_true', help='Isolate five draw effects with --stream-ab')
    profile.add_argument('--shader-stages', action='store_true', help='Compare cumulative GLES materials with --stream-ab')
    profile.add_argument('--replay-limits', action='store_true', help='Compare four GLES variants with --stream-ab')
    profile.add_argument('--baked-replay', action='store_true', help='Benchmark prepared GLES calls with --stream-ab')
    profile.add_argument('--simulation-only', action='store_true', help='Bypass race graphics after warmup')
    options = parser.parse_args()
    if options.swift:
        out = out / 'swift'
    split(out / 'player', options.forest, options.observe_ab, options.stream_cost, options.simulation_only, options.baked_replay, options.replay_limits, options.shader_stages, options.effect_split, options.leaf_check, options.rust_leaf_check, options.rust_contact_check, options.rust_physics, options.discard_split, options.mask_split)
