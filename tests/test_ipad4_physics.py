import io
import unittest
from contextlib import redirect_stdout
from unittest.mock import patch

from scripts import ipad4_physics as physics


def launch(mode):
    t,r,d,c,w = physics.MODES[mode]
    return (f'[FO2 PHYSICS] preset=physics-{mode} tree={t} readers={r} decode={d} contact={c} wheels={w}\n'
            '[FO2 IOS] one-shot race 960x540 30 FPS autopilot=1\n')


class PhysicsTest(unittest.TestCase):
    @patch.object(physics, 'frames')
    def test_require_coverage_and_no_late_errors(self, frames):
        start = (launch('check')+'[FO2 CONTACT] calls=1 errors=0\n[FO2 DECODE] calls=1 errors=0\n')
        line = '[FO2 WHEEL] part={} calls=1 errors=0\n'
        log = start+''.join(line.format(p) for p in ('terrain','face','edge','plane'))
        physics.audit(log)
        frames.assert_called_once_with(log)
        face=log+'[FO2 WHEEL] part=face calls=150 errors=3\n'
        with self.assertRaises(ValueError):
            physics.audit(face)
        physics.audit(face,lifted_face=True)
        with self.assertRaises(ValueError):
            physics.audit(face+'[FO2 WHEEL] part=edge calls=150 errors=1\n',lifted_face=True)
        for bad in [log.replace(line.format('plane'),''),log+'[FO2 CONTACT] calls=251 errors=1\n',
                    log.replace('wheels=1','wheels=2'),log+launch('base')]:
            with self.assertRaises(ValueError):
                physics.audit(bad)

    @patch.object(physics,'pooled')
    def test_abba(self, metrics):
        a,b = launch('base'),launch('native')
        metrics.side_effect = [{'fps':10},{'fps':14},{'fps':16},{'fps':14},{'fps':12},{'fps':15}]
        with redirect_stdout(io.StringIO()) as output:
            physics.compare([a,b,b+'2',a+'2'])
        self.assertIn('+25.00',output.getvalue())
        for bad in [[a,b,b,a],[a,b,a+'2',b+'2'],[a,launch('check')],[b,a]]:
            with self.assertRaises(ValueError):
                physics.compare(bad)

    @patch.object(physics, 'frames')
    @patch.object(physics, 'pooled', return_value={'fps':10})
    def test_rust_series(self, pooled, frames):
        def run(mode):
            used, fallback = (0,0) if mode=='rbase' else (7,3)
            return (launch('safe')+f'[FO2 RUST] preset=physics-{mode}\n'
                    '[FO2 FOREST] isolated profile 1, level 1, videos off\n'+
                    ''.join(f'[FO2 RUST] part={part} calls=10 used={used} fallback={fallback} errors=0\n'
                            for part in ('query','island','tire','suspension')))
        check=run('rcheck')
        self.assertEqual(physics.audit(check)['island'],(7,10))
        a,b=run('rbase'),run('rust')
        with redirect_stdout(io.StringIO()):
            physics.compare([a,b,b+'2',a+'2'])
            for bad in ([a,b,a+'2',b+'2'], [a,launch('safe')], [a,b.replace('calls=10','calls=11')]):
                with self.assertRaises(ValueError):
                    physics.compare(bad)
        for bad in (check.replace('used=7 fallback=3','used=0 fallback=10'),
                    check.replace('errors=0','errors=1'), check.replace('part=tire','part=query'),
                    check.replace('level 1','level 2'),check+'[FO2 RUST] mismatch=query\n'):
            with self.assertRaises(ValueError):
                physics.audit(bad)
