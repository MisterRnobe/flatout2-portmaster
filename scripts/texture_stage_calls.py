"""Recognize the game's complete fixed-function stage initialization."""
import hashlib

_ZERO = '    ebp = 0; /* 0x005A6366: xor ebp, ebp */\n'
_BEGIN = '    eax = MEM32(0x8DA788); /* 0x005A677A:'
_END = '    eax = MEM32(0x8DA788); /* 0x005A69A0:'
_RESET = '    fo2_reset_texture_stages(); /* 005A677A..005A699A */\n'
_OTHER = '    edx = FO2_DEVICE_LOAD(ecx); /* 0x005AF2B9:'
_VIRTUAL = '    RECOMP_ICALL(MEM32(edx + 0x10Cu)); /* 0x005AF2BE:'


def texture_stage_calls(source, unit):
    if unit == 'recomp_0023.c':
        # ebp is zero throughout the stage initialization region.
        zero = source.index(_ZERO) + len(_ZERO)
        reset = source.index(_BEGIN if _BEGIN in source else _RESET)
        if zero > reset or 'ebp =' in source[zero:reset]:
            raise ValueError('Texture stage zero register changed')
        if _BEGIN in source:
            start = source.index(_BEGIN)
            end = source.index(_END, start)
            chunk = source[start:end]
            if hashlib.sha256(chunk.encode()).hexdigest() != 'a4b257b80bbb8ebe1fe97547d61881b56564cb21872128dc9e17063844c878de':
                raise ValueError('Texture stage initialization changed')
            source = source[:start] + _RESET + source[end:]
        next_setter = '    fo2_set_raster(FO2_RASTER_DEPTH_TEST, 1); /* raster 005A69AC */'
        if source.count(_RESET + _END) + source.count(_RESET + next_setter) != 1 or source.count('fo2_reset_texture_stages(') != 1:
            raise ValueError('Expected one texture stage reset')
    elif unit == 'recomp_0024.c':
        # 005AF2BE dispatches through ecx with three stack arguments.
        # Leave 005B10B8 to material_calls, which replaces the FX restore.
        if _OTHER in source:
            start = source.index(_OTHER)
            end = source.index('    RECOMP_FLAGS_IN();', start)
            chunk = source[start:end]
            if hashlib.sha256(chunk.encode()).hexdigest() != '705043f1c3d64fb2046e5856e3e02246c44ade6cf60a91cbd3498390c4ba67c4':
                raise ValueError('Unexpected virtual call at 005AF2BE')
            chunk = chunk.replace('FO2_DEVICE_LOAD(ecx)', 'MEM32(ecx)').replace(
                'FO2_DEVICE_STACK(edx, 67, 4)', 'RECOMP_ICALL(MEM32(edx + 0x10Cu))')
            source = source[:start] + chunk + source[end:]
        if source.count(_VIRTUAL) != 1:
            raise ValueError('Missing virtual call at 005AF2BE')
    return source
