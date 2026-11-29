#!/usr/bin/env python3
"""Add HUD observers to an iOS-only copy of the prepared lifted unit."""
from pathlib import Path
import sys


def main():
    source, output = map(Path, sys.argv[1:])
    code = source.read_text()
    # The lifter can emit the same guest block in multiple dispatch entries.
    sites = {
        "004B99C8": "RECOMP_CALL(sub_004A5DC0); /* 0x004B99C8: call 0x4a5dc0 */",
        "004BF19B": "eax = MEM32(eax); /* 0x004BF19B: mov eax, dword ptr [eax] */",
    }
    for address, instruction in sites.items():
        line = "    " + instruction
        if line not in code:
            raise SystemExit(f"Missing lifted stunt HUD instruction at 0x{address} in {source}")
        code = code.replace(line, f"    RECOMP_HOOK(0x{address}u);\n" + line)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(code)


if __name__ == "__main__":
    main()
