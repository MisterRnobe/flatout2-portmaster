"""Check shared renderer portability from the repository root.

Run check_target_build.py first to verify the two build trees. All
selected profiles must compile, including legacy targets when supplied.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SHARED = ('guest/command_stream.cpp', 'guest/guest_runtime.cpp', 'guest/images.cpp',
          'guest/session.cpp', 'guest/geometry.cpp', 'guest/registers.cpp',
          'guest/state_input.cpp', 'render/command_consumer.cpp')
APPLE_HOST = ('host/ios_host.mm', 'host/main.cpp', 'host/ios_touch_layout.mm', 'host/ios_touch_icons.mm')
METAL = ('d3d9_metal/renderer.mm',) + tuple('d3d9_metal/' + unit + '.cpp' for unit in (
    'metal_geometry', 'metal_programs', 'metal_state', 'metal_scene', 'metal_pixels',
    'metal_pixel_input', 'metal_presentation', 'material_draw'))
APPLE = APPLE_HOST + METAL


# Imports that disappeared in the 5.1 no-Metal build. Pin these independently
# of the control build so losing a hook in both variants cannot pass.
GAME_HOOKS = {'_fo2_' + name for name in """
    bind_material capture_material describe_material display_caps display_count
    display_current display_format display_identity display_mode display_mode_count
    display_presentation display_samples effect_close effect_draw effect_open
    effect_registers effect_single flare_decision load_material material_registers
    material_textures mesh_begin mesh_end mesh_pass overlay_append overlay_flush
    release_material restore_material save_frame scene_mesh stunt_registers
    submit_range suspend_material upload_mip
""".split()}
GPU_API = re.compile(r'/(?:d3d9_metal|vulkan|Metal(?:FX|Kit)?|OpenGL(?:ES)?|GLES[23]?|EGL|GL)(?:/|\.framework/|\.h$)', re.I)


def check_shared_inputs(unit, paths):
    forbidden = sorted(str(path) for path in paths if GPU_API.search(str(path)))
    if forbidden:
        raise ValueError(f'{unit} includes GPU headers: {forbidden}')


def check_platform_inputs(target, unit, paths, imports):
    # UIKit brings in CoreVideo's GPU declarations even on ARMv7. Check
    # actual imports there, and forbid backend implementation headers.
    for path in paths:
        name = str(path)
        if re.search(r'/(?:vulkan|GLES[23]?|EGL|GL)/', name, re.I):
            raise ValueError(f'{unit} includes a foreign SDK: {path}')
        if re.search(r'ios1[0-5][.]', target) and re.search(r'/MetalFX(?:[.]framework)?/', name):
            raise ValueError(f'{unit} includes MetalFX on a legacy target')
        if target.startswith('armv7') and '/d3d9_metal/' in name:
            raise ValueError(f'{unit} includes Metal implementation on ARMv7')
    if target.startswith('armv7'):
        foreign = sorted(name for name in imports if re.search(r'Metal|MTL[A-Z]|^_vk[A-Z]', name))
        if foreign:
            raise ValueError(f'{unit} imports foreign graphics symbols: {foreign}')


def check_hooks(imports, control, shared):
    unused = GAME_HOOKS - imports
    if unused:
        raise ValueError(f'Generated guest no longer imports: {sorted(unused)}')
    required = GAME_HOOKS | (imports & control)
    missing = required - shared
    if missing:
        raise ValueError(f'Missing guest providers without Metal: {sorted(missing)}')
    return len(required)


def probe(dev, build, target, unit, metal, obj=None):
    sdk = dev / 'Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
    cc = dev / 'Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++'
    sdl = build / 'sdl'
    flags = [str(cc), '-target', target, '-isysroot', str(sdk), '-std=c++17',
             '-fsyntax-only', '-Werror=unguarded-availability-new', '-ferror-limit=0', '-include', 'runtime/host/macos_compat.h']
    for path in (sdl/'include-config-release', sdl/'include'):
        flags.extend(['-I'+str(path), '-I'+str(path/'SDL2')])
    for path in ('runtime/host', 'runtime/guest', 'runtime/native', 'work/ios/include',
                 'runtime/sdk/include/recomp32', 'runtime/sdk/include/win32hle',
                 'runtime/sdk/include', 'work/gen'):
        flags.append('-I'+path)
    flags.extend('-D'+name for name in (
        '_DARWIN_C_SOURCE', 'FO2_DIRECT_MODELS', 'RECOMP_TLS=__thread', 'RECOMP_TLS_STRUCT',
        'RECOMP_STRICT_ICALL', 'RECOMP_X87_WINDOW', 'FO2_IOS', 'FO2_NO_GRAPHICS_FIXTURES',
        'FO2_NATIVE_ONLY', 'FO2_PRODUCTION', 'FO2_STATIC_VP3', 'NFS_PARALLEL_GUEST',
        'NFS_R36S', 'FO2_RENDER_HOST', 'NFS_SDL_AUDIO'))
    if target.startswith('arm64'):
        flags.append('-DFO2_COMPACT_GUEST_MEMORY' if target == 'arm64-apple-ios12.0' else '-DNFS_FIXED_GUEST_BASE=0x7000000000ULL')
    if target.startswith('armv7'):
        flags.extend(('-DFO2_GLES2', '-DFO2_NO_CAR_PROBE'))
    if metal:
        flags.append('-DFO2_METAL')
    if unit.endswith('.mm'):
        flags.append('-fobjc-arc')
    with tempfile.TemporaryDirectory() as work:
        if not obj and target in ('armv7-apple-ios10.0', 'arm64-apple-ios12.0'):
            obj = Path(work)/'legacy.o'
        if obj:
            flags.remove('-fsyntax-only')
            flags.extend(['-c', '-o', str(obj)])
        dep = Path(work)/'probe.d'
        flags.extend(['-MD', '-MF', str(dep)])
        result = subprocess.run([*flags, 'runtime/'+unit], capture_output=True, text=True)
        if not result.returncode:
            paths = paths_for(dep)
            if unit in SHARED:
                check_shared_inputs(unit, paths)
            check_platform_inputs(target, unit, paths, symbols(obj, '-guj') if obj else ())
    errors = [line for line in result.stderr.splitlines() if 'error:' in line]
    if result.returncode and not errors:
        raise RuntimeError(result.stderr)
    return target, metal, unit, errors


def symbols(obj, option):
    return set(subprocess.check_output(['nm', '-C', option, obj], text=True).splitlines())


def paths_for(dep):
    return {Path(p).resolve() for p in shlex.split(dep.read_text().replace('\\\n', ' '))[1:]}


def inventory(directory):
    root = Path('runtime').resolve()
    guards = {}
    objects = {}
    backend = set()
    for dep in sorted(directory.rglob('*.d')):
        paths = paths_for(dep)
        sources = [p for p in paths if root in p.parents and p.suffix in ('.cpp', '.mm', '.c')]
        if not sources:
            continue
        if len(sources) != 1 or dep.stem != sources[0].stem or dep.stem in objects:
            raise ValueError(f'Ambiguous input {dep}')
        obj = dep.with_suffix('.o')
        if not obj.exists():
            raise ValueError(f'Missing {obj}')
        if sources[0].relative_to(root).as_posix() in SHARED:
            check_shared_inputs(dep.stem, paths)
        objects[dep.stem] = obj
        if sources[0].parent == root/'d3d9_metal':
            backend.add(dep.stem)
            continue
        for path in sorted(paths):
            if root not in path.parents or path in guards:
                continue
            hits = [i for i, line in enumerate(path.read_text().splitlines(), 1)
                    if re.match(r'\s*#\s*(?:if|ifdef|ifndef|elif)\b.*\bFO2_METAL\b', line)]
            guards[path] = hits
    required = {'renderer', 'main'} | {Path(unit).stem for unit in SHARED}
    if required - objects.keys():
        raise ValueError(f'Incomplete object tree: {required - objects.keys()}')
    print('runtime units', len(objects), 'backend units', len(backend))
    print('FO2_METAL directives', sum(map(len, guards.values())), 'files', sum(map(bool, guards.values())))
    for path, hits in sorted(guards.items()):
        if hits:
            print(path.relative_to(root), *hits)
    gated = [str(path.relative_to(root)) for path, hits in guards.items() if hits]
    if gated:
        raise ValueError(f'Metal guards outside the backend: {sorted(gated)}')
    definitions = {name: symbols(objects[name], '-gUj') for name in sorted(backend)}
    references = 0
    for caller in sorted(objects.keys() - backend):
        uses = symbols(objects[caller], '-guj')
        # Check imports even if a stale implementation moved to a different
        # object. The platform host can still use its own SDK directly.
        direct = sorted(symbol for symbol in uses if re.search(
            r'fo2Metal|fo2PreviewScene|requestMetal|checkMetal|fo2CheckMetal|fo2metal::', symbol))
        if direct:
            raise ValueError(f'{caller} imports backend-specific controls: {direct}')
        for provider, exports in definitions.items():
            shared = uses & exports
            if shared:
                references += len(shared)
                print('reference', caller, provider, len(shared))
                for symbol in sorted(shared):
                    print('   ', symbol)
    print('Caller/provider/symbol matches', references)


def compare_hooks(dev, build):
    with tempfile.TemporaryDirectory() as tmp:
        exports = []
        for metal in (True, False):
            obj = Path(tmp)/'guest_runtime.o'
            errors = probe(dev, build, 'arm64-apple-ios17.0', 'guest/guest_runtime.cpp', metal, obj)[3]
            if errors:
                raise RuntimeError(errors[0])
            exports.append(symbols(obj, '-gUj'))
        generated = build/'build/fo2_guest.build/Release-iphoneos/Objects-normal/arm64'
        units = sorted(generated.glob('recomp_*.o'))
        if len(units) != 43:
            raise ValueError(f'Expected 43 generated units, found {len(units)}')
        uses = set().union(*(symbols(unit, '-guj') for unit in units))
        count = check_hooks(uses, *exports)
        print('Generated imports retained without Metal', count, 'including', len(GAME_HOOKS), 'from stage 5.1')


def check_metal_profile(dev, target, expected):
    sdk = dev / 'Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
    cc = dev / 'Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++'
    source = f"""#include "runtime/d3d9_metal/device_profile.h"
static_assert(fo2metal::profile == fo2render::RenderProfile::{expected});
"""
    subprocess.run([cc, '-target', target, '-isysroot', sdk, '-DFO2_IOS', '-std=c++17',
                    '-fsyntax-only', '-x', 'c++', '-'], input=source, text=True, check=True)
    print('Deployment profile', target, expected, 'passed')


def check_armv7(dev, build):
    """Check the existing iOS lift with a dynamic guest base and 32-bit pointers."""
    sdk = dev / 'Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
    tools = dev / 'Toolchains/XcodeDefault.xctoolchain/usr/bin'
    flags = ['-target', 'armv7-apple-ios10.0', '-isysroot', str(sdk), '-fsyntax-only']
    layout = """#include "runtime/guest/guest_heap.h"
static_assert(sizeof(void*) == 4);
static_assert(GuestMemory::size == (768ULL << 20));
static_assert(GuestHeaps::secondArena + GuestHeaps::secondArenaSize == GuestMemory::virtualAllocBase);
static_assert(GuestMemory::virtualAllocEnd == GuestMemory::size);
static_assert(GuestHeaps::containsThunkAddress(GuestHeaps::secondArena));
static_assert(!GuestHeaps::containsThunkAddress(GuestMemory::virtualAllocBase));
"""
    subprocess.run([tools/'clang++', *flags, '-std=c++17', '-x', 'c++', '-'],
                   input=layout, text=True, check=True)
    # Verify the generated ADDR macro still loads the dynamic base.
    with tempfile.TemporaryDirectory() as work:
        obj = Path(work)/'address.o'
        source = """#include "runtime/guest/arm64_guest.h"
uintptr_t translated(uint32_t address) { return ADDR(address); }
"""
        subprocess.run([tools/'clang', *flags[:-1], '-Iwork/ios/include', '-Iwork/gen',
                        '-Iruntime/sdk/include/recomp32', '-DRECOMP_TLS=__thread', '-DRECOMP_TLS_STRUCT',
                        '-c', '-o', obj, '-x', 'c', '-'], input=source, text=True, check=True)
        if '_g_mem_base' not in symbols(obj, '-guj'):
            raise ValueError('ARMv7 guest lost dynamic address translation')
    print('ARMv7 dynamic memory layout passed')
    subprocess.run([tools/'clang++', *flags, '-std=c++17', 'tests/render_profiles_check.cpp'],
                   check=True)
    print('ARMv7 render profile syntax passed')
    directory = build/'build/fo2_guest.build/Release-iphoneos/Objects-normal/arm64'
    deps = sorted(directory.glob('recomp_*.d'))
    if len(deps) != 43:
        raise ValueError(f'Expected 43 guest dependency files, found {len(deps)}')

    def check(job):
        dep, target = job
        flags = ['-target', target, '-isysroot', str(sdk), '-fsyntax-only']
        unit, = [p for p in paths_for(dep) if p.name == dep.stem+'.c']
        defines = ['FO2_DIRECT_MODELS', 'RECOMP_TLS=__thread', 'RECOMP_TLS_STRUCT',
                   'RECOMP_STRICT_ICALL', 'RECOMP_X87_WINDOW', 'RECOMP_LOCAL_REGS',
                   'RECOMP_MEM_QUAL=', 'NFS_X87_LOCAL', 'FO2_STATE_HOOKS=1', 'NFS_X87_LW']
        if target.startswith('arm64'):
            defines.append('FO2_COMPACT_GUEST_MEMORY' if target == 'arm64-apple-ios12.0' else 'NFS_FIXED_GUEST_BASE=0x7000000000ULL')
        if dep.stem in ('recomp_0010', 'recomp_0020', 'recomp_0022', 'recomp_0023'):
            defines.append('FO2_RT_SCENE_OBSERVER=1')
        if dep.stem in ('recomp_0023', 'recomp_0024'):
            defines.append('FO2_SPRITE_BATCHES=1')
        result = subprocess.run([tools/'clang', *flags, '-w', '-fwrapv', '-fexceptions',
                                 '-include', 'runtime/guest/arm64_guest.h', '-Iwork/ios/include',
                                 '-Iruntime/sdk/include/recomp32', '-Iwork/gen',
                                 *('-D'+name for name in defines), unit], text=True, capture_output=True)
        if result.returncode:
            return unit.name + ': ' + result.stderr[:500]

    for target in ('armv7-apple-ios10.0', 'arm64-apple-ios12.0'):
        with ThreadPoolExecutor(max_workers=4) as pool:
            failures = list(filter(None, pool.map(check, [(dep, target) for dep in deps])))
        print('Generated C syntax', target, len(deps)-len(failures), '/', len(deps))
        if failures:
            raise SystemExit('\n'.join(failures))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ios', type=Path)
    parser.add_argument('--legacy', type=Path, help='Legacy Xcode Contents/Developer')
    parser.add_argument('--macos', type=Path, help='Standalone macOS player directory')
    parser.add_argument('--details', action='store_true')
    args = parser.parse_args()
    current = Path(subprocess.check_output(['xcode-select', '-p'], text=True).strip())
    if not Path('runtime/guest/guest_runtime.cpp').is_file():
        parser.error('Run from the repository root')
    if args.macos:
        print('macOS')
        inventory(args.macos/'obj')
    print('iOS')
    inventory(args.ios/'build/FlatOut2.build/Release-iphoneos/Objects-normal/arm64')
    compare_hooks(current, args.ios)
    check_metal_profile(current, 'arm64-apple-ios17.0', 'ModernMetal')
    if args.legacy:
        check_metal_profile(args.legacy, 'arm64-apple-ios12.0', 'LegacyMetal')
        check_armv7(args.legacy, args.ios)
    profiles = [(current, 'arm64-apple-ios17.0', True, SHARED + APPLE),
                (current, 'arm64-apple-ios17.0', False, SHARED)]
    if args.legacy:
        profiles.extend([(args.legacy, 'arm64-apple-ios12.0', True, SHARED + APPLE),
                         (args.legacy, 'armv7-apple-ios10.0', False, SHARED + APPLE_HOST)])
    with ThreadPoolExecutor(max_workers=4) as pool:
        jobs = [pool.submit(probe, dev, args.ios, target, unit, metal)
                for dev, target, metal, units in profiles for unit in units]
        baseline = []
        for job in jobs:
            target, metal, unit, errors = job.result()
            if errors:
                baseline.append(target + (' metal ' if metal else ' no-metal ') + unit)
            print(target, 'metal' if metal else 'no-metal', unit, len(errors), *errors[:1])
            if args.details:
                for error in errors[1:]:
                    print('   ', error)
        if baseline:
            raise SystemExit('Broken iOS profiles: '+', '.join(baseline))


if __name__ == '__main__':
    main()
