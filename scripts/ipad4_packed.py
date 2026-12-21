"""Preserve x86 alignment for lifted floating point access to packed race data."""
from pathlib import Path
import sys


def adapt(source):
    # Direct casts from the lifter lose the alignment of the SDK's MEM32/64.
    for scalar, packed in (('float', 'recomp_f32_una'), ('double', 'recomp_f64_una')):
        for address in ('ADDR(', '&MEM'):
            source = source.replace(f'*({scalar}*){address}', f'*({packed}*){address}')
    return source


if __name__ == '__main__':
    source = Path(sys.argv[1]).read_text()
    expected = {'recomp_0002.c': 'sub_004375F0', 'recomp_0003.c': 'sub_004492E0'}
    if f'void {expected[Path(sys.argv[1]).name]}(' not in source:
        raise ValueError('Packed race records moved to another lifted unit')
    Path(sys.argv[2]).write_text(adapt(source))
