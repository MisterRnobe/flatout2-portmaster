#!/usr/bin/env python3
"""Add HUD observers to an iOS-only copy of the prepared lifted unit."""
from pathlib import Path
import sys


def main():
    source, output = map(Path, sys.argv[1:])
    code = source.read_text()
    for address, callee, target in (
        ("004B99C8", "004A5DC0", "4a5dc0"),  # PRESS_TO_END
        ("004BF54D", "0054E820", "54e820"),  # Stunt action hint
    ):
        call = f"    RECOMP_CALL(sub_{callee}); /* 0x{address}: call 0x{target} */"
        if call not in code:
            raise SystemExit(f"Missing lifted stunt HUD call at 0x{address} in {source}")
        # The lifter can emit the same guest block in multiple dispatch entries.
        code = code.replace(call, f"    RECOMP_HOOK(0x{address}u);\n" + call)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(code)


if __name__ == "__main__":
    main()
