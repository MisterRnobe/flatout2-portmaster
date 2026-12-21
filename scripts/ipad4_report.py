"""Check an iPad 4 session log from a running or completed one-shot test."""
import json
import math
from pathlib import Path
import re
import sys

from ios_graphics_options import pilot_motion


def report(log):
    race = log.partition('[FO2 SCENARIO] ready ')[2]
    frames = re.findall(r'Guest frame=(\d+) ([\d.]+) FPS', race)
    points = [tuple(map(float, xyz)) for xyz in re.findall(
        r'\[FO2 PILOT\] local=1 calls=\d+ xyz=(-?\d+\.\d+),(-?\d+\.\d+),(-?\d+\.\d+) ', race)]
    distance = sum(math.dist(a, b) for a, b in zip(points, points[1:]))
    # The first window may include track loading.
    return dict(ready=bool(race), motion=pilot_motion(log), sampled_path_m=round(distance, 1),
                peak_sample_mib=max(map(int, re.findall(r'\[FO2 MEMORY\] footprint=(\d+)', log)), default=None),
                race_fps=[float(fps) for _, fps in frames[1:]],
                crash='[FO2 CRASH]' in log)


if __name__ == '__main__':
    result = report(Path(sys.argv[1]).read_text(errors='replace'))
    print(json.dumps(result, indent=2))
    sys.exit(0 if result['motion'] and not result['crash'] else 1)
