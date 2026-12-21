"""Replace the game buffer lifetimes and bound draws after material lifting."""
import hashlib

# These factories only request vertex data or 16-bit indices. Allocation
# counters and the resets of the ring cursors follow the replaced prefixes.
_BLOCKS = {
    '5ABE46': 'eax = fo2_create_geometry(ecx,MEM32(esi+0x34),0,MEM32(esi+0x28));',
    '5ABEB2': 'eax = fo2_create_geometry(ecx,MEM32(esi+0x2C),2,MEM32(esi+0x20));',
    '5ABF22': 'eax = fo2_create_geometry(ecx,MEM32(esi+0x34),0,MEM32(esi+0x28));',
    '5ABF92': '''esi = ecx + 0x2C;
    eax = fo2_create_geometry(edx,MEM32(esi),2,MEM32(ecx+0x20));''',
    '5B0C4A': 'eax = fo2_create_geometry(eax,MEM32(esi+0x2C),2,MEM32(esi+0x20));',
    '5B0EB3': 'eax = fo2_create_geometry(ecx,MEM32(esi+0x34),0,MEM32(esi+0x28));',
    # Stack offsets are relative to the label. The ring paths save EBP
    # before the map and restore it in the original result check.
    '5B0CB1': 'eax = fo2_map_geometry(ecx,MEM32(esp+8),MEM32(esp+12),esi,MEM32(esp+16));',
    '5B0F10': '''edi = esi + 0x30;
    eax = fo2_map_geometry(eax,MEM32(esp+16),ebx,edi,MEM32(esp+24));''',
    '5B0D1A': '''PUSH32(esp, ebp);
    edi = esi + 0x28;
    eax = fo2_map_geometry(eax,ecx,ebx,edi,edx);''',
    '5B0F8A': '''PUSH32(esp, ebp);
    edi = esi + 0x30;
    eax = fo2_map_geometry(eax,ecx,ebx,edi,edx);''',
    '5B0D83': '''MEM32(ecx + 0x28) = 0;
    MEM8(ecx + 0x18) = 0;
    eax = fo2_unmap_geometry(edx);''',
    '5B0FD6': 'eax = fo2_unmap_geometry(ecx);',
    '5AB64A': 'eax = fo2_bind_geometry(0,edi,24);',
    '5AB681': 'eax = fo2_bind_geometry(1,edi,0);',
    '5AD54C': 'eax = fo2_bind_geometry(0,edi,ebx);',
    '5AD5E8': 'eax = fo2_bind_geometry(0,edi,ebx);',
    '5AD614': 'eax = fo2_bind_geometry(1,edi,0);',
    # The engine caches its latest stream, stride and index keys.
    '5AD560': '''ecx = MEM32(esi + 0x14);
    MEM32(0x8DA7AC) = edi;
    MEM32(0x8DA7B0) = ebx;
    eax = fo2_submit_range(0,ecx,MEM32(esp+0xC),MEM16(esi+0x1A),0,0,0);''',
    '5AD623': '''ecx = MEM32(esi + 0x14);
    MEM32(0x8DA7C0) = edi;
    eax = fo2_submit_range(1,ecx,MEM32(esp+0x10),MEM16(esi+0x1A),
                           MEM32(esp+0xC),MEM16(esi+0x20),MEM16(esi+0x18));''',
    '5AB6CC': '''eax = fo2_submit_range(1,4,0,edx,MEM32(esp+0x10),0,ebp);
    edx = MEM32(esp + 0x10);''',
}
# The last queued draw retains storage. Invalidate the engine's binding
# key on final release so reusing its address cannot skip the next bind.
for key in '5ABD09 5ABD51 5ABD96 5ABDDD 5B0C0F 5B0E6F'.split():
    cache = '0x8DA7AC' if key in ('5ABD09', '5ABD96', '5B0E6F') else '0x8DA7C0'
    _BLOCKS[key] = f'''{{ const uint32_t previous = eax;
      eax = fo2_release_geometry(previous);
      if (!eax && MEM32({cache}) == previous) MEM32({cache}) = 0;
    }}'''

# The overlay has a material call before its draw in the same basic block.
_HEADS = {k: 'L_00' + k + ':\n' for k in _BLOCKS}
_HEADS['5AB6CC'] = '    edx = MEM32(esp + 0xC); /* 0x005AB6C8: mov edx, dword ptr [esp + 0xc] */\n'
_READY = ('005ABE26', '005ABE67', '005ABED4', '005ABF4C', '005B0EAA')
_END = '    RECOMP_FLAGS_IN();\n'
_DIGEST = 'a357fb0563cbdaab82dbc2a28fc41308bd7e30aa61d9ae29abe5db255cdf4229'


def geometry_calls(source):
    digest = hashlib.sha256()
    cached = 'fo2_create_geometry(' in source
    edits = []
    for key, head in _HEADS.items():
        if source.count(head) != 1:
            raise ValueError('Missing or repeated geometry block ' + key)
        start = source.index(head) + len(head)
        stop = source.index(_END, start)
        body = '    ' + _BLOCKS[key] + '\n'
        if cached:
            if source[start:stop] != body:
                raise ValueError('Changed native geometry block ' + key)
        else:
            digest.update(source[start:stop].encode())
            edits.append((start, stop, body))
    if not cached:
        if digest.hexdigest() != _DIGEST:
            raise ValueError('Changed geometry lifetime ' + digest.hexdigest())
        for start, stop, body in sorted(edits, reverse=True):
            source = source[:start] + body + source[stop:]
    for pc in _READY:
        native = f'    eax = fo2_geometry_ready(); /* geometry {pc} */'
        if not cached:
            source = source.replace(f'    eax = MEM32(0x8DA788); /* 0x{pc}: mov eax, dword ptr [0x8da788] */', native)
        if source.count(native) != 1:
            raise ValueError('Changed geometry readiness check ' + pc)
    return source


# At reset, a retired key may already be zero while its storage is still
# bound. Let the producer filter redundant unbinds using live bindings.
_RESET_HEAD = '    RECOMP_CALL(sub_005ABCE0); /* 0x005A6282: call 0x5abce0 */\n    RECOMP_FLAGS_IN();\n'
_RESET_END = 'L_005A62DB:\n'
_RESET_DIGEST = '43065fca97cf7fc83286dd6b48a44a29c4b9240e207f54e6c2b81eed0c7b2eff'
_RESET_BODY = """    esi = 0;
    eax = 0;
    if (!fo2_unbind_geometry()) goto L_005A6317;
    MEM32(0x8DA7AC) = 0;
    MEM32(0x8DA7B0) = 0;
    MEM32(0x8DA7C0) = 0;

"""


def geometry_unbind(source):
    if source.count(_RESET_HEAD) != 1 or source.count(_RESET_END) != 1:
        raise ValueError('Missing or repeated geometry reset')
    start = source.index(_RESET_HEAD) + len(_RESET_HEAD)
    stop = source.index(_RESET_END, start)
    old = source[start:stop]
    if old == _RESET_BODY:
        return source
    if hashlib.sha256(old.encode()).hexdigest() != _RESET_DIGEST:
        raise ValueError('Changed geometry reset sequence')
    return source[:start] + _RESET_BODY + source[stop:]
