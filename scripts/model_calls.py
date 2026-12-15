"""Generate the FAC1-only constructor from the verified, hooked Zoom lift."""
import hashlib
from pathlib import Path
import re
import sys


def direct_model_calls(source):
    start = 'void sub_0058D1D0(void) {'
    end = 'void sub_0058E28E(void) {'
    head, _, rest = source.partition(start)
    region, _, tail = rest.partition(end)
    # Includes the 16 independently lifted suffixes. Never discard unknown
    # instructions or a new dispatch entry when the private lift changes.
    if not tail or hashlib.sha256(region.encode()).hexdigest() != '28a3eaf2eae1e2d26719609184b80a84b649d55fc4d6aff78707f0510c3cdac1':
        raise ValueError('Unexpected Zoom constructor or dispatch entries')
    body = region.partition('\n}')[0]

    def cut(first, last, site):
        nonlocal body
        i = body.index(first)
        j = body.index(last, i)
        body = body[:i] + f'    fo2_model_failure(0x0058{site}u);\n' + body[j:]

    # Transfer the live register frame around C++ calls into Zoom.
    def bridge(call):
        return f"""    RECOMP_FLAGS_OUT();
    RECOMP_REGS_OUT();
    {call}
    RECOMP_REGS_IN();
    RECOMP_FLAGS_IN();
"""

    i = body.index('L_0058D2A1:')
    j = body.index('L_0058D569:', i)
    body = body[:i] + bridge('fo2_model_build_materials(esp,MEM32(ebp + 8));') + body[j:]

    # D5E0 resumes at the current stream. D7D1 has already finished it.
    i = body.index('    eax = MEM32(esp + 0xD0); /* 0x0058D582:')
    j = body.index('L_0058D7E3:', i)
    build = bridge('fo2_model_build_streams(esp,MEM32(ebp + 8),0);')
    resume = bridge('fo2_model_build_streams(esp,MEM32(ebp + 8),edi);')
    body = body[:i] + build + """    goto L_0058D7E3;
L_0058D7D1:
    edi += 20;
    if (--MEM32(esp + 0x1C) == 0) goto L_0058D7E3;
L_0058D5E0:
""" + resume + body[j:]

    # The direct adapters jump past these blocks. A declined adapter must
    # stop before any allocations or file reads can resume with stale data.
    cut('    goto L_0058D890; /* 0x0058D888:', 'L_0058DA06:', 'D888')
    # Preserve the zero-count branches and publication sites. The result
    # must replace EAX after the register reload, which restores old EAX.
    for section, (first, last) in enumerate([('D7FF','D86D'), ('DA1F','DA74'),
                                             ('DCC5','DD40'), ('E014','E058')]):
        i = body.index('L_0058'+first+':')
        j = body.index('L_0058'+last+':', i)
        block = 'L_0058'+first+':\n    {\n'
        block += bridge(f'uint32_t rows = fo2_model_array(esp,{section},eax,0);')
        block += '    eax = rows;\n    }\n'
        if section == 1:
            block += '    goto L_0058DA74;\nL_0058DA50:\n'
            block += bridge('fo2_model_array(esp,1,edx,ecx);')
            block += '    eax = edi;\n'
        body = body[:i] + block + body[j:]

    # Fill all links and mesh group counts from the validated index.
    for kind, first, last in [(0,'DA94','DCA2'), (1,'DD60','DFF5'), (2,'E072','E22C')]:
        i = body.index('L_0058'+first+':')
        j = body.index('L_0058'+last+':', i)
        labels = 'L_0058'+first+':\n'
        if kind == 0:
            # Secondary entries inside vector growth can reconstruct the
            # current group from the immutable table and reuse its storage.
            labels += 'L_0058DBB0:\nL_0058DBF5:\nL_0058DC45:\n'
        call = f'fo2_model_build_nodes(esp,MEM32(ebp + 8),{kind});'
        body = body[:i] + labels + bridge(call) + body[j:]

    # Keep the asynchronous I/O drain in the seven scalar call sites.
    words = re.findall(r'RECOMP_CALL\(sub_0054C5A0\); /\* 0x0058(....):', body)
    if words != ['D21E','D28B','D57D','D7F2','DA12','DCAE','E001']:
        raise ValueError('Unexpected model read sites')
    for word in words:
        read = f'    RECOMP_CALL(sub_0054C5A0); /* 0x0058{word}: call 0x54c5a0 */\n    RECOMP_FLAGS_IN();'
        if body.count(read) != 1:
            raise ValueError('Missing scalar call at '+word)
        body = body.replace(read, read + f'\n    fo2_model_require_word(esp,0x0058{word}u);')

    # Share the constructor's register frame and labels across dispatch
    # entries. Four entries inside the removed surface loop cannot resume.
    entries = ['0058D1D0'] + re.findall(r'void sub_(0058....)\(void\)', region)
    cases, wrappers = [], []
    # E058 uses the global x87 window. Keep its own prologue and only
    # the final direct node loop and cleanup, as in the original suffix.
    prologue = body.partition('L_0058D1D0:')[0]
    suffix = prologue.replace('0x0058D1D0u', '0x0058E058u') + body[body.index('L_0058E058:'):]
    for address in entries:
        if address == '0058E058':
            wrappers.append('void sub_0058E058(void) {' + suffix + '\n}')
            continue
        if address not in ('0058D890','0058D940','0058D9AF','0058D9EE'):
            if f'L_{address}:' not in body:
                raise ValueError('Lost constructor entry '+address)
            cases.append(f'    case 0x{address}u: goto L_{address};')
        wrappers.append(f'void sub_{address}(void) {{ fo2_construct_model(0x{address}u); }}')
    dispatch = ['    RECOMP_ENTER(0x0058D1D0u);',
                '#if defined(NFS_TRACK_CUR_FUNC) && !defined(NFS_COUNT_CALLS)',
                '    NFS_SET_CUR_FUNC(entry);', '#endif',
                '    switch (entry) {', *cases,
                '    default: fo2_model_failure(entry);', '    }']
    body = body.replace('    RECOMP_ENTER(0x0058D1D0u);', '\n'.join(dispatch))
    return (head + 'extern void fo2_model_failure(uint32_t) __attribute__((noreturn));\n'
            'extern void fo2_model_require_word(uint32_t,uint32_t);\n'
            'extern void fo2_model_build_materials(uint32_t,uint32_t);\n'
            'extern void fo2_model_build_streams(uint32_t,uint32_t,uint32_t);\n'
            'extern uint32_t fo2_model_array(uint32_t,unsigned,uint32_t,uint32_t);\n'
            'extern void fo2_model_build_nodes(uint32_t,uint32_t,unsigned);\n'
            'static void fo2_construct_model(uint32_t entry) {' + body + '\n}\n\n' +
            '\n'.join(wrappers) + '\n\n' + end + tail)


if __name__ == '__main__':
    source, output = map(Path, sys.argv[1:])
    output.parent.mkdir(exist_ok=True, parents=True)
    output.write_text(direct_model_calls(source.read_text()))
