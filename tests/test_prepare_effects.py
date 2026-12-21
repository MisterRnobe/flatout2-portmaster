import struct
import sys
import unittest
import zlib
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from prepare_effects import digest, prepare, sources


class EffectsTest(unittest.TestCase):
    source = b'/' * 120 + b'\r\ntechnique T {}'

    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.archive = self.root / 'data.bfs'
        (self.root / 'd3dx9_30.dll').write_bytes(b'module')

    def make(self, compressed, length=None):
        data = zlib.compress(self.source) if compressed else self.source
        self.archive.write_bytes(struct.pack('<12I', 0x31736662, 0, 48, 1, 0, 24,
                                            int(compressed), 48, length or len(self.source),
                                            len(data), 0, 0) + data)

    def test_records(self):
        for compressed in (True, False):
            self.make(compressed)
            self.assertEqual(list(sources(self.archive)), [self.source])
            self.make(compressed, 101)
            with self.assertRaises(ValueError):
                list(sources(self.archive))

    def test_missing_compiler_never_runs_player(self):
        self.make(True)
        with patch('prepare_effects.subprocess.run') as run:
            with self.assertRaisesRegex(FileNotFoundError, 'fo2-effects'):
                prepare(self.root / 'fo2', self.root)
            run.assert_not_called()

    def test_pack(self):
        (self.root / 'fo2-effects').touch()
        self.make(True)
        (self.root / 'zoom_platform.bfs').write_bytes(self.archive.read_bytes())

        record = bytes(range(20))

        def compile_fx(command, check, env):
            self.assertEqual(command, [self.root / 'fo2-effects', self.root, '--check-runtime'])
            for source in Path(env['FO2_BUILD_EFFECTS']).glob('*.fx'):
                source.with_suffix('.fx.mat').write_bytes(record)

        with patch('prepare_effects.subprocess.run', compile_fx):
            prepare(self.root / 'fo2', self.root)
            self.assertFalse((self.root / 'fo2-effects.bin').exists())
            native = self.root / 'fo2-materials.bin'
            prepared = struct.pack('<4sI32s32s32sI', b'FMT1', 1, bytes(32),
                                   digest(self.source), digest(record), len(record)) + record
            self.assertEqual(native.read_bytes(), prepared)
            record = b'bad'
            with self.assertRaises(ValueError):
                prepare(self.root / 'fo2', self.root)
            self.assertEqual(native.read_bytes(), prepared)
        with patch('prepare_effects.subprocess.run'):
            with self.assertRaisesRegex(ValueError, 'No prepared materials'):
                prepare(self.root / 'fo2', self.root)
            self.assertEqual(native.read_bytes(), prepared)


if __name__ == '__main__':
    unittest.main()
