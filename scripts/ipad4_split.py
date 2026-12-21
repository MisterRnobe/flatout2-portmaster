"""Relink the iOS 10 test build with only a small launcher on the system partition."""
from pathlib import Path
import plistlib
import shlex
import subprocess

from check_ios_build import platform
from check_renderer_dependencies import check_player
from check_target_build import verify_backend


def split(build):
    out = build.parent / 'split'
    out.mkdir(exist_ok=True)
    # Reuse the production link inputs, including the generated guest and VP3.
    commands = subprocess.check_output(['ninja', '-t', 'commands', 'FlatOut2'], cwd=build, text=True)
    link, = [shlex.split(line) for line in commands.splitlines() if ' -o FlatOut2.app/FlatOut2 ' in line]
    if link[:2] != [':', '&&'] or link[-2:] != ['&&', ':']:
        raise ValueError('Unexpected CMake link rule')
    args = link[2:-2]
    common = args[:args.index('-miphoneos-version-min=10.0')+1]
    args = [a for a in args if not a.startswith('-Wl,-map,') and a != 'sdl/libSDL2main.a']
    library = out / 'libFlatOut2.dylib'
    launcher = out / 'FlatOut2'
    args[args.index('-o')+1] = library
    entry = out / 'entry.cpp'
    entry.write_text('''extern "C" {
int SDL_UIKitRunApp(int, char**, int (*)(int, char**));
int SDL_main(int, char**);
int fo2_main(int argc, char** argv) { return SDL_UIKitRunApp(argc, argv, SDL_main); }
}
''')
    main = out / 'launcher.cpp'
    main.write_text('''extern "C" int fo2_main(int, char**);
int main(int argc, char** argv) { return fo2_main(argc, argv); }
''')
    subprocess.run([*args, '-dynamiclib', '-install_name', '/var/FO2GLES/libFlatOut2.dylib',
                    '-Wl,-exported_symbol,_fo2_main', entry], cwd=build, check=True)
    subprocess.run([*common, main, library, '-o', launcher], cwd=build, check=True)
    for binary in (launcher, library):
        if platform(binary, armv7=True, max_ios=10) != 2:
            raise ValueError(f'Expected an iOS device binary: {binary}')
    libs = check_player(library, require_symbols=False, allow_opengles=True)
    verify_backend('ipad4-player', '\n'.join(libs), subprocess.check_output(['nm', '-uj', library], text=True))
    info = plistlib.loads((build / 'FlatOut2.app/Info.plist').read_bytes())
    info['CFBundleDisplayName'] = 'FO2 GLES'
    info['CFBundleURLTypes'] = [dict(CFBundleURLName=info['CFBundleIdentifier'],
                                     CFBundleURLSchemes=['fo2glesipad4'])]
    (out / 'Info.plist').write_bytes(plistlib.dumps(info))
    print(f'Unsigned iPad test launcher and library: {out}')


if __name__ == '__main__':
    split(Path(__file__).resolve().parents[1] / 'work/ios/ipad4/player')
