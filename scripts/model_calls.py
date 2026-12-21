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
    if not tail or hashlib.sha256(region.encode()).hexdigest() != 'e4ad8995ca8c2c5893e748fc7c8c426bbae3d1fef3d41fad401802872653a655':
        raise ValueError('Unexpected Zoom constructor or dispatch entries')
    # Keep one ABI wrapper per exported address. RECOMP_ENTER depends on
    # a literal address for its x87 policy (notably the E058 suffix).
    prologue = region.partition('L_0058D1D0:')[0]
    entries = ['0058D1D0'] + re.findall(r'void sub_(0058....)\(void\)', region)
    wrappers = []
    for address in entries:
        setup = prologue.replace('0x0058D1D0u', f'0x{address}u')
        wrappers.append(f"""void sub_{address}(void) {{{setup}
    RECOMP_FLAGS_OUT();
    RECOMP_REGS_OUT();
    fo2_construct_model(0x{address}u);
    RECOMP_REGS_IN();
    RECOMP_FLAGS_IN();
    RECOMP_FLAGS_OUT();
    RECOMP_RETURN();
}}""")
    return (head + 'extern void fo2_construct_model(uint32_t);\n' +
            '\n\n'.join(wrappers) + '\n\n' + end + tail)


if __name__ == '__main__':
    source, output = map(Path, sys.argv[1:])
    output.parent.mkdir(exist_ok=True, parents=True)
    output.write_text(direct_model_calls(source.read_text()))
