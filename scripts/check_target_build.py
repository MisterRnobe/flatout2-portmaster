"""Audit a clean Apple player or an isolated transfer probe. No device claims."""
import argparse
import json
import plistlib
from functools import lru_cache
from pathlib import Path
import re
import shlex
import subprocess

from check_renderer_dependencies import check_player, check_guest_routes, LEGACY_SYMBOLS
from graphics_sites import HOOK

# Backend, Mach-O architecture, platform, deployment floor, player vs probe.
TARGETS = {
    'macos': ('metal', 'arm64', 'MACOS', '13.0', True),
    'iphone15': ('metal', 'arm64', 'IOS', '17.0', True),
    'iphone6-player': ('metal', 'arm64', 'IOS', '12.0', True),
    'iphone6': ('metal', 'arm64', 'IOS', '12.0', False),
    'ipad4': ('gles', 'armv7', 'IOS', '10.0', False),
    'ipad4-player': ('gles', 'armv7', 'IOS', '10.0', True),
    'vulkan-host': ('vulkan', 'arm64', 'MACOS', None, False),
}
API = {
    'metal': re.compile(r'/(?:Metal(?:Kit|FX)?\.framework|Metal/)|\bMTLCreateSystemDefaultDevice|_MTLCreateSystemDefaultDevice', re.I),
    'gles': re.compile(r'/(?:OpenGLES?\.framework|OpenGL\.framework|GLES[23]?/|lib(?:EGL|GLES|GL\.)|EGL/)|_glClear\b', re.I),
    'vulkan': re.compile(r'/(?:libvulkan|vulkan/|MoltenVK)|_vkCreateInstance', re.I),
}
COMPAT = re.compile(r'/(?:compat/[^/]+|d3d9_bridge\.\w+|backend_compat\.h|graphics_(?:abi|handles)\.h|d3d9_(?:render_thread|locks)\.inc|d3d9_inventory\.h|fo2_msvcrt\.inc|command_checks\.inc|fixture_registry\.inc|texture_interfaces\.h)$')
OFFLINE = re.compile(r'(?:^|[/ (])(?:d3dx_|mojoshader|effects/|graphics_descriptor\.h|d3d9_dispatch\.inc|shaders\.o)', re.I)
GENERATED = re.compile(r'recomp_(\d{4}|dispatch|imports)(?:_models|_materials)?\.c$')


def verify_backend(target, libraries, inputs):
    backend = TARGETS[target][0]
    linked = {name for name, pattern in API.items() if pattern.search(libraries)}
    extra = {name for name, pattern in API.items() if name != backend and pattern.search(inputs)}
    if linked != {backend} or extra:
        raise ValueError(f'{target} needs {backend}, linked {sorted(linked)}, foreign inputs {sorted(extra)}')
    if target in ('iphone6', 'iphone6-player') and 'MetalFX' in inputs + libraries:
        raise ValueError('MetalFX is unavailable on iPhone 6')


def check_source(path):
    text = path.read_text()
    if HOOK.search(text) or re.search(r'sub_005ffa(?:80|86|8c|92)|0x0*8da78[48][ul]*\b|d3d\w*\.dll!', text.lower()):
        raise ValueError(f'Legacy graphics call or import in {path}')
    return text.count('FO2_SLOT(')


@lru_cache(maxsize=16384)
def canonical(path):
    return str(Path(path).resolve())


def object_file(dep):
    return dep.with_suffix('' if dep.name.endswith('.o.d') else '.o')


def provider_edges(deps):
    """Report callers outside the two objects to be removed together."""
    objects = [object_file(p) for p in deps]
    def symbols(obj, option):
        return set(subprocess.check_output(['nm', option, obj], text=True).splitlines())
    old = {'d3d9_bridge.o', 'metal_adapter.o'}
    providers = {obj.name: symbols(obj, '-gUj') for obj in objects if obj.name in old}
    refs = {}
    if providers:
        for obj in objects:
            if obj.name in old:
                continue
            undefined = symbols(obj, '-guj')
            for provider, exports in providers.items():
                shared = sorted(undefined & exports)
                if shared:
                    refs[obj.name+' -> '+provider] = shared
    return refs


def check_ipad_bundle(app):
    from check_content import check
    from check_ios_build import check_materials
    from ios_game_files import game_files

    info = plistlib.loads((app / 'Info.plist').read_bytes())
    expected = dict(CFBundleExecutable='FlatOut2', CFBundlePackageType='APPL',
                    MinimumOSVersion='10.0', UIDeviceFamily=[2], LSRequiresIPhoneOS=True,
                    CFBundleSupportedPlatforms=['iPhoneOS'])
    for key, value in expected.items():
        if info.get(key) != value:
            raise ValueError(f'Invalid iPad bundle field {key}')
    if not re.fullmatch(r'[A-Za-z0-9-]+(?:[.][A-Za-z0-9-]+)+', info['CFBundleIdentifier']):
        raise ValueError('Invalid iPad bundle identifier')
    if set(info['UIRequiredDeviceCapabilities']) != {'armv7', 'opengles-2'}:
        raise ValueError('Invalid iPad capabilities')
    if any(p.is_symlink() or p.suffix.lower() == '.dll' for p in app.rglob('*')):
        raise ValueError('Unexpected symlink or DLL in app')
    locales = info['CFBundleLocalizations']
    for lang in locales:
        path = Path(lang + '.lproj') / 'Localizable.strings'
        if (app / path).read_bytes() != (Path(__file__).resolve().parents[1] / 'ios/Resources' / path).read_bytes():
            raise ValueError(f'Stale localization {lang}')
    for name in ('Port-license.txt', 'SDL2-license.txt', 'FFmpeg-license.txt', 'THIRD_PARTY_NOTICES.md'):
        if not (app / 'licenses' / name).stat().st_size:
            raise ValueError(f'Empty license {name}')
    data = app / 'gamedata'
    files = set(game_files(data)) | {'fo2-materials.bin', 'fo2-content.bin'}
    if {p.name for p in data.iterdir()} != files:
        raise ValueError('Unexpected game files')
    materials = check_materials(app, app.parent.parent / 'fo2-materials.bin')
    records, surfaces = check(data / 'fo2-content.bin')
    return dict(locales=locales, materials=materials, records=records, surfaces=surfaces,
                assets={name: (data / name).stat().st_size for name in sorted(files)})


def audit(target, directory):
    backend, arch, platform, minimum, player = TARGETS[target]
    root = directory.resolve()
    ninja = target == 'ipad4-player' and (root / 'build.ninja').is_file()
    if ninja:
        products = root
        exe = root / 'FlatOut2.app/FlatOut2'
        link = root / 'FlatOut2.map'
        deps = sorted(p for name in ('FlatOut2', 'fo2_guest') for p in
                      (root / 'CMakeFiles' / (name + '.dir')).rglob('*.o.d'))
    elif player and platform == 'IOS':
        products = root / 'Release-iphoneos'
        exe = products / 'FlatOut2.app/FlatOut2'
        link = products / 'FlatOut2.map'
        deps = [p for name in ('FlatOut2', 'fo2_guest') for p in
                (root / 'build' / (name + '.build') / 'Release-iphoneos/Objects-normal' / arch).glob('*.d')]
    elif player:
        exe = root / 'fo2'
        link = root / 'fo2.map'
        deps = list((root / 'obj').rglob('*.d'))
    else:
        exe = root / ('vulkan' if target == 'vulkan-host' else target)
        link = exe.with_suffix('.map')
        deps = [exe.with_suffix('.d')]
    def tool(*cmd):
        return subprocess.check_output([*cmd, str(exe)], text=True)
    symbols = tool('nm', '-C')
    libraries = tool('otool', '-L').splitlines()[1:]
    libraries = [line.strip().split(' (')[0] for line in libraries]
    commands = tool('otool', '-l')
    link_text = link.read_text(errors='replace')
    if (root / link_text.splitlines()[0].removeprefix('# Path: ')).resolve() != exe:
        raise ValueError('Link map belongs to a different binary')
    if tool('lipo', '-archs').strip() != arch or f'# Arch: {arch}\n' not in link_text:
        raise ValueError('Wrong architecture')
    if 'LC_VERSION_MIN_IPHONEOS' in commands:
        actual = 'IOS'
        version = re.search(r'LC_VERSION_MIN_IPHONEOS\s+cmdsize \d+\s+version (\S+)', commands)[1]
    else:
        raw = re.search(r'\bplatform (\S+)', commands)[1]
        actual = {'1': 'MACOS', '2': 'IOS'}.get(raw, raw.upper())
        version = re.search(r'\bminos (\S+)', commands)[1]
    if actual != platform or (minimum and version != minimum):
        raise ValueError(f'Unexpected platform {actual} {version}')
    objects = re.findall(r'^\[\s*\d+\] (.+)$', link_text, re.M)
    if not objects or not deps:
        raise ValueError('Missing link or compiler evidence')
    archived = []
    sources = set()
    inputs = set(objects)
    sdk_declarations = set()
    compatibility_users = {}
    storage_inputs = {}
    if player:
        local = {object_file(p) for p in deps}
        missing = [obj for obj in objects if obj.endswith('.o') and root / obj not in local]
        if missing:
            raise ValueError(f'Linked objects without compiler evidence: {missing}')
    for dep in deps:
        files = shlex.split(dep.read_text().replace('\\\n', ' '))[1:]
        paths = {canonical(str(root / f) if ninja else f) for f in files}
        obj_name = object_file(dep).name
        if ninja and obj_name.endswith('.mm.o'):
            # UIKit imports these types through CoreVideo and QuartzCore, even
            # on armv7. Keep the full library and undefined-symbol checks.
            for path in paths:
                if re.search(r'/iPhoneOS[^/]*[.]sdk/System/Library/Frameworks/Metal[.]framework/'
                             r'Headers/MTL(?:PixelFormat|Defines|Drawable)[.]h$', path):
                    sdk_declarations.add(path)
            inputs.update(paths - sdk_declarations)
        else:
            inputs.update(paths)
        units = [Path(p) for p in paths if p.endswith(('.c','.cpp','.mm','.m'))]
        if len(units) != 1 or units[0].stat().st_mtime > exe.stat().st_mtime:
            raise ValueError(f'Missing, ambiguous or stale source for {dep}')
        sources.add(units[0])
        if dep.stem in ('metal_geometry', 'metal_programs', 'metal_pixels',
                        'metal_state', 'metal_scene', 'metal_presentation', 'command_consumer', 'metal_pixel_input'):
            storage_inputs[dep.stem] = sorted(path for path in paths if
                COMPAT.search(path) or '/runtime/guest/' in path or '/runtime/sdk/' in path)
        for path in paths:
            if COMPAT.search(path):
                compatibility_users.setdefault(Path(path).name, set()).add(units[0].name)
        if player and not any(re.search(r'[/ (]' + re.escape(obj_name) + r'\)?$', o) for o in objects):
            # Xcode leaves the diagnostic import names in the static guest archive.
            if platform != 'IOS' or units[0].name != 'recomp_imports.c':
                raise ValueError(f'Compiled unit absent from link map: {dep.stem}')
            members = subprocess.check_output(['ar','-t',products/'libfo2_guest.a'], text=True)
            if obj_name not in members.splitlines():
                raise ValueError('Missing guest import object')
            archived.append(obj_name)
    verify_backend(target, '\n'.join(libraries), '\n'.join(inputs) + '\n' + symbols)
    if any(OFFLINE.search(p) for p in inputs):
        raise ValueError('Offline dependency in player or probe')
    for name in LEGACY_SYMBOLS:
        if name in symbols or name in link_text:
            raise ValueError(f'Legacy symbol {name}')
    generated = [p for p in sources if GENERATED.fullmatch(p.name)]
    if player:
        check_player(exe, require_symbols=target == 'macos', allow_opengles=target == 'ipad4-player')
        expected = {f'{i:04d}' for i in range(41)} | {'dispatch','imports'}
        if len(generated) != len(expected) or {GENERATED.fullmatch(p.name)[1] for p in generated} != expected:
            raise ValueError('Incomplete lifted game input')
    elif generated or any('/runtime/guest/' in p for p in inputs):
        raise ValueError('Unexpected guest dependency in transfer probe')
    blocks = sorted({Path(p).name for p in inputs if COMPAT.search(p)})
    # The fixture still includes guest device and lock implementations.
    # Moving tests must not make an ABI-free target pass prematurely.
    for name in ('metal_adapter.o', 'metal_fixtures.o', 'checks.o'):
        if any(Path(p).name == name for p in objects):
            blocks.append(name)
    report = dict(target=target, provider_edges=provider_edges(deps) if player else {}, backend=backend, arch=arch, platform=actual, minimum=version,
                kind='player' if player else 'transfer probe', binary=str(exe), libraries=libraries,
                sources=sorted(map(str,sources)), link_inputs=objects, archive_only=archived, generated=len(generated),
                storage_inputs=storage_inputs,
                compatibility_users={name: sorted(users) for name, users in sorted(compatibility_users.items())},
                virtual_calls=sum(check_source(p) for p in generated), compatibility=blocks)
    if ninja:
        from check_ios_build import platform as ios_platform
        report['sdk_declarations'] = sorted(sdk_declarations)
        if any('/d3d9_metal/' in path for path in inputs) or re.search(
                r'Metal|MTL[A-Z]|^_vk[A-Z]', tool('nm', '-uj'), re.M):
            raise ValueError('Foreign graphics imports or implementation in iPad player')
        check_guest_routes(symbols, offline=False)
        for symbol in ('_glDrawElements', '_glTexSubImage2D', '_OBJC_CLASS_$_EAGLContext',
                       '_fo2_video_decode_frame', '_ff_vp3_decoder', 'backendSubmit', '_g_mem_base'):
            if symbol not in symbols:
                raise ValueError(f'Missing iPad player symbol {symbol}')
        # Both iPad CPU variants link the same armv7 VP3 archive.
        cache = (root / 'CMakeCache.txt').read_text()
        install, = re.findall(r'^VIDEO:PATH=(.+)$', cache, re.M)
        video = Path(install).parent
        if Path(install).name != 'install':
            raise ValueError('Unexpected VP3 install directory')
        archives = [root / 'libfo2_guest.a', root / 'sdl/libSDL2.a', root / 'sdl/libSDL2main.a',
                    video / 'install/lib/libavcodec.a', video / 'install/lib/libavutil.a']
        for archive in archives:
            if subprocess.check_output(['lipo', '-archs', archive], text=True).strip() != arch:
                raise ValueError(f'Wrong architecture in {archive}')
        compiled = [object_file(dep) for dep in deps] + list((root / 'sdl').rglob('*.o'))
        compiled.extend(video.glob('libav*/**/*.o'))
        for path in [exe, *compiled]:
            if ios_platform(path, armv7=True, max_ios=10) != 2:
                raise ValueError(f'Expected iOS device object: {path}')
        report['device_objects'] = len(compiled)
        report['bundle'] = check_ipad_bundle(exe.parent)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=TARGETS)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    report = audit(args.target, args.directory)
    path = args.directory / (args.target + '-audit.json')
    path.write_text(json.dumps(report, indent=2)+'\n')
    print(args.target, report['kind'], len(report['sources']), 'sources,', report['virtual_calls'], 'virtual calls')
    if report['compatibility']:
        raise SystemExit('Compatibility dependencies remain: ' + ', '.join(report['compatibility']))
    print('Backend isolation passed')


if __name__ == '__main__':
    main()
