"""Replace both complete post-processing surface lifetimes after state lifting."""
import hashlib

# Keep entry labels (B has two incoming branches) and original epilogues.
# No stack arguments survive the old release pair. The next instructions
# overwrite volatile scratch registers and the transfer status was ignored.
_COPIES = (
    ('005A9C31', '    ebx = MEM32(edi + 0x4); /* 0x005A9CE0:', 'esi', '005A9ED1',
     'a3516f81ba0e216311ef43e0b1db82c5edbd30918b58d8a58a20048bf021a747'),
    ('005AA3D2', '    /* cmp esi, edi */ /* 0x005AA487:', 'MEM32(ebx + 0x478)', '005AA71C',
     'b2e5636a7de9d656352935cc7eae225d62cdfd08551404caa7972a18a6241fb4'),
)


def color_copies(source):
    for label, end, owner, failure, digest in _COPIES:
        start = f'L_{label}:\n'
        if source.count(start) != 1 or source.count(end) != 1:
            raise ValueError(f'Changed color copy boundary at {label}')
        first = source.index(start) + len(start)
        last = source.index(end)
        block = source[first:last]
        body = (f'    {{ const uint32_t target = {owner};\n'
                '      eax = 0;\n'
                '      const Fo2CopyResult copy = target ? fo2_copy_color_to_mip(MEM32(target + 0x50),\n'
                '              MEM32(target + 0x38), MEM32(target + 0x3C)) : FO2_COPY_INVALID;\n'
                '      if (copy != FO2_COPY_READY) {\n'
                f'          eax = copy == FO2_COPY_NO_COLOR ? 0x88760866u : 0x8876086Cu; goto L_{failure};\n'
                '      }\n    }\n')
        if block == body:
            continue
        if hashlib.sha256(block.encode()).hexdigest() != digest:
            raise ValueError(f'Changed color copy at {label}')
        source = source[:first] + body + source[last:]
    return source
