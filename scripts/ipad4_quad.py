"""Install a native quad builder in the iPad-only copy of the sorted pass."""
import hashlib
from pathlib import Path
import sys


def adapt(source):
    start = source.index('L_00595346:')
    end = source.index('L_00595565:', start)
    loop = source[start:end]
    if hashlib.sha256(loop.encode()).hexdigest() != '0b9139e5f6172a5b257bda4244e77159292b41bef3298fb0514c36b02f67d5b7':
        raise ValueError('Unexpected sorted quad loop')
    # Both original exits have zero x87 stack delta. Leave the loop backedge,
    # buffer counters and guest copy shared with the reference implementation.
    loop = loop.replace('L_00595346:', '''L_00595346:;
    Fo2Quad quad;
    int quadResult = -1;
    uint64_t quadBegin = 0, quadMiddle = 0;
    if (fo2QuadMode) {
        if (fo2QuadMode == 1) quadBegin = mach_absolute_time();
        // EBX is the original 64-byte-aligned scratch quad at 00595286.
        Fo2Quad* dst = fo2QuadMode == 1 ? &quad : (Fo2Quad*)ADDR(ebx);
        quadResult = fo2BuildQuad(dst,eax,esp,_fpu_cw);
        if (fo2QuadMode == 1) quadMiddle = mach_absolute_time();
        else if (quadResult >= 0) {
            if (!quadResult) goto L_0059554F;
            goto fo2_quad_copy;
        }
    }''')
    for test in ('TEST_S', 'CMP_G'):
        loop = loop.replace(f'if ({test}(_flag_a, _flag_b)) goto L_0059554F;',
                            f'if ({test}(_flag_a, _flag_b)) {{\n'
                            '        if (fo2QuadMode == 1) fo2QuadAudit(&quad,quadResult,NULL,quadBegin,quadMiddle);\n'
                            '        goto L_0059554F;\n    }')
    copy = '    edx = MEM32(esp + 0x3C); /* 0x0059552B:'
    loop = loop.replace(copy, '''    if (fo2QuadMode == 1) fo2QuadAudit(&quad,quadResult,(void*)ADDR(ebx),quadBegin,quadMiddle);
fo2_quad_copy:
    edi = MEM32(esp + 0x3C);
''' + copy)
    if loop.count('fo2QuadAudit(') != 3:
        raise ValueError('Missing quad exits')
    return (source[:start] + loop + source[end:]).replace(
        'void sub_00595000(void) {', '#include "ipad4_quad_audit.h"\nvoid sub_00595000(void) {')


if __name__ == '__main__':
    from model_calls import direct_model_calls
    from ipad4_effect6 import adapt_effect6
    source, output = map(Path, sys.argv[1:])
    output.parent.mkdir(exist_ok=True, parents=True)
    output.write_text(adapt_effect6(adapt(direct_model_calls(source.read_text()))))
