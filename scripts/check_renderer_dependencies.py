"""Check the production Apple player, separately from the offline effects compiler."""
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
RETIRED_IMPORTS = (
    'sub_005FFA86', 'sub_005FFA8C', 'sub_005FFA92', 'loadGameSurface', 'saveSurfaceBitmap',
    'sub_005FFA80', 'direct3DCreate', 'createGuestD3D9', 'openGuestAdapter',
    'backendCreateGuestAdapter', 'backendWrapDevice', 'fo2_open_adapter',
)
OFFLINE_ROUTES = (
    'd3dx_recomp_dispatch_table', 'd3dDispatch', 'recomp_lookup_cacheable',
    'd3dDeviceCallShortcut', 'd3dReferenceShortcut', 'nfsD3dDeviceCallShortcut',
    'nfsD3dReferenceShortcut', 'tryQueueGuestGraphics', 'finishGuestGraphics',
    'fo2_method', 'fo2_descriptor', 'descriptorUses', 'fo2MatchesDescriptor',
    'fo2GroupDescriptor', 'fo2ReceiverContext', 'fo2SetupWords', 'fo2SubmitSetup',
    'fo2SurfaceWords', 'fo2SubmitSurface', 'fo2SubmitResource', 'fo2ResourceRef',
    'fo2_setup_call', 'fo2_surface_call', 'fo2_resource_call', 'fo2_resource_ref',
    'fo2_bind_buffer', 'fo2_draw_range', 'fo2_submit_state', 'fo2_submit_device',
    'fo2_cached_device_table', 'fo2CachedDeviceDescriptor', 'fo2SubmitDevice', 'fo2DeviceDescriptor',
)
LEGACY_SYMBOLS = RETIRED_IMPORTS + OFFLINE_ROUTES + (
    'fo2_plan_effect_pass', 'fo2_effect_sequence',
    'fo2_effect_scope', 'fo2_effect_program', 'fo2_start_material_pass',
    'fo2_model_window', 'fo2_model_scalar', 'fo2_model_version', 'fo2_model_material',
    'fo2_model_stream', 'fo2_model_surfaces', 'fo2_model_node',
    'fo2_scene_boundary', 'fo2SceneBoundary', 'fo2_clear_frame', 'fo2ClearFrame',
    'fo2_present_frame', 'fo2PresentFrame', 'nfsGuestFramePresented',
    'setD3D9HostWindow', 'setD3D9RenderSize', 'getD3D9PresentCount', 'setD3D9Compatibility',
    'fo2_save_targets', 'fo2_restore_targets',
    'fo2_bind_mip_target',
    'nfsD3dShortcutsEnabled', 'd3d9AddNotice', 'fo2CheckMetalMemoryCPU', 'fo2CheckMetalAdapter',
    'checkMetalRenderer', 'fo2guest::gfx::', '8fo2guest3gfx',
    'MOJOSHADER_parse', 'Direct3DCreate9', 'D3DXCreateEffect',
)
RETIRED_WRITER = re.compile(
    r'backend(?:Bind(?:VertexShader|PixelShader|Color|Depth|Texture|StreamRate|Stream|Indices)'
    r'|(?:Vertex|Pixel)Constants[FIB]|RenderState|SamplerState)\b')
LEGACY_LIBRARY = re.compile(r'^(?:lib)?(?:d3d9|d3dx9|dxvk|mojoshader|GLESv2|EGL|OpenGL(?:ES)?)(?:[._-]|$)', re.I)


def check_dependencies(symbols, dependencies, *, allow_opengles=False):
    for name in LEGACY_SYMBOLS:
        if name in symbols:
            raise ValueError(f'Legacy player symbol: {name}')
    writer = RETIRED_WRITER.search(symbols)
    if writer:
        raise ValueError(f'Retired state writer: {writer.group()}')
    for dependency in dependencies:
        if allow_opengles and dependency == "/System/Library/Frameworks/OpenGLES.framework/OpenGLES":
            continue
        if LEGACY_LIBRARY.match(Path(dependency).name):
            raise ValueError(f'Legacy renderer library: {dependency}')


def check_guest_routes(symbols, *, offline):
    """Check unstripped binaries, including local inlined-table helpers."""
    found = {name for name in RETIRED_IMPORTS + OFFLINE_ROUTES if name in symbols}
    forbidden = set(RETIRED_IMPORTS if offline else RETIRED_IMPORTS + OFFLINE_ROUTES)
    if found & forbidden:
        raise ValueError(f'Unexpected graphics routes {sorted(found & forbidden)}')
    required = ('d3dx_recomp_dispatch_table', 'fo2_submit_state', 'recomp_lookup_cacheable') if offline else (
        'fo2_session_open', 'fo2_session_close', 'fo2_session_probe', 'recomp_lookup_import')
    for name in required:
        if name not in symbols:
            raise ValueError(f'Missing guest symbol {name}')
    return found


def check_player(binary, *, require_symbols=True, allow_opengles=False):
    symbols = subprocess.check_output(['nm', '-C', str(binary)], text=True)
    libraries = subprocess.check_output(['otool', '-L', str(binary)], text=True)
    dependencies = [line.strip().split(' (')[0] for line in libraries.splitlines()[1:]]
    check_dependencies(symbols, dependencies, allow_opengles=allow_opengles)
    if require_symbols:
        check_guest_routes(symbols, offline=False)
        for name in ('fo2_construct_model', 'fo2_material_textures', 'backendApplyState', 'backendReadBinding', 'backendReadState'):
            if name not in symbols:
                raise ValueError(f'Missing production symbol: {name} in {binary}')
    return dependencies


if __name__ == '__main__':
    libraries = check_player(ROOT / 'work/production/fo2')
    print(f'Production renderer checks passed ({len(libraries)} linked libraries)')
