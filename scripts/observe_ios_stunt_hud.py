#!/usr/bin/env python3
"""Add HUD observers to an iOS-only copy of the prepared lifted unit."""
from pathlib import Path
import sys


def main():
    source, output = map(Path, sys.argv[1:])
    code = source.read_text()
    call = "    RECOMP_CALL(sub_004A5DC0); /* 0x004B99C8: call 0x4a5dc0 */"
    if call not in code:
        raise SystemExit(f"Missing lifted PRESS_TO_END HUD call in {source}")
    # The lifter can emit the same guest block in multiple dispatch entries.
    code = code.replace(call, "    RECOMP_HOOK(0x004B99C8u);\n" + call)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(code)


if __name__ == "__main__":
    main()
