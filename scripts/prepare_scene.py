"""Generate isolated Lua bootstrap/grid assets from a bounded test-scene layout."""
import json
import math
from pathlib import Path


def prepare_scene(config: Path, target: Path):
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
GameFlow.ClearRace()
db.GameFlow.PreRace.Mode=GM_SINGLE_RACE
db.GameFlow.PreRace.Car=cars[1].index
db.GameFlow.PreRace.CarSkin=1
db.GameFlow.PreRace.Level=56
local function parkAI()
if Settings and Settings.Dev and Settings.Dev.EnableAI~=nil then
Settings.Dev.EnableAI=%s
return true
end
return false
end
local ai_ok,ai_applied=false,false
if pcall then ai_ok,ai_applied=pcall(parkAI) end
if ai_ok and ai_applied then LOG("FO2_SCENE: native AI toggle applied")
else LOG("FO2_SCENE: native AI toggle unavailable; cars may drive after the countdown") end
Event:PostEvent(event(EVENT_RACE_BEGIN))
end,onFailed)
end
end
''' % (scene['profile'], 'false' if scene['park_ai'] else 'true')
    grid = '\nif Count==8 and Startpoints and Startpoints[8] then\n'
    for i, spawn in enumerate(spawns, 1):
        x, y, z = spawn['position']
        c, s = math.cos(math.radians(spawn['yaw'])), math.sin(math.radians(spawn['yaw']))
        grid += ('Startpoints[%d].Position={%.6f,%.6f,%.6f}\n'
                 'Startpoints[%d].Orientation={x={%.8f,0,%.8f},y={0,1,0},z={%.8f,0,%.8f}}\n') % (i, x, y, z, i, c, -s, s, c)
    grid += 'FO2TestSceneGridApplied=true\nend\n'
    # Validate everything before touching the session's generated assets.
    (target/'fo2-scene-frontend.lua').write_text(frontend)
    (target/'fo2-scene-grid.lua').write_text(grid)
    (target/'fo2-scene-expected.txt').write_text('8\n'+''.join(' '.join(str(v) for v in p['position'])+'\n' for p in spawns))
    (target/'fo2-scene.json').write_text(json.dumps(scene, indent=2)+'\n')
