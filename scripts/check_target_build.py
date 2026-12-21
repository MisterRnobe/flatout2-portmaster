"""Audit a clean Apple player or an isolated transfer probe. No device claims."""
import argparse
import json
from functools import lru_cache
from pathlib import Path
import re
import shlex
import subprocess

from check_renderer_dependencies import check_player, LEGACY_SYMBOLS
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


def provider_edges(deps):
    """Report callers outside the two objects to be removed together."""
    objects = [p.with_suffix('.o') for p in deps]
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


def audit(target, directory):
    backend, arch, platform, minimum, player = TARGETS[target]
    root = directory.resolve()
    if player and platform == 'IOS':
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
    if link_text.splitlines()[0] != f'# Path: {exe}':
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
    compatibility_users = {}
    storage_inputs = {}
    if player:
        local = {str(p.with_suffix('.o')) for p in deps}
        missing = [obj for obj in objects if obj.endswith('.o') and obj not in local]
        if missing:
            raise ValueError(f'Linked objects without compiler evidence: {missing}')
    for dep in deps:
        files = shlex.split(dep.read_text().replace('\\\n', ' '))[1:]
        paths = {canonical(f) for f in files}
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
        if player and not any(re.search(r'[/ (]' + re.escape(dep.stem) + r'\.o\)?$', o) for o in objects):
            # Xcode leaves the diagnostic import names in the static guest archive.
            if platform != 'IOS' or dep.stem != 'recomp_imports':
                raise ValueError(f'Compiled unit absent from link map: {dep.stem}')
            members = subprocess.check_output(['ar','-t',products/'libfo2_guest.a'], text=True)
            if 'recomp_imports.o' not in members.splitlines():
                raise ValueError('Missing guest import object')
            archived.append('recomp_imports.o')
    verify_backend(target, '\n'.join(libraries), '\n'.join(inputs) + '\n' + symbols)
    if any(OFFLINE.search(p) for p in inputs):
        raise ValueError('Offline dependency in player or probe')
    for name in LEGACY_SYMBOLS:
        if name in symbols or name in link_text:
            raise ValueError(f'Legacy symbol {name}')
    generated = [p for p in sources if GENERATED.fullmatch(p.name)]
    if player:
        check_player(exe, require_symbols=target == 'macos')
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
    return dict(target=target, provider_edges=provider_edges(deps) if player else {}, backend=backend, arch=arch, platform=actual, minimum=version,
                kind='player' if player else 'transfer probe', binary=str(exe), libraries=libraries,
                sources=sorted(map(str,sources)), link_inputs=objects, archive_only=archived, generated=len(generated),
                storage_inputs=storage_inputs,
                compatibility_users={name: sorted(users) for name, users in sorted(compatibility_users.items())},
                virtual_calls=sum(check_source(p) for p in generated), compatibility=blocks)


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
