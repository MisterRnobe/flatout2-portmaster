"""List private game assets needed by the iOS device and Simulator helpers."""
from pathlib import Path


def game_files(game: Path, runtime_only: bool = False) -> tuple[str, ...]:
    names = ['FlatOut2.exe', 'd3dx9_30.dll', 'filesystem']
    if not runtime_only:
        manifest = game / 'filesystem'
        if not manifest.is_file():
            raise ValueError(f'Missing local game asset: {manifest}')
        archives = [line.strip() for line in manifest.read_text(encoding='utf-8-sig').splitlines()
                    if line.strip()]
        if not archives:
            raise ValueError(f'No game archives listed in {manifest}')
        for name in archives:
            if Path(name).name != name or '\\' in name or ':' in name or Path(name).suffix.lower() != '.bfs':
                raise ValueError(f'Invalid archive name in {manifest}: {name!r}')
        names.extend(dict.fromkeys(archives))
    for name in names:
        if not (game / name).is_file():
            raise ValueError(f'Missing local game asset: {game / name}')
    return tuple(names)
