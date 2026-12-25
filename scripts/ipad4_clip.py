"""Instrument only the iPad build copy of the triangle/box collision unit."""
from pathlib import Path
import hashlib
import sys


def adapt_tree(code):
    entry = code.index('void sub_00570040(void) {')
    start = code.index('L_00570542:', entry)
    end = code.index('L_00570755:', start)
    walk = code[start:end]
    if (end > code.index('\n}', entry) or hashlib.sha256(walk.encode()).hexdigest() !=
            '4138d695e13f4c032bbf740f73afaf5575a0563709a70603703ba79e012ce314'):
        raise ValueError('Unexpected tree layout')
    # EDI already points at the 32-byte slot. Six auxiliary frame pointers
    # are private to the original push/pop pair and balance at depth zero.
    # Leave all four back edges, including flag publication, in the lift.
    walk = walk.replace('L_00570691:', r'''L_00570691:
    if (fo2TreeMode) {
        memcpy(ADDR(edi),ADDR(esp+0xdc),12);
        memcpy(ADDR(edi+12),ADDR(esp+0x50),12);
        MEM32(edi+eax*4)=ecx;
        edx=MEM32(esp+0x1c);
        MEM32(edi+24)=ebx+8;
        MEM32(esp+0x24)++;
        esi=MEM32(ebp+12);
        edi+=32;
        goto L_00570722;
    }''')
    walk = walk.replace('L_005705BC:', r'''L_005705BC:
    if (fo2TreeMode) {
        MEM32(esp+0x24)=eax-1;
        edi-=32;
        memcpy(ADDR(esp+0xdc),ADDR(edi),12);
        memcpy(ADDR(esp+0x50),ADDR(edi+12),12);
        ebx=MEM32(edi+24);
        eax=MEM32(edi+16);
        ecx=MEM32(edi+20);
        _flag_a=_flag_b=ebx;
        _cf=0;
        _flag_k=FK_TEST;
        goto fo2TreeResume;
    }''')
    marker = '    RECOMP_BACKEDGE();\n    if (TEST_NZ(_flag_a, _flag_b)) goto L_00570542; /* 0x0057063D:'
    if walk.count(marker) != 1:
        raise ValueError('Unexpected tree pop continuation')
    walk = walk.replace(marker, 'fo2TreeResume:\n'+marker)
    return code[:start]+walk+code[end:]


def adapt_readers(code):
    site = '    RECOMP_ICALL(MEM32(ecx * 4 + 0x69BD28)); /* 0x0056D44B: call dword ptr [ecx*4 + 0x69bd28] */'
    if code.count(site) != 1:
        raise ValueError('Unexpected reader dispatch')
    # Preserve the dynamic call ABI. Only bypass lookup for observed readers.
    targets = ('0056D1C0', '0056D330', '0056CE10')
    cases = ''.join(f'        case 0x{addr}u: sub_{addr}(); break;\n' for addr in targets)
    return code.replace(site, r'''    {
        uint32_t reader=MEM32(ecx * 4 + 0x69BD28);
        if (fo2ReaderMode && (reader==0x0056D1C0u || reader==0x0056D330u || reader==0x0056CE10u)) {
            NFS_ICALL_RECORD(reader);
            NFS_ICALL_COUNT();
            NFS_CALLER_SAVE
            PUSH32(esp, RECOMP_RETADDR);
            RECOMP_FLAGS_OUT();
            RECOMP_REGS_OUT();
            nfs_icall_va=reader;
            switch (reader) {
''' + cases + r'''            }
            RECOMP_REGS_IN();
            NFS_CALLER_RESTORE
        } else {
            RECOMP_ICALL(reader);
        }
    }''')


def adapt_decode(code):
    # The lift has five overlapping entry points. Only modify the full
    # sub_00570040, whose loop always starts with all three vertices.
    entry = code.index('void sub_00570040(void) {')
    if not code[:entry].rsplit('#define NFS_LW_T ', 1)[-1].startswith('float\n'):
        raise ValueError('Unexpected triangle precision')
    start = code.index('L_00570800:', entry)
    end = code.index('L_00570847:', start)
    if (end > code.index('\n}', entry) or
            hashlib.sha256(code[start:end].encode()).hexdigest() !=
            '3a145d0845bfb586047c7d20a8837aa659ebd621791504cd3951d18e7d03b633'):
        raise ValueError('Unexpected triangle decode layout')
    # Preserve the three back edges. If a scheduled yield could occur,
    # execute the original loop including the hook and register publication.
    before = r'''
    float fo2Decoded[12];
    int32_t fo2Last=0;
    int fo2Decode=fo2DecodeMode;
    if (fo2Decode && recomp_yield_hook && g_backedges>=RECOMP_YIELD_EVERY-3u)
        fo2Decode=0;
    if (fo2Decode) {
        float* output=fo2Decode==1 ? fo2Decoded : (float*)ADDR(esp+0x1f0);
        fo2Last=fo2DecodeTriangle(output,(const float*)ADDR(esi+12),
            (const void*)ADDR(MEM32(edx)),(const void*)ADDR(MEM32(edx+4)),
            (const void*)ADDR(MEM32(edx+8)));
        if (fo2Decode==2) {
            g_backedges+=3;
            MEM32(esp+0x18)=(uint32_t)fo2Last;
            // EAX/EBX/ECX/EDX are assigned again before any use at 570847.
            edi=0;
            _flag_a=1; _flag_b=1; _flag_k=FK_DEC; _cf=0;
            goto L_00570847;
        }
    }
'''
    after = r'''
    if (fo2Decode==1)
        fo2DecodeAudit(fo2Decoded,(const float*)ADDR(esp+0x1f0),
                       MEM32(esp+0x18)==(uint32_t)fo2Last);
'''
    return code[:start] + before + code[start:end] + after + code[end:]


def adapt(code):
    code = adapt_readers(adapt_tree(adapt_decode(code)))
    entry = '    edi = esp + 0x240; /* 0x00571123: lea edi, [esp + 0x240] */'
    end = 'L_00571B83:'
    reject = 'L_0057208D:'
    success = '    eax = 1; /* 0x0057207D: mov eax, 1 */'
    for marker in ('void sub_00571080(void) {', entry, end, success, reject):
        if code.count(marker) != 1:
            raise ValueError(f'Unexpected triangle kernel layout: {marker}')
    start = code.index(entry)
    finish = code.index(end)
    if not code.index('void sub_00571080(void) {') < start < finish < code.index(success) < code.index(reject):
        raise ValueError('Triangle kernel moved')
    # The prologue has copied the three vertices and saved the registers.
    # The x87 stack is balanced at both continuations. The lifted tail uses
    # EBX, ESI, count and the three saved box-space vertices for depth.
    setup = r'''
    Fo2Contact contact;
    int contactStatus = -1;
    uint64_t contactBegin = 0, contactMiddle = 0;
    if (fo2ClipMode >= 3) {
        if (fo2ClipMode == 3) contactBegin=mach_absolute_time();
        Fo2Polygon polygon;
        const void* tri=(void*)ADDR(esp+0x90);
        const void* halfSize=(void*)ADDR(esi);
        int n=fo2ClipTriangle(&polygon,tri,(void*)ADDR(MEM32(ebp+0x18)),halfSize);
        contactStatus=n;
        if (n>0) contactStatus=fo2FinishContact(&contact,&polygon,n,tri,
            (void*)ADDR(MEM32(ebp+0x1C)),halfSize,(void*)ADDR(MEM32(ebp+0x14)),
            MEM32(ebp+0x10),MEM32(ebp+0xC),MEM32(ebp+0x24)!=0);
        if (fo2ClipMode == 3) contactMiddle=mach_absolute_time();
        else if (contactStatus>=0) {
            if (!contactStatus) goto L_0057208D;
            memcpy((void*)ADDR(MEM32(ebp+8)),&contact,sizeof contact);
            goto fo2_contact_done;
        }
    }
    Fo2Polygon clipped;
    int clippedCount = -1;
    uint64_t clipBegin = 0, clipMiddle = 0;
    if (fo2ClipMode == 1 || fo2ClipMode == 2) {
        if (fo2ClipMode == 1) clipBegin = mach_absolute_time();
        clippedCount = fo2ClipTriangle(&clipped, (void*)ADDR(esp+0x90),
            (void*)ADDR(MEM32(ebp+0x18)), (void*)ADDR(esi));
        if (fo2ClipMode == 1) clipMiddle = mach_absolute_time();
        else if (clippedCount >= 0) {
            if (!clippedCount) goto L_0057208D;
            ebx = esp+0x140;
            MEM32(esp+0x40) = clippedCount;
            memcpy((void*)ADDR(esp+0x128), clipped.original, 24);
            memcpy((void*)ADDR(esp+0x11C), clipped.original+2, 12);
            for (int i=0; i<clippedCount; ++i)
                memcpy((void*)ADDR(ebx+16*i), clipped.vertices+i, 12);
            goto L_00571B83;
        }
    }
'''
    code = code.replace(success, '''
    if (fo2ClipMode == 3)
        fo2ContactAudit(&contact,contactStatus,(void*)ADDR(MEM32(ebp+8)),
                        MEM32(ebp+0x24)!=0,contactBegin,contactMiddle);
fo2_contact_done:
''' + success)
    # Early failures unwind zero or two x87 entries before the reject label.
    # Do not count later backface rejection as a second clipping result.
    code = code.replace(reject, reject + '''
    if (fo2ClipMode == 3)
        fo2ContactAudit(&contact,contactStatus,NULL,MEM32(ebp+0x24)!=0,contactBegin,contactMiddle);
    if (fo2ClipMode == 1 && clipMiddle)
        fo2ClipAudit(&clipped,clippedCount,0,NULL,NULL,clipBegin,clipMiddle);
''')
    code = code.replace(end, end + '''
    if (fo2ClipMode == 1) {
        fo2ClipAudit(&clipped,clippedCount,MEM32(esp+0x40),(void*)ADDR(ebx),
                     (void*)ADDR(esp+0x11C),clipBegin,clipMiddle);
        clipMiddle=0;
    }
''')
    return code[:start] + setup + code[start:]


if __name__ == '__main__':
    source, output = map(Path, sys.argv[1:])
    output.write_text(adapt(source.read_text()))
