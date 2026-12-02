#!/usr/bin/env python3
"""Add hooks to iOS-only copies of prepared lifted units."""
from pathlib import Path
import sys


def main():
    source, output = map(Path, sys.argv[1:])
    code = source.read_text()
    # The lifter can emit the same guest block in multiple dispatch entries.
    sites = {
        "recomp_0004.c": {
            "004622DA": "edi = MEM32(eax * 4 + 0x8DD040); /* 0x004622DA: mov edi, dword ptr [eax*4 + 0x8dd040] */",
            "004622E1": "PUSH32(esp, 0); /* 0x004622E1: push 0 */",
        },
        "recomp_0010.c": {
            "004C9B80": "esp = esp - 0x10u; /* 0x004C9B80: sub esp, 0x10 */",
            "004B99C8": "RECOMP_CALL(sub_004A5DC0); /* 0x004B99C8: call 0x4a5dc0 */",
            "004BF19B": "eax = MEM32(eax); /* 0x004BF19B: mov eax, dword ptr [eax] */",
        },
        "recomp_0017.c": {
            # Lua reader exit, after the base script has reached the checksum callback.
            "00524294": "eax = esi; /* 0x00524294: mov eax, esi */",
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
