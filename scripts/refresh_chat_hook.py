"""Add the chat display hook to an already lifted Zoom executable."""
from pathlib import Path
from tempfile import NamedTemporaryFile


def refresh(folder: Path) -> Path:
    path = folder / 'recomp_0014.c'
    source = path.read_text()
    instruction = '    RECOMP_CALL(sub_0060048F); /* 0x004FF41A: call 0x60048f */'
    hook = '    RECOMP_HOOK(0x004FF41Au);\n'
    if source.count(instruction) != 1:
        raise ValueError(f'Unexpected TextChat:GetLineText in {path}')
    if hook + instruction not in source:
        with NamedTemporaryFile(dir=folder, mode='w', delete=False) as staged:
            staged.write(source.replace(instruction, hook + instruction))
        Path(staged.name).replace(path)
    return path
