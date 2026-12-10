"""Keep the Zoom executable's message-box measurements in its 640x480 UI space."""
from pathlib import Path


def fix_layout(source):
    # The draw routine measures the wrapped text at font scale 1, centers its
    # frame around (320, 240), and applies display scaling when it draws.
    # Measure the surrounding margins and button rows at that same scale.
    replacements = {
        '004AA5EE': ('_st[0] *= (double)*(float*)ADDR(ebp + 0x50);', '(void)0;'),
        '004AA5FE': ('fp_push(*(float*)&MEM32(esp + 0x1C));', 'fp_push(1.0);'),
        '004AA633': ('fp_push(*(float*)&MEM32(esp + 0x24));', 'fp_push(1.0);'),
        '004AA68C': ('fp_push(*(float*)&MEM32(esp + 0x20));', 'fp_push(1.0);'),
        # The button draw loop reuses the measured line spacing in pixels.
        '004AA6AA': ('RECOMP_CALL(sub_00462CD0);',
                     '*(float*)ADDR(esp + 0x10) *= *(float*)ADDR(esp + 0x18); RECOMP_CALL(sub_00462CD0);'),
    }
    for address, (original, corrected) in replacements.items():
        anchor = ' /* 0x' + address + ':'
        before, after = ('    ' + code + anchor for code in (original, corrected))
        if source.count(after) == 1:
            continue
        if source.count(before) != 1:
            raise ValueError(f'Unexpected message-box instruction at {address}')
        source = source.replace(before, after)
    return source


def refresh(folder):
    for path in sorted(folder.glob('recomp_[0-9]*.c')):
        source = path.read_text()
        if 'void sub_004AA4F0(void) {' in source:
            corrected = fix_layout(source)
            if corrected != source:
                path.write_text(corrected)
            return
    raise ValueError('Missing Zoom message-box draw routine')


if __name__ == '__main__':
    refresh(Path(__file__).resolve().parents[1] / 'work/gen')
