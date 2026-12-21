#!/usr/bin/env python3
"""Build the lifted game with native Metal for Apple Silicon."""
import concurrent.futures, os, subprocess, sys, shutil
from pathlib import Path
from refresh_guest_hooks import REFERENCE_UNITS, STATE_UNITS, SURFACE_UNITS, refresh as refresh_guest_hooks
root=Path(__file__).resolve().parent.parent
os.chdir(root)
import argparse
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--renderer',choices=['metal'],help=argparse.SUPPRESS)
parser.add_argument('--production',action='store_true',help='Build the player-facing Metal executable')
parser.add_argument('--host-only',action='store_true')
parser.add_argument('--graphics-sites',action='store_true',help='Build a separate instrumented production binary for graphics_sites.py')
parser.add_argument('--sanitize-address',action='store_true',help='Build an isolated Metal host memory diagnostic executable')
parser.add_argument('--astc', action='store_true', help='Cook ASTC 4x4 texture variants')
parser.add_argument('--content-max-side',type=int,default=128,help='Largest prepared RGBA mip side, 0 to omit pixels')
assets=parser.add_mutually_exclusive_group()
assets.add_argument('--prepare-content',type=Path,metavar='GAMEDATA',
                    help='Compile local effects, native materials, texture levels and model streams')
assets.add_argument('--prepare-effects',type=Path,metavar='GAMEDATA',
                    help='Override the gamedata directory for the required material pack')
parser.add_argument('--player-dir', type=Path, help='Clean production player only, using existing prepared packs')
args=parser.parse_args()
if args.player_dir:
    if not args.production or args.host_only or args.graphics_sites or args.sanitize_address or args.prepare_content or args.prepare_effects or args.astc:
        parser.error('--player-dir requires a standalone --production build')
    args.player_dir=args.player_dir.resolve()
    args.player_dir.mkdir(parents=True,exist_ok=False)
if args.graphics_sites and (not args.production or args.sanitize_address or args.host_only):
    parser.error('--graphics-sites requires --production and a dedicated guest build')
guestbase='0x200000000000ULL' if args.sanitize_address else '0x10000000000ULL'
guestobj=root/'work/metal/obj-asan-guest' if args.sanitize_address else root/'work/macos/obj'
if args.production and args.sanitize_address: parser.error('--production requires the regular Metal renderer')
out=root/'work/macos'; obj=root/'work/metal/obj'
if args.production: obj=root/'work/production/obj'
if args.sanitize_address: obj=root/'work/metal/obj-asan'
if args.player_dir:
    obj=args.player_dir/'obj'
    guestobj=obj/'guest'
rt=root/'runtime';sdk=rt/'sdk/include';mojo=root/'third_party/mojoshader';gen=root/'work/gen'
cc=os.environ.get('CC','/opt/homebrew/opt/llvm/bin/clang'); cxx=os.environ.get('CXX','/opt/homebrew/opt/llvm/bin/clang++')
common=['-arch','arm64','-mmacosx-version-min=13.0','-O2','-DNDEBUG','-D_DARWIN_C_SOURCE','-fno-strict-aliasing','-ffp-contract=off','-include',str(rt/'host/macos_compat.h')]
if args.sanitize_address: common += ['-O1','-g','-fno-omit-frame-pointer','-fno-optimize-sibling-calls','-fsanitize=address','-DFO2_ADDRESS_SANITIZER=1']
mojodef=['-DSUPPORT_PROFILE_'+x+'=0' for x in ['ARB1','ARB1_NV','HLSL','D3D','BYTECODE','SPIRV','GLSPIRV']]+['-DMOJOSHADER_DEPTH_CLIPPING','-DMOJOSHADER_FLIP_RENDERTARGET']
def inc(paths):return ['-I'+str(p) for p in paths]
def defs(names):return ['-D'+s for s in names]
mojodef+=['-DSUPPORT_PROFILE_METAL=1']+['-DSUPPORT_PROFILE_'+x+'=0' for x in ['GLSL','GLSL120','GLSLES','GLSLES3']]
appdef=defs(['RECOMP_TLS=__thread','RECOMP_TLS_STRUCT','NFS_PARALLEL_GUEST','NFS_FIXED_GUEST_BASE='+guestbase,'NFS_R36S','FO2_OFFCAMERA_SCENE','FO2_RENDER_HOST','NFS_SDL_AUDIO','RECOMP_STRICT_ICALL','RECOMP_X87_WINDOW'])
appinc=inc([rt/'host',rt/'guest',rt/'native',out/'include',sdk/'recomp32',sdk/'win32hle','/opt/homebrew/include','/opt/homebrew/include/SDL2',sdk,gen])
if args.production:
    appdef+=defs(['FO2_PRODUCTION','FO2_NATIVE_ONLY'])
else:
    appdef+=mojodef
    appinc+=inc([mojo])
units=[]
for src in ['host/main.cpp','host/thread_stats.cpp','host/frame_stats.cpp','host/display.cpp','guest/session.cpp','guest/images.cpp','guest/geometry.cpp','guest/state_input.cpp','guest/registers.cpp','guest/guest_runtime.cpp','guest/command_stream.cpp','render/command_consumer.cpp','native/port_native.c','native/fo2_video.c']:
    units.append((rt/src,appdef+appinc))
for src in ['d3d9_metal/metal_fixtures.cpp','d3d9_metal/metal_presentation.cpp','d3d9_metal/metal_pixels.cpp','d3d9_metal/metal_pixel_input.cpp','d3d9_metal/metal_geometry.cpp','d3d9_metal/metal_programs.cpp','d3d9_metal/metal_state.cpp','d3d9_metal/metal_scene.cpp','d3d9_metal/material_draw.cpp','d3d9_metal/renderer.mm','d3d9_metal/checks.cpp']:
    units.append((rt/src,appdef+appinc+(['-fobjc-arc'] if src.endswith('.mm') else [])))
if not args.production:
    units.append((rt/'d3d9_metal/shaders.cpp',appdef+appinc))
    for src in ['mojoshader.c','mojoshader_common.c','profiles/mojoshader_profile_common.c','profiles/mojoshader_profile_metal.c']:
        units.append((mojo/src,mojodef+inc([mojo])))
guestflags=defs(['NFS_FIXED_GUEST_BASE='+guestbase,'RECOMP_TLS=__thread','RECOMP_TLS_STRUCT','RECOMP_STRICT_ICALL','RECOMP_LOCAL_REGS','RECOMP_X87_WINDOW','RECOMP_MEM_QUAL=','NFS_X87_LOCAL','NFS_X87_LW'])+['-fno-math-errno','-fno-stack-protector','-w','-fwrapv','-fexceptions','-g0','-fvisibility=hidden','-include',str(rt/'guest/arm64_guest.h')]+inc([out/'include',sdk/'recomp32',gen])
guest_sources=sorted(gen.glob('*recomp_*.c'))
if args.graphics_sites:
    obj=guestobj=root/'work/graphics-sites/obj'
    guestflags+=['-include',str(rt/'guest/graphics_sites.h')]
    units=[(src,flags+['-DFO2_GRAPHICS_SITES']) for src,flags in units]
if not guest_sources:
    raise SystemExit('Run scripts/lift_macos.py to generate the guest sources first')
refreshed_units=refresh_guest_hooks(gen)
reuse_guest=args.host_only and not args.sanitize_address
guest_objects=[]
if reuse_guest:
    # Observer changes must also reach incremental builds.
    refreshed_units=list(refreshed_units)
    for unit in guest_sources:
        if unit.stem in ('recomp_0005','recomp_0010','recomp_0020','recomp_0021','recomp_0022','recomp_0023') and unit not in refreshed_units:
            refreshed_units.append(unit)
    # Recompile refreshed hooks and reuse the other guest objects.
    guest_objects=[guestobj/(p.stem+'.o') for p in guest_sources if p not in refreshed_units]
    if any(not p.is_file() for p in guest_objects):
        raise SystemExit('Run scripts/build_macos.py once before using --host-only')
    guest_sources=refreshed_units
# D3DX is cold shader/compiler code; keep its x87 stack global rather than
# applying local-window guesses across the recovered alias boundaries.
units += [(p,[f for f in guestflags if f != '-DNFS_X87_LW']+['-DNFS_NATIVE_TAIL'] if p.name.startswith('d3dx_') else guestflags) for p in guest_sources]
# Keep the offline compiler's lifted module and legacy sampler setter
# out of both players. Compile the two affected objects separately.
runtime=rt/'guest/guest_runtime.cpp'
compiler_sources={runtime,rt/'guest/command_stream.cpp'}
units += [(src,flags+['-DFO2_D3DX_LIFTED']) for src,flags in units if src in compiler_sources]
# The reference and effects binaries keep the lifted constructor and its
# BFS callbacks. Replace all three objects together for the direct player.
direct_objects = {}
if args.production:
    for src, flags in list(units):
        if src in (gen/'recomp_0021.c', gen/'recomp_0023.c', runtime) and '-DFO2_D3DX_LIFTED' not in flags:
            original = (guestobj if src.parent==gen else obj)/(src.stem+'.o')
            direct_objects[original] = obj/'models'/original.name
            units.append((src, flags+['-DFO2_DIRECT_MODELS']))
    if len(direct_objects)!=3:
        raise RuntimeError('Missing FAC1 model input')
fixtures={'checks','metal_fixtures'}
clean_units={'main','command_stream'}
if args.player_dir:
    units=[(src,flags+['-DFO2_NO_GRAPHICS_FIXTURES']) for src,flags in units
           if src.stem not in fixtures and not src.name.startswith('d3dx_') and '-DFO2_D3DX_LIFTED' not in flags
           and ('-DFO2_DIRECT_MODELS' in flags or src not in (runtime,gen/'recomp_0021.c',gen/'recomp_0023.c'))]
elif args.production:
    units += [(src,flags+['-DFO2_NO_GRAPHICS_FIXTURES']) for src,flags in units
              if src.stem in clean_units and '-DFO2_D3DX_LIFTED' not in flags]
def compile_unit(unit):
    src,flags=unit
    unitobj=guestobj if src.parent==gen else obj
    if '-DFO2_D3DX_LIFTED' in flags: unitobj=obj/'effects'
    direct = '-DFO2_DIRECT_MODELS' in flags
    if direct: unitobj=obj/'models'
    if not args.player_dir and '-DFO2_NO_GRAPHICS_FIXTURES' in flags: unitobj=obj/'clean'
    model_unit = direct and src.name=='recomp_0023.c'
    unitobj.mkdir(parents=True,exist_ok=True);dest=unitobj/(src.stem+'.o'); log=unitobj/(src.stem+'.log')
    # Only the offline compiler's lifted DLL needs descriptor-based calls.
    if src.parent==gen and src.name.startswith('d3dx_'):
        flags=flags+['-DFO2_D3DX_LIFTED']
    if src.parent==gen and src.name in (STATE_UNITS | REFERENCE_UNITS | SURFACE_UNITS):
        flags=flags+['-DFO2_STATE_HOOKS=1']
    if src.parent==gen and src.stem=='recomp_0005':
        flags=flags+['-DFO2_RESET_AUDIT=1']
    if src.parent==gen and src.stem in ('recomp_0023','recomp_0024'):
        flags=flags+['-DFO2_SPRITE_BATCHES=1']
    if src.parent==gen and src.stem in ('recomp_0010','recomp_0020','recomp_0022','recomp_0023'):
        flags=flags+['-DFO2_RT_SCENE_OBSERVER=1']
    deps=[src,Path(__file__),rt/'guest/arm64_guest.h',rt/'guest/graphics_descriptor.h',rt/'host/macos_compat.h',*list((out/'include').glob('*.h')),*list(gen.glob('*.h'))]
    # Host headers change often during porting; generated sources are stable between lifts.
    material_unit = src.parent == gen and src.name == 'recomp_0024.c'
    if src.stem in ('recomp_0023','recomp_0024'): deps.extend([rt/'guest/sampler_submission.h',rt/'guest/raster_submission.h'])
    if model_unit: deps.append(root/'scripts/model_calls.py')
    if material_unit: deps.append(root/'scripts/material_calls.py')
    if args.graphics_sites: deps.append(rt/'guest/graphics_sites.h')
    if src.parent==gen and dest.exists() and dest.stat().st_mtime>max(p.stat().st_mtime for p in deps): return dest
    compile_src=src
    if model_unit:
        from model_calls import direct_model_calls
        compile_src=unitobj/'recomp_0023_models.c'
        compile_src.write_text(direct_model_calls(src.read_text()))
    if material_unit:
        # Keep the shared lift unchanged for iOS.
        from material_calls import direct_material_calls
        compile_src=unitobj/'recomp_0024_materials.c'
        compile_src.write_text(direct_material_calls(src.read_text()))
    if args.player_dir:
        flags=flags+['-MD','-MF',str(dest.with_suffix('.d'))]
    cpp=src.suffix in ('.cpp','.mm')
    with log.open('w') as f:
        result=subprocess.run([cxx if cpp else cc,*(common if src.parent!=gen else [f for f in common if f not in ['-fsanitize=address','-DFO2_ADDRESS_SANITIZER=1']]),*(['-std=c++17'] if cpp else []),*flags,'-c',str(compile_src),'-o',str(dest)+'.tmp'],stdout=f,stderr=f)
    if result.returncode:
        print(log.read_text()[-10000:],file=sys.stderr,flush=True)
        raise RuntimeError('compile failed: '+str(src))
    Path(str(dest)+'.tmp').replace(dest)
    print('CC '+src.name,flush=True);return dest
with concurrent.futures.ThreadPoolExecutor(max_workers=int(os.environ.get('JOBS','6'))) as pool:
    objects=list(pool.map(compile_unit,units))
if reuse_guest:
    objects+=guest_objects
binary=root/'work/metal/fo2-metal'
if args.production: binary=root/'work/production/fo2'
if args.graphics_sites: binary=root/'work/graphics-sites/fo2'
if args.sanitize_address: binary=root/'work/metal/fo2-metal-asan'
if args.player_dir: binary=args.player_dir/'fo2'
sdl=root/'work/portable-sdk/lib/libSDL2-2.0.0.dylib'
sdlflags=[str(sdl),'-Wl,-rpath,'+str(sdl.parent)] if sdl.exists() else ['-L/opt/homebrew/lib','-lSDL2']
libs=['-lz','-framework','Metal','-framework','MetalFX','-framework','Foundation','-framework','QuartzCore']
def link(target, inputs):
    subprocess.run([cxx,'-arch','arm64','-mmacosx-version-min=13.0',*(['-fsanitize=address'] if args.sanitize_address else []),*(['-Wl,-map,'+str(target)+'.map'] if args.player_dir else []),*map(str,inputs),*sdlflags,*libs,'-Wl,-rpath,@executable_path/lib','-Wl,-rpath,'+str(out/'lib'),'-o',str(target)],check=True)
    subprocess.run(['codesign','--force','--sign','-',str(target)],check=True)

if args.player_dir:
    link(binary, objects)
    for pack in ('fo2-materials.bin','fo2-content.bin'):
        shutil.copy2(root/'work/production'/pack,binary.parent/pack)
else:
    compiler=binary.with_name(binary.name+'-effects')
    reference=[o for o in objects if o.parent != obj/'clean' and o not in direct_objects.values()]
    player_only={obj/(src.stem+'.o') for src in compiler_sources}
    link(compiler, [o for o in reference if o not in player_only])
    player=[o for o in reference if o.parent != obj/'effects' and not o.name.startswith('d3dx_')]
    if direct_objects:
        link(binary.with_name(binary.name+'-model-reference'), player)
        player=[direct_objects.get(o,o) for o in player]
    if args.production:
        link(binary.with_name(binary.name+'-diagnostics'),player)
        player=[obj/'clean'/o.name if o.stem in clean_units else o for o in player if o.stem not in fixtures]
    link(binary,player)
(binary.parent/'lib').mkdir(exist_ok=True)
for name in ['libavcodec.62.dylib','libavutil.60.dylib']:
    source=out/'lib'/name
    if source.exists():shutil.copy2(source,binary.parent/'lib'/name)
print('Built '+str(binary))
if args.player_dir:
    from check_renderer_dependencies import check_player
    check_player(binary)
    sys.exit(0)
from prepare_content import prepare_player
prepare_player(binary, (args.prepare_content or args.prepare_effects or root/"gamedata").resolve(),
               args.content_max_side, astc=args.astc)
