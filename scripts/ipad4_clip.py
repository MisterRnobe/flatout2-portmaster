"""Instrument only the iPad build copy of the triangle/box collision unit."""
from pathlib import Path
import sys


def adapt(code):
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
