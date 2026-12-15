import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import track_geometry as tg


def fixture(colour=0, last=3):
    def words(*args):
        return struct.pack(f'<{len(args)}I', *args)
    coords = [(70, 80, 90), (1, -2, 3), (4, 5, 6), (-1, 8, 0)]
    vertices = b''.join(struct.pack('<3fI2f', *p, colour, 0, 0) for p in coords)
    return (words(0x20001, 1, 1) + b'MATCroad\0' + bytes(119) +
            words(2, 1, 0, 4, 24, 0x142) + vertices +
            words(2, 0, 4) + struct.pack('<4H', 0, 1, 2, last) +
            words(1, 0, 0, 3, 0x142, 1, 4, 3, 2, 0, 24, 1, 2) +
            words(1, 0, 0) + bytes(28))


class TrackTest(unittest.TestCase):
    def test_native_ranges_and_lighting(self):
        key, data = tg.cook(fixture())
        self.assertEqual((key, data), tg.cook(fixture(0xff00ff00)))
        self.assertEqual(key, (1, 1, 0, hashlib.sha256(struct.pack('<4H', 0, 1, 2, 3)).digest()))
        tg.validate(data, key)
        self.assertEqual(tg.DRAW.unpack_from(data, len(data)-tg.DRAW.size),
                         (0, 0, 1, 3, 1, 1, 3, 0, -1, -2, 0, 4, 8, 6))

    @unittest.skipUnless(sys.platform == 'darwin', 'Apple SHA-256 provider')
    def test_live_binding(self):
        from prepare_content import HEADER, ENTRY, TRACK, digest
        key, data = tg.cook(fixture())
        with tempfile.TemporaryDirectory() as work:
            exe, pack = Path(work)/'track', Path(work)/'track.bin'
            entry = ENTRY.pack(TRACK, *key, digest(data), 48, len(data))
            pack.write_bytes(HEADER.pack(b'FAC1', 1, digest(entry))+bytes(8)+data+entry)
            subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_track_check.cpp'),
                            '-o', exe], check=True)
            blob = fixture(0xab123456)
            subprocess.run([exe, pack], input=struct.pack('<I', len(blob))+blob, check=True)

    def test_bad_ranges(self):
        for bad in (fixture(last=4), fixture(last=0), fixture()[:-1]):
            with self.assertRaises(ValueError):
                tg.cook(bad)
        key, data = tg.cook(fixture())
        for offset, value in ((4, 0), (-52, 4), (-48, 2), (-24, 0x7fc00000)):
            broken = bytearray(data)
            struct.pack_into('<I', broken, offset, value)
            with self.assertRaises(ValueError):
                tg.validate(broken, key)
