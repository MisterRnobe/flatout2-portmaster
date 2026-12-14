import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from prepare_content import levels, model, MESH, VERTICES, INDICES


class AssetsTest(unittest.TestCase):
    def test_dds_mips(self):
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 128, 256, 0, 0, 3)
        header[84:88] = b'DXT1'
        data = bytes(header) + bytes(16384) + b'a'*4096 + b'b'*1024
        self.assertEqual(list(levels(data)), [(1, 128, 64, b'a'*4096), (1, 64, 32, b'b'*1024)])
        self.assertFalse(list(levels(data[:129])))
        self.assertFalse(list(levels(b'invalid')))

    def geometry(self, last=3, material=0, offset=32):
        return (struct.pack('<2I', 0x20000, 1) + b'MATCbody\0' + bytes(119) +
                struct.pack('<6I', 2, 1, 0, 4, 32, 0x112) + bytes(128) +
                struct.pack('<3I3H', 2, 0, 3, 1, 2, last) +
                struct.pack('<13I', 1, 0, material, 3, 0x112, 1, 4, 3, 2, 0, offset, 1, 0))

    def test_surface_ranges(self):
        records = model(self.geometry())
        self.assertEqual([key[0] for key, _ in records], [VERTICES, INDICES, MESH])
        self.assertEqual(struct.unpack('<8I', records[-1][1][-32:]), (0, 0, 1, 3, 1, 0, 3, 0))
        for bad in [self.geometry(last=4), self.geometry(last=0),
                    self.geometry(material=1), self.geometry(offset=3)]:
            self.assertFalse(model(bad))


if __name__ == '__main__':
    unittest.main()
