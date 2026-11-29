"""Generate isolated Lua bootstrap/grid assets from a bounded test-scene layout."""
import hashlib
import os
import struct
import zlib
import json
import math
from pathlib import Path


GRID_INDEX = 4389
GRID_REFERENCE_SHA = '4c445b9adc452d2774f8c5e952c814f7f44200290041f888111d92054e328f95'
COMPILED_INDEX = 3071
COMPILED_REFERENCE_SHA = 'd95c32a2c73104852b90227c09240fc83f278db966fb9312e0414a71c980cfaf'
COMPILED_REMAINDER_SHA = 'c899e760fa27f796b72bc6bb93dab3b8cc737592019e258c14c76b48586b30a0'
COMPILED_GRID_OFFSET = 5252


def compiled_scene_payload(original, spawns):
    # This release's binary stage contains Count=8 followed by 8 position/basis
    # records. Preserve the complete surrounding level data byte for byte.
    start = COMPILED_GRID_OFFSET;end = start+8*48
    if len(original) != 6848 or struct.unpack_from('<I', original, start-4)[0] != 8 or hashlib.sha256(original[:start]+original[end:]).hexdigest() != COMPILED_REMAINDER_SHA:
        raise ValueError('Compiled Derby Bowl 2 stage differs from the verified asset')
    result = bytearray(original)
    for i, spawn in enumerate(spawns):
        c, s = math.cos(math.radians(spawn['yaw'])), math.sin(math.radians(spawn['yaw']))
        struct.pack_into('<12f', result, start+i*48, *spawn['position'], c,0,-s, 0,1,0, s,0,c)
    return bytes(result)


def install_compiled_grid(archive, spawns, source_archive=None):
    with archive.open('rb') as stream:
        header = stream.read(24)
        if len(header) != 24: raise ValueError('Truncated scene archive')
        magic, _, data, count, _, table = struct.unpack('<6I', header)
        if magic != 0x31736662 or not COMPILED_INDEX < count < 100000 or table < 24 or table+count*24 > data or data > archive.stat().st_size:
            raise ValueError('Unsupported compiled scene archive')
        stream.seek(table+COMPILED_INDEX*24);flags, offset, raw, packed, _, _ = struct.unpack('<6I', stream.read(24))
        if raw != 6848 or not 0 < packed < 65536 or offset < data or offset+packed > archive.stat().st_size:
            raise ValueError('Invalid compiled stage extent')
        stream.seek(offset);original = stream.read(packed)
        if flags & 1:
            decoder = zlib.decompressobj();original = decoder.decompress(original, raw+1)
            if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
                raise ValueError('Invalid compiled stage compression')
    payload = compiled_scene_payload(original, spawns)
    return patch_startpoints(archive, payload, source_archive=source_archive, index=COMPILED_INDEX, reference_sha=COMPILED_REFERENCE_SHA)


def patch_startpoints(archive, payload, *, source_archive=None, index=GRID_INDEX, reference_sha=GRID_REFERENCE_SHA):
    """Append one replacement to the independent clone; preserve every other record."""
    if archive.is_symlink() or archive.stat().st_nlink != 1:
        raise ValueError('Scene archive must be an independent file, not a link')
    if source_archive is not None and archive.samefile(source_archive):
        raise ValueError('Refusing to patch the source game archive')
    if not 0 < len(payload) < 65536:
        raise ValueError('Invalid start-grid payload size')
    with archive.open('r+b') as stream:
        size = archive.stat().st_size
        header = stream.read(24)
        if len(header) != 24: raise ValueError('Truncated BFS header')
        magic, _, data, count, _, table = struct.unpack('<6I', header)
        if magic != 0x31736662 or not 0 <= index < count or table < 24 or table+count*24 > data or data > size:
            raise ValueError('Unsupported scene BFS index')
        entry = table+index*24
        stream.seek(entry);record = list(struct.unpack('<6I', stream.read(24)))
        flags, offset, raw, packed = record[:4]
        if not 0 < raw < 65536 or not 0 < packed < 65536 or offset < data or offset+packed > size:
            raise ValueError('Invalid reference start-grid extent')
        stream.seek(offset);original = stream.read(packed)
        if flags & 1:
            decoder = zlib.decompressobj();original = decoder.decompress(original, raw+1)
            if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
                raise ValueError('Invalid reference start-grid compression')
        old_sha = hashlib.sha256(original).hexdigest();new_sha = hashlib.sha256(payload).hexdigest()
        if len(original) != raw or old_sha not in (reference_sha, new_sha):
            raise ValueError('Scene grid reference differs from the verified Derby Bowl 2 asset')
        if old_sha != new_sha:
            replacement = zlib.compress(payload, 9) if flags & 1 else payload
            appended = (size+2047)//2048*2048
            if appended+len(replacement) > 0xffffffff: raise ValueError('Scene BFS offset overflow')
            stream.seek(size);stream.write(bytes(appended-size));stream.write(replacement)
            record[1:4] = [appended, len(payload), len(replacement)]
            stream.seek(entry);stream.write(struct.pack('<6I', *record));stream.flush();os.fsync(stream.fileno())
    return dict(index=index, reference_sha=reference_sha, before_sha=old_sha, installed_sha=new_sha)


def prepare_scene(config: Path, target: Path, source_archive=None):
    scene = json.loads(config.read_text())
    if not isinstance(scene, dict): raise ValueError('Scene must be an object')
    if scene.get('level') != 56 or type(scene.get('profile')) is not int or not 1 <= scene['profile'] <= 8:
        raise ValueError('Scene requires Derby Bowl 2 and profile slot 1..8')
    spawns = scene.get('spawns', [])
    if not isinstance(spawns, list) or len(spawns) != 8 or type(scene.get('park_ai')) is not bool:
        raise ValueError('Scene requires eight spawn points and a boolean park_ai')
    for spawn in spawns:
        if not isinstance(spawn, dict): raise ValueError('Invalid spawn object')
        p = spawn.get('position', [])
        if not isinstance(p, list) or len(p) != 3 or any(type(v) not in (int, float) or not math.isfinite(v) or abs(v) > 10000 for v in p):
            raise ValueError('Invalid scene position')
        yaw = spawn.get('yaw')
        if type(yaw) not in (int, float) or not math.isfinite(yaw) or abs(yaw) > 360:
            raise ValueError('Invalid scene yaw')
    for i, a in enumerate(spawns):
        for b in spawns[i+1:]:
            if sum((a['position'][k]-b['position'][k])**2 for k in (0, 2)) < 25:
                raise ValueError('Scene cars must be at least five meters apart')
    frontend = '''
-- Isolated scene bootstrap: native profile-loading callback -> race event.
if not FO2TestSceneStarted and CommandLine and ProfileLoad and Levels and Levels[56] and Levels[56].StagePath=="data/Tracks/Derby/Derby5/A/" then
CommandLine["-profilenr"]="%d"
local originalProfileLoad=ProfileLoad
ProfileLoad=function(slot,onLoaded,onFailed)
ProfileLoad=originalProfileLoad
return originalProfileLoad(slot,function()
local cars=CarlistAllUnlocked()
if not cars or not cars[1] or not cars[1].index then LOG("FO2_SCENE: no unlocked car");return end
FO2TestSceneStarted=true
-- Native GlobalRules field used by both derby AI and car idle-reset checks.
%s
GameFlow.ClearRace()
db.GameFlow.PreRace.Mode=GM_SINGLE_RACE
db.GameFlow.PreRace.Car=cars[1].index
db.GameFlow.PreRace.CarSkin=1
db.GameFlow.PreRace.Level=56
Event:PostEvent(event(EVENT_RACE_BEGIN))
end,onFailed)
end
end
''' % (scene['profile'], 'Settings.GlobalRules.DerbyStandingStillResetTimeMs=2147483647' if scene['park_ai'] else '')
    grid = '\nif Count==8 and Startpoints and Startpoints[8] then\n'
    for i, spawn in enumerate(spawns, 1):
        x, y, z = spawn['position']
        c, s = math.cos(math.radians(spawn['yaw'])), math.sin(math.radians(spawn['yaw']))
        grid += ('Startpoints[%d].Position={%.6f,%.6f,%.6f}\n'
                 'Startpoints[%d].Orientation={x={%.8f,0,%.8f},y={0,1,0},z={%.8f,0,%.8f}}\n') % (i, x, y, z, i, c, -s, s, c)
    grid += 'FO2TestSceneGridApplied=true\nend\n'
    declarative = 'Count = 8\n\nStartpoints = {\n'
    for i, spawn in enumerate(spawns, 1):
        x, y, z = spawn['position'];c, sn = math.cos(math.radians(spawn['yaw'])), math.sin(math.radians(spawn['yaw']))
        declarative += ('[%d]={Position={%.6f,%.6f,%.6f},Orientation={x={%.8f,0,%.8f},y={0,1,0},z={%.8f,0,%.8f}}},\n') % (i,x,y,z,c,-sn,sn,c)
    declarative += '}\n'
    # Validate and install the actual runtime stage first, not just its editor BED.
    compiled = install_compiled_grid(target/'data.bfs', spawns, source_archive)
    installed = patch_startpoints(target/'data.bfs', declarative.encode('ascii'), source_archive=source_archive)
    installed['compiled_stage'] = compiled
    (target/'fo2-scene-startpoints.bed').write_text(declarative)
    (target/'fo2-scene-grid-installed.json').write_text(json.dumps(installed, indent=2)+'\n')
    (target/'fo2-scene-grid-installed.txt').write_text('FO2_SCENE_GRID_V2\n3071\n')
    # Validate everything before touching the session's generated assets.
    (target/'fo2-scene-frontend.lua').write_text(frontend)
    (target/'fo2-scene-grid.lua').write_text(grid)
    (target/'fo2-scene-ai.txt').write_text(('1' if scene['park_ai'] else '0')+'\n')
    (target/'fo2-scene-expected.txt').write_text('8\n'+''.join(' '.join(str(v) for v in p['position'])+'\n' for p in spawns))
    (target/'fo2-scene.json').write_text(json.dumps(scene, indent=2)+'\n')
