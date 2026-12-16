"""Check the production Apple player, separately from the offline effects compiler."""
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
LEGACY_SYMBOLS = (
    'd3dx_recomp_dispatch_table', 'fo2_plan_effect_pass', 'fo2_effect_sequence',
    'fo2_effect_scope', 'fo2_effect_program', 'fo2_start_material_pass',
    'fo2_model_window', 'fo2_model_scalar', 'fo2_model_version', 'fo2_model_material',
    'fo2_model_stream', 'fo2_model_surfaces', 'fo2_model_node',
    'MOJOSHADER_parse', 'Direct3DCreate9', 'D3DXCreateEffect',
)
RETIRED_WRITER = re.compile(
    r'backend(?:Bind(?:VertexShader|PixelShader|Color|Depth|Texture|StreamRate|Stream|Indices)'
    r'|(?:Vertex|Pixel)Constants[FIB]|RenderState|SamplerState)\b')
LEGACY_LIBRARY = re.compile(r'^(?:lib)?(?:d3d9|d3dx9|dxvk|mojoshader|GLESv2|EGL|OpenGL(?:ES)?)(?:[._-]|$)', re.I)


def check_dependencies(symbols, dependencies):
    for name in LEGACY_SYMBOLS:
        if name in symbols:
            raise ValueError(f'Legacy player symbol: {name}')
    writer = RETIRED_WRITER.search(symbols)
    if writer:
        raise ValueError(f'Retired state writer: {writer.group()}')
    for dependency in dependencies:
        if LEGACY_LIBRARY.match(Path(dependency).name):
            raise ValueError(f'Legacy renderer library: {dependency}')


def check_player(binary, *, require_symbols=True):
    symbols = subprocess.check_output(['nm', '-C', str(binary)], text=True)
    libraries = subprocess.check_output(['otool', '-L', str(binary)], text=True)
    dependencies = [line.strip().split(' (')[0] for line in libraries.splitlines()[1:]]
    check_dependencies(symbols, dependencies)
    if require_symbols:
        for name in ('fo2_construct_model', 'fo2_material_textures', 'backendApplyState', 'backendReadBinding', 'backendReadState'):
            if name not in symbols:
                raise ValueError(f'Missing production symbol: {name} in {binary}')
    return dependencies


if __name__ == '__main__':
    libraries = check_player(ROOT / 'work/production/fo2')
    print(f'Production renderer checks passed ({len(libraries)} linked libraries)')
