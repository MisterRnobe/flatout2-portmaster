#!/usr/bin/env python3
"""Add hooks to iOS-only copies of prepared lifted units."""
from pathlib import Path
import sys


def with_autopilot(code):
    # Zoom single-player factory. Keep the local registration and the chosen
    # car. Only the isolated test runner may select the full AI subclass.
    alloc = "PUSH32(esp, 0x6E0u); /* 0x0045DCE6: push 0x6e0 */"
    ctor = "RECOMP_CALL(sub_0046A400); /* 0x0045DCFD: call 0x46a400 */"
    if code.count(alloc) != 1 or code.count(ctor) != 1:
        raise SystemExit("Unexpected local player factory")
    code = code.replace(alloc, """extern int fo2IosAutopilot(void);
    const int pilot = fo2IosAutopilot() && edi == 0 && ebp == 0;
    PUSH32(esp, pilot ? 0xF50u : 0x6E0u);""")
    # Match the allocation and calling convention of 45DD90. The local
    # constructor's stacked player number becomes EAX. Bot profile 1 uses
    # the race difficulty, then the original factory installs the local name.
    return code.replace(ctor, """if (pilot) {
        eax = MEM32(esp);
        ecx = esi;
        unsigned level = MEM32(ebx + 0x470);
        MEM32(esp) = level ? level - 1 : 0;
        PUSH32(esp, 1);
        RECOMP_CALL(sub_004088C0);
        MEM32(eax + 0x36C) = 1;
    } else {
        RECOMP_CALL(sub_0046A400);
    }""")


def main():
    source, output = map(Path, sys.argv[1:])
    code = source.read_text()
    if source.name == "recomp_0004.c":
        code = with_autopilot(code)
    # The lifter can emit the same guest block in multiple dispatch entries.
    sites = {
        "recomp_0004.c": {
            "004622E1": "PUSH32(esp, 0); /* 0x004622E1: push 0 */",
        },
        "recomp_0010.c": {
            "004C9B80": "esp = esp - 0x10u; /* 0x004C9B80: sub esp, 0x10 */",
            "004B99C8": "RECOMP_CALL(sub_004A5DC0); /* 0x004B99C8: call 0x4a5dc0 */",
            "004BF19B": "eax = MEM32(eax); /* 0x004BF19B: mov eax, dword ptr [eax] */",
        },
        "recomp_0012.c": {
            # The host reads the binary digest to validate a joining peer.
            "004E571F": "edi = MEM32(0x8D7800); /* 0x004E571F: mov edi, dword ptr [0x8d7800] */",
        },
        "recomp_0013.c": {
            # The client includes its binary digest in the join request.
            "004EEA29": "edi = MEM32(0x8D7800); /* 0x004EEA29: mov edi, dword ptr [0x8d7800] */",
        },
        "recomp_0014.c": {
            # Capture the digest before the guest encodes it in its working buffer.
            "00502A20": "ecx = MEM32(0x8D7800); /* 0x00502A20: mov ecx, dword ptr [0x8d7800] */",
            "00502AF3": "MEM8(eax + 0x28) = (uint8_t)(0); /* 0x00502AF3: mov byte ptr [eax + 0x28], 0 */",
        },
    }
    for address, instruction in sites[source.name].items():
        line = "    " + instruction
        if line not in code:
            raise SystemExit(f"Missing lifted instruction at 0x{address} in {source}")
        code = code.replace(line, f"    RECOMP_HOOK(0x{address}u);\n" + line)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(code)


if __name__ == "__main__":
    main()
