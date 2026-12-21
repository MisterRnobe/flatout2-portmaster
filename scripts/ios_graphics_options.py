"""Shared launch options for the Simulator and physical-device runners."""


import math
import re


def pilot_motion(log):
    """Require the local AI control method and actual motion after race readiness."""
    _, ready, race = log.partition('[FO2 SCENARIO] ready ')
    if not ready:
        return None
    samples = []
    for line in race.splitlines():
        match = re.fullmatch(r'\[FO2 PILOT\] local=1 calls=(\d+) xyz=([^ ]+) gas=([^ ]+) brake=[^ ]+ steer=([^ ]+)', line)
        if not match:
            continue
        try:
            calls = int(match[1])
            xyz = tuple(map(float, match[2].split(',')))
            gas, steer = float(match[3]), float(match[4])
        except ValueError:
            continue
        if len(xyz) != 3 or not all(map(math.isfinite, (*xyz, gas, steer))):
            continue
        if samples and calls <= samples[-1][0]:
            return None
        samples.append((calls, xyz, gas, steer))
    if len(samples) < 3 or not any(gas > .1 for _, _, gas, _ in samples):
        return None
    displacement = max(math.dist(samples[0][1], xyz) for _, xyz, _, _ in samples)
    steering = [steer for _, _, _, steer in samples]
    if displacement < 50 or max(steering) - min(steering) < .02:
        return None
    return dict(local_player=1, samples=len(samples), displacement_m=round(displacement, 1),
                steering_range=[min(steering), max(steering)])


def add_graphics_options(parser):
    parser.add_argument('--render', choices=('960x540', '1280x720', '1920x1080'))
    parser.add_argument('--fps', choices=(30, 60), type=int)
    parser.add_argument('--drawables', choices=(2, 3), type=int, help='Override the Metal drawable pool in a benchmark')
    parser.add_argument('--ssr', action='store_true', help='Enable experimental screen-space reflections for this run')
    parser.add_argument('--autopilot', action='store_true', help='Use the game bot driver for the local car in race mode')
    parser.add_argument('--benchmark', action='store_true', help='Measure an isolated automatic race')


def graphics_arguments(parser, options, mode):
    if options.autopilot and mode != 'race':
        parser.error('--autopilot requires race mode')
    if options.benchmark and mode != 'race':
        parser.error('--benchmark requires race mode')
    if (options.render or options.fps or options.ssr) and mode not in ('play', 'race'):
        parser.error('Graphics options require play or race mode')
    if options.drawables and not options.benchmark:
        parser.error('--drawables requires --benchmark')
    launch = ['--ios-autopilot'] if options.autopilot else []
    if options.render:
        launch.append(f'--ios-render={options.render}')
    if options.fps:
        launch.append(f'--ios-fps={options.fps}')
    if options.ssr:
        launch.append('--ios-ssr')
    if options.benchmark:
        launch.append('--ios-benchmark')
    if options.drawables:
        launch.append(f'--ios-drawables={options.drawables}')
    return launch
