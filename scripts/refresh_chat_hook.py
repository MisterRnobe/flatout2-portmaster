"""Add the chat hooks to an already lifted Zoom executable."""
from pathlib import Path
from tempfile import NamedTemporaryFile


def refresh(folder: Path) -> Path:
    path = folder / 'recomp_0014.c'
    source = path.read_text()
    updated = source
    sites = {
        '004FF087': 'edx = eax; /* 0x004FF087: mov edx, eax */',
        '004FF405': 'RECOMP_CALL(sub_004FF1D0); /* 0x004FF405: call 0x4ff1d0 */',
        '004FF41A': 'RECOMP_CALL(sub_0060048F); /* 0x004FF41A: call 0x60048f */',
    }
    for address, statement in sites.items():
        instruction = '    ' + statement
        hook = f'    RECOMP_HOOK(0x{address}u);\n'
        if source.count(instruction) != 1:
            raise ValueError(f'Unexpected chat instruction at 0x{address} in {path}')
        if hook + instruction not in source:
            updated = updated.replace(instruction, hook + instruction)
    if updated != source:
        with NamedTemporaryFile(dir=folder, mode='w', delete=False) as staged:
            staged.write(updated)
        Path(staged.name).replace(path)
    return path
