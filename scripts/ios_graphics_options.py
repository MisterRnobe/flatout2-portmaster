"""Shared launch options for the Simulator and physical-device runners."""


def add_graphics_options(parser):
    parser.add_argument('--render', choices=('960x540', '1280x720', '1920x1080'))
    parser.add_argument('--fps', choices=(30, 60), type=int)
    parser.add_argument('--benchmark', action='store_true', help='Measure an isolated automatic race')


def graphics_arguments(parser, options, mode):
    if options.benchmark and mode != 'race':
        parser.error('--benchmark requires race mode')
    if (options.render or options.fps) and mode not in ('play', 'race'):
        parser.error('--render and --fps require play or race mode')
    launch = []
    if options.render:
        launch.append(f'--ios-render={options.render}')
    if options.fps:
        launch.append(f'--ios-fps={options.fps}')
    if options.benchmark:
        launch.append('--ios-benchmark')
    return launch
