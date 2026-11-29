#!/usr/bin/env python3
"""Refresh the one cached lifted function affected by the scene AI hook config."""
from pathlib import Path

HOOK = 'RECOMP_HOOK(0x00409520u);'
SKIP = HOOK+' { extern uint32_t g_recomp_skip_function; if (g_recomp_skip_function) { g_recomp_skip_function = 0; RECOMP_FLAGS_OUT(); esp += 8; RECOMP_RETURN(); } }'
MARKER = 'int fo2_scene_ai_hook_version = 1;'


def refresh(folder):
    candidates = [p for p in folder.glob('recomp_*.c') if 'void sub_00409520(void)' in p.read_text()]
    if len(candidates) != 1: raise ValueError('Expected one lifted AI-control function')
    path = candidates[0];source = path.read_text();before = source
    start = source.index('void sub_00409520(void)');end = source.find('\nvoid sub_', start+1)
    end = len(source) if end < 0 else end
    body = source[start:end]
    if '0x0040995E: ret 4' not in body or 'MEM32(edi + 0x33C)' not in body:
        raise ValueError('AI-control function differs from the verified Zoom release')
    if SKIP not in body:
        if HOOK in body: raise ValueError('Unexpected AI hook stack cleanup')
        anchor = 'L_00409520:\n'
        if body.count(anchor) != 1: raise ValueError('AI entry label missing')
        body = body.replace(anchor, anchor+'    '+SKIP+'\n', 1)
        source = source[:start]+body+source[end:]
    if MARKER not in source: source += '\n'+MARKER+'\n'
    if source != before: path.write_text(source)
    print(path)


if __name__ == '__main__':
    refresh(Path(__file__).resolve().parents[1]/'work/gen')
