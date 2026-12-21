"""Replace the complete probe, creation and shutdown sequences after display lifting."""
import hashlib

# Keep interleaved register restores. The open result is the texture budget
# in bytes, consumed by the original MiB conversion and initialization.
_WINDOWS = (
    ('0x005A5866:', '0x005A586E:',
     'eb74cfeea99db3f347eacd77df87fed58151c8f869461739ef391a297c87d861',
     """    eax = fo2_session_probe();
"""),
    ('L_005A5972:', '0x005A5983:',
     '4ff7c7700e859d213ae428707b3077d3f3f252eabb930c90e24052c437e05def',
     """    eax = 0;
    edi = POP32_VAL(esp);
"""),
    ('0x005A59F9:', 'L_005A5A1A:',
     '1e9f83995d8b698ebd993a58f83cf56fde4e6546047c5cd1b9b3f82e406d8277',
     """    edi = 0;
    eax = fo2_session_probe();
    if (!eax) goto L_005A5F14;

"""),
    ('L_005A60E7:', 'L_005A610B:',
     '371c37627c04d4a4b8ad27c9e14e4cf237f8a6f4fe7181142eef97a26f415a3a',
     """    fo2_session_close();
    eax = 0;

"""),
    ('L_005A6150:', '0x005A615C:',
     'a8e040d53bce132fe2a63082d2c892d0349b3b483baad050df66325ae901fc3c',
     """    /* Session closed before window teardown. */
"""),
    ('L_005A6B75:', 'if (20u) _cf = (((eax) >> 19) & 1u); /* 0x005A6BAB:',
     '26dbc13e6aa7ff056fe1124f395c74d33862c4eafa733ca4048b4533d628d02e',
     """    eax = fo2_session_open(0x008DA410u);
    if (!eax) {
        eax = 0x8876086Cu;
        goto L_005A6BB6;
    }
    MEM32(esi + 4) = 0;
"""),
)


def session_calls(source):
    lines = source.splitlines(keepends=True)
    for start, end, digest, native in _WINDOWS:
        first, = (i+1 for i, line in enumerate(lines) if start in line)
        last, = (i for i, line in enumerate(lines) if end in line)
        body = ''.join(lines[first:last])
        if body == native:
            continue
        if first >= last or hashlib.sha256(body.encode()).hexdigest() != digest:
            raise ValueError(f'Changed graphics session sequence after {start}')
        lines[first:last] = [native]
    return ''.join(lines)
