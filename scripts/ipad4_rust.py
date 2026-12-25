"""Build the freestanding Rust physics object without changing the project's toolchain."""
from pathlib import Path
import json
import os
import subprocess
import shutil

ROOT = Path(__file__).resolve().parents[1]


def leaf_object(folder, ios=False):
    return physics_object(folder, 'leaf', ios)


def physics_object(folder, kernel, ios=False, *, target_dir=None, motion="both"):
    work = folder.resolve()/'rust'
    work.mkdir(parents=True, exist_ok=True)
    source = ROOT/f'runtime/guest/rust/{kernel}.rs'
    (work/'Cargo.toml').write_text(f"""[package]
name = "fo2_{kernel}"
edition = "2021"
version = "0.1.0"
[lib]
path = {json.dumps(str(source))}
[profile.release]
panic = "abort"
codegen-units = 1
[workspace]
""")
    target_dir = target_dir or work/'target'
    env = dict(os.environ, CARGO_TARGET_DIR=str(target_dir))
    target = 'armv7a-none-eabihf'
    opts = ['-Ctarget-cpu=swift', '-Ctarget-feature=+neon']
    flags = []
    if ios:
        # Match the armv7 Mach-O subtype used by SDL and the main application.
        env['IPHONEOS_DEPLOYMENT_TARGET'] = '10.0'
        spec = json.loads(subprocess.check_output(
            ['rustc', '+nightly', '-Zunstable-options', '--print', 'target-spec-json',
             '--target', 'armv7s-apple-ios'], env=env))
        spec.update({'llvm-target': 'armv7-apple-ios', 'cpu': 'generic', 'features': '+v7,+vfp3,+neon'})
        target = 'ipad4.json'
        (work/target).write_text(json.dumps(spec))
        flags = ['-Zjson-target-spec']
        opts = []
    if kernel == 'solver':
        for stage in ('inertia', 'integration'):
            opts += ['--check-cfg', f'cfg(scalar_{stage})']
            if motion not in ('both', stage):
                opts += ['--cfg', f'scalar_{stage}']
    subprocess.run(['cargo', '+nightly', 'rustc', '--offline', '-Zbuild-std=core', *flags,
                    '--release', '--target', target, '--', *opts],
                   cwd=work, env=env, check=True)
    # Take the single object from Cargo's current archive, never a stale
    # hash-named artifact from another target-feature experiment.
    archive = target_dir/Path(target).stem/f'release/libfo2_{kernel}.rlib'
    ar = 'ar' if ios else (shutil.which('llvm-ar') or
                           Path(os.environ.get('LLVM_BIN', '/opt/homebrew/opt/llvm/bin'))/'llvm-ar')
    listing = subprocess.check_output([ar, 't', archive], text=True)
    member, = [name for name in listing.splitlines() if name.endswith('.o')]
    obj = work/f'{kernel}.o'
    obj.write_bytes(subprocess.check_output([ar, 'p', archive, member]))
    return obj
