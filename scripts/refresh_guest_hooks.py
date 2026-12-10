"""Add shared runtime hooks to already lifted Zoom game code."""
from pathlib import Path
from tempfile import NamedTemporaryFile


SHARED_HOOKS = {
    'recomp_0004.c': {
        '004622DA': 'edi = MEM32(eax * 4 + 0x8DD040); /* 0x004622DA: mov edi, dword ptr [eax*4 + 0x8dd040] */',
    },
    'recomp_0014.c': {
        '004FF087': 'edx = eax; /* 0x004FF087: mov edx, eax */',
        '004FF405': 'RECOMP_CALL(sub_004FF1D0); /* 0x004FF405: call 0x4ff1d0 */',
        '004FF41A': 'RECOMP_CALL(sub_0060048F); /* 0x004FF41A: call 0x60048f */',
        '005021D8': 'eax = MEM32(0x8D7800); /* 0x005021D8: mov eax, dword ptr [0x8d7800] */',
        '00502185': 'esi = POP32_VAL(esp); /* 0x00502185: pop esi */',
    },
    'recomp_0017.c': {
        '00524294': 'eax = esi; /* 0x00524294: mov eax, esi */',
    },
}


def refresh_unit(path: Path) -> Path:
    source = path.read_text()
    updated = source
    sites = SHARED_HOOKS[path.name]
    for address, statement in sites.items():
        instruction = '    ' + statement
        hook = f'    RECOMP_HOOK(0x{address}u);\n'
        if instruction not in source:
            raise ValueError(f'Missing guest instruction at 0x{address} in {path}')
        # A lifted block can appear in more than one dispatch entry.
        unhooked = updated.replace(hook + instruction, instruction)
        updated = unhooked.replace(instruction, hook + instruction)
    if updated != source:
        with NamedTemporaryFile(dir=path.parent, mode='w', delete=False) as staged:
            staged.write(updated)
        Path(staged.name).replace(path)
    return path


def refresh(folder: Path) -> list[Path]:
    return [refresh_unit(folder / unit) for unit in SHARED_HOOKS]
