"""Shared launch options for the Simulator and physical-device runners."""


def add_graphics_options(parser):
    parser.add_argument('--render', choices=('960x540', '1280x720', '1920x1080'))
    parser.add_argument('--fps', choices=(30, 60), type=int)
    parser.add_argument('--drawables', choices=(2, 3), type=int, help='Override the Metal drawable pool in a benchmark')
    parser.add_argument('--ssr', action='store_true', help='Enable experimental screen-space reflections for this run')
    parser.add_argument('--benchmark', action='store_true', help='Measure an isolated automatic race')


def graphics_arguments(parser, options, mode):
    if options.benchmark and mode != 'race':
        parser.error('--benchmark requires race mode')
    if (options.render or options.fps or options.ssr) and mode not in ('play', 'race'):
        parser.error('Graphics options require play or race mode')
    if options.drawables and not options.benchmark:
        parser.error('--drawables requires --benchmark')
    launch = []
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
