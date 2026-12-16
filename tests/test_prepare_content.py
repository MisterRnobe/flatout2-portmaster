import json
import struct
import subprocess
import tempfile
import sys
import unittest
from unittest.mock import patch
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from prepare_content import HOT_DDS, BLOCK_PATH, hot_textures, block_path, font_atlas, levels, model, MESH, VERTICES, INDICES, build, digest, HEADER, ENTRY, MODEL_FILE, MODEL_MATERIALS, MODEL_TABLES, object_table
from check_content import check
from audit_content import inventory, trace
from bfs_names import archive_paths


class AssetsTest(unittest.TestCase):
    def test_portable_model_reader(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/'check_model'
            subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_model_check.cpp'),
                            '-o', exe], check=True)
            subprocess.run([exe, work], check=True)

    def test_dds_mips(self):
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 128, 256, 0, 0, 3)
        header[84:88] = b'DXT1'
        data = bytes(header) + bytes(16384) + b'a'*4096 + b'b'*1024
        self.assertEqual(list(levels(data)), [(1, 128, 64, b'a'*4096), (1, 64, 32, b'b'*1024)])
        self.assertFalse(list(levels(data[:129])))
        self.assertFalse(list(levels(b'invalid')))

    def test_face_order_and_texture_profiles(self):
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 4, 4, 0, 0, 3)
        header[84:88] = b'DXT5'
        struct.pack_into('<I', header, 112, 0x200 | 0x400 | 0x800)
        data = bytes(header) + b''.join(bytes([i])*16 for i in range(6))
        self.assertEqual([(w, h, b[0]) for _, w, h, b in levels(data, 2)],
                         [(2, 2, 1), (1, 1, 2), (2, 2, 4), (1, 1, 5)])
        self.assertFalse(list(levels(data, 0)))
        self.assertFalse(list(levels(data[:-1])))
        self.assertEqual(len(list(levels(data))), 6)

    def geometry(self, last=3, material=0, offset=32, fields=bytes(119)):
        return (struct.pack('<2I', 0x20000, 1) + b'MATCbody\0' + fields +
                struct.pack('<6I', 2, 1, 0, 4, 32, 0x112) + bytes(128) +
                struct.pack('<3I3H', 2, 0, 3, 1, 2, last) +
                struct.pack('<13I', 1, 0, material, 3, 0x112, 1, 4, 3, 2, 0, offset, 1, 0))

    def test_position_only_and_catalog(self):
        blob = (struct.pack('<2I', 0x20000, 1) + b'MATCpanel\0' + bytes(116) + b'skin1.tga\0\0\0' +
                struct.pack('<6I', 2, 1, 0, 3, 12, 2) + bytes(36) +
                struct.pack('<3I3H', 2, 0, 3, 0, 1, 2) +
                struct.pack('<13I', 1, 0, 0, 3, 2, 1, 4, 3, 2, 0, 0, 1, 0))
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            pack, catalog = folder/'a.bin', folder/'a.json'
            archive = (struct.pack('<6I', 0x31736662, 0, 48, 1, 0, 24) +
                       struct.pack('<6I', 0, 48, len(blob), len(blob), 0, 15) + blob)
            (folder/'data.bfs').write_bytes(archive)
            build(folder, pack, 0, catalog)
            self.assertEqual(check(pack), (5, 1))
            meta = json.loads(catalog.read_text())
            self.assertEqual(meta['directory_sha256'], HEADER.unpack_from(pack.read_bytes())[2].hex())
            self.assertEqual(meta['models'], [dict(archive='data.bfs', key='0000000f',
                             source=digest(blob).hex(), slots=[dict(name='panel', textures=['skin1.tga', '', ''])])])
            with self.assertRaises(ValueError):
                build(folder, pack, 0, pack)

    def test_texture_trace(self):
        timing = ('[FO2 BFS TEXTURE] stored=24 raw=128 compressed=1 read_us=2 '
                  'inflate_us=3 sha_us=4 split_us=1 path=data/cars/car a.dds\n')
        report = trace(timing * 2 + '[FO2 TEXTURE MISS] hud.dds\n'
                       '[FO2 DXT DECODE] width=4 height=8 mode=5 bytes=32\n')
        self.assertEqual(report['groups']['cars']['requests'], 2)
        self.assertEqual(report['bfs']['inflate_us'], 6)
        self.assertEqual(report['ftx2_us'], 20)
        hot = trace('[FO2 HOT DDS] raw=128 read_sha_us=2 split_us=1 path=data/cars/car a.dds')
        self.assertEqual(hot['ftx2_us'], 3)
        self.assertEqual(hot['hot']['requests'], 1)
        self.assertFalse(hot['bfs'])
        self.assertEqual(report['unique_paths'], 1)
        self.assertEqual(report['decoded_rgba_bytes'], 128)
        self.assertEqual(report['misses'], {'hud.dds': 1})
        self.assertFalse(trace('[FO2 TEXTURE PATH] hud.dds')['bfs'])
        with self.assertRaises(ValueError):
            trace(timing.replace('read_us', 'other_us'))
        with self.assertRaises(ValueError):
            trace('')

    def test_block_path(self):
        names = struct.pack('<5I2I2H3H2B', 40, 20, 28, 32, 38, 0, 1, 1, 1,
                            2, 0x8042, 0x8041, 0, 1)
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 4, 256, 0, 0, 1)
        header[84:88] = b'DXT3'
        dds = header + bytes(1024)
        with tempfile.TemporaryDirectory() as work:
            folder, pack = Path(work), Path(work)/'pack'
            exe = folder/'bc'
            if sys.platform == 'darwin':
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_block_check.cpp'),
                                '-lz', '-o', exe], check=True)
            for flag, payload in enumerate((dds, zlib.compress(dds))):
                archive = folder/'data.bfs'
                data = (struct.pack('<7I', 0x31736662, 0, 92, 1, 1, 68, 0) + names +
                        struct.pack('<6I', flag, 92, len(dds), len(payload), 0, 1 << 16) + payload)
                archive.write_bytes(data)
                build(folder, pack)
                self.assertEqual(check(pack), (1, 0))
                report = inventory(folder, pack)
                self.assertEqual(report['compressed_paths'], flag)
                self.assertEqual(report['unique_compressed_block_bytes'], flag * 1024)
                if exe.exists():
                    subprocess.run([exe, pack, folder, 'A\\B'], check=True)
                    subprocess.run([exe, pack, folder, '--no-astc', 'a/b'], check=True)
                # Exercise the entire pack format without fetching the optional encoder.
                with patch('astc_cook.encoder', return_value=lambda *args: 0):
                    build(folder, pack, astc=True)
                self.assertEqual(check(pack), (2, 0))
                if exe.exists():
                    subprocess.run([exe, pack, folder, '--astc', 'a/b'], check=True)
                original = pack.read_bytes()
                with patch('astc_cook.encoder', side_effect=AssertionError('Expected cached ASTC')):
                    build(folder, pack, astc=True)
                self.assertEqual(pack.read_bytes(), original)
                damaged = bytearray(pack.read_bytes())
                offset = ENTRY.unpack(damaged[-ENTRY.size:])[-2]
                damaged[offset] ^= 1
                pack.write_bytes(damaged)
                with self.assertRaisesRegex(ValueError, 'payload checksum'):
                    check(pack)
                if exe.exists():
                    subprocess.run([exe, pack, folder, '--no-astc', 'a/b'], check=True)
                with patch('astc_cook.encoder', return_value=lambda *args: 0) as encoder:
                    build(folder, pack, astc=True)
                    encoder.assert_called_once()
                self.assertEqual(pack.read_bytes(), original)
                if exe.exists():
                    (folder/'data.bfs.new').write_bytes(data[:-1]+b'X')
                    subprocess.run([exe, pack, folder, '--replace', 'a/b'], check=True)
                    subprocess.run([exe, pack, folder, '--missing', 'a/b'], check=True)
                    archive.unlink()
                    subprocess.run([exe, pack, folder, '--missing', 'a/b'], check=True)

    def test_hot_texture(self):
        # A compressed source and an alias cost one payload. Uncompressed
        # records and paths masked by a later archive do not consume budget.
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 4, 256, 0, 0, 1)
        header[84:88] = b'DXT3'
        dds = bytes(header) + bytes(range(256))*4
        payload = zlib.compress(dds)
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            pack, archive = folder/'pack', folder/'data.bfs'
            original = (struct.pack('<6I', 0x31736662, 0, 48, 1, 1, 24) +
                        struct.pack('<6I', 1, 48, len(dds), len(payload), 0, 7) + payload)
            archive.write_bytes(original)
            paths = [b'raw', b'masked', b'a/b', b'alias']
            records = {p: (BLOCK_PATH, block_path(dds, p, archive.name, (int(p != b'raw'), 48, len(payload))))
                       for p in paths if p != b'masked'}
            self.assertFalse(list(hot_textures(folder, records, paths, len(dds)-1)))
            self.assertEqual(list(hot_textures(folder, records, paths)),
                             [((HOT_DDS, 0, 0, 0, digest(dds)), dds)])
            profile = folder/'paths'
            with patch('prepare_content.archive_paths', return_value={7: b'a/b'}):
                profile.write_bytes(b'')
                build(folder, pack, hot_list=profile)
                self.assertEqual(check(pack), (1, 0))
                profile.write_bytes(b'\n'.join(paths))
                build(folder, pack, hot_list=profile)
            self.assertEqual(check(pack), (2, 0))
            data = bytearray(pack.read_bytes())
            offset = ENTRY.unpack(data[-ENTRY.size:])[-2]
            self.assertEqual(data[offset:offset+len(dds)], dds)
            exe = folder/'bc'
            if sys.platform == 'darwin':
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_block_check.cpp'),
                                '-lz', '-o', exe], check=True)
                archive.unlink()
                subprocess.run([exe, pack, folder, 'a/b'], check=True)
            data[offset] ^= 1
            pack.write_bytes(data)
            with self.assertRaisesRegex(ValueError, 'payload checksum'):
                check(pack)
            if exe.exists():
                subprocess.run([exe, pack, folder, '--missing', 'a/b'], check=True)
                archive.write_bytes(original)
                subprocess.run([exe, pack, folder, 'a/b'], check=True)

    def test_font_atlas(self):
        # Transparent top mip, opaque second mip. The latter is the last
        # level large enough to resize to the startup surface.
        name = b'data/global/fonts/test.dds'
        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 5888, 5888, 5888**2, 1, 2)
        struct.pack_into('<II4s', header, 76, 32, 4, b'DXT5')
        self.assertIsNone(font_atlas(header, name, None))
        raw = header + bytes(5888**2) + (b'\xff'+bytes(15))*(2944**2//16)
        self.assertIsNone(font_atlas(raw, b'data/cars/test.dds', None))
        payload = zlib.compress(raw, 1)
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            pack = folder/'content'
            archive = (struct.pack('<6I', 0x31736662, 0, 48, 1, 1, 24) +
                       struct.pack('<6I', 1, 48, len(raw), len(payload), 0, 7) + payload)
            (folder/'data.bfs').write_bytes(archive)
            with patch('prepare_content.archive_paths', return_value={7: name}):
                build(folder, pack)
            self.assertEqual(check(pack), (1, 0))
            data = pack.read_bytes()
            row = ENTRY.unpack_from(data, len(data)-ENTRY.size)
            self.assertEqual(data[row[-2]:row[-2]+4], b'FAT1')
            self.assertEqual(data[row[-2]+8+len(name)], 255)
            if sys.platform == 'darwin':
                exe = folder/'texture'
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_texture_check.cpp'),
                                '-o', exe], check=True)
                subprocess.run([exe, pack, '--atlas', r'Data\Global\Fonts\Test.DDS'], check=True)
            pack.write_bytes(data[:row[-2]] + b'X' + data[row[-2]+1:])
            with self.assertRaises(ValueError):
                check(pack)

    def test_texture_path_lookup(self):
        def archive(blob):
            names = struct.pack('<5I2I2H3H2B', 40, 20, 28, 32, 38, 0, 1, 1, 1,
                                2, 0x8042, 0x8041, 0, 1)
            return (struct.pack('<7I', 0x31736662, 0, 92, 1, 1, 68, 0) + names +
                    struct.pack('<6I', 0, 92, len(blob), len(blob), 0, 1 << 16) + blob)

        header = bytearray(128)
        struct.pack_into('<4sI', header, 0, b'DDS ', 124)
        struct.pack_into('<5I', header, 12, 4, 4, 0, 0, 3)
        header[84:88] = b'DXT1'
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            first, second = folder/'data.bfs', folder/'zoom_platform.bfs'
            pack = folder/'content'
            first.write_bytes(archive(header + bytes(range(24))))
            build(folder, pack, 2)
            self.assertEqual(check(pack), (2, 0))  # Partial chain, no path.
            second.write_bytes(archive(b'unsupported asset'))
            build(folder, pack, 4)
            self.assertEqual(check(pack), (3, 0))  # Override masks the old path.
            second.unlink()
            build(folder, pack, 4)
            first.unlink()
            self.assertEqual(check(pack), (4, 0))
            if sys.platform == 'darwin':
                exe = folder/'texture'
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_texture_check.cpp'),
                                '-o', exe], check=True)
                subprocess.run([exe, pack, 'A\\B'], check=True)
            data = bytearray(pack.read_bytes())
            row = list(ENTRY.unpack_from(data, len(data)-ENTRY.size))
            offset = row[-2]
            struct.pack_into('<I', data, offset+16, 99)
            row[-3] = digest(data[offset:offset+row[-1]])
            ENTRY.pack_into(data, len(data)-ENTRY.size, *row)
            HEADER.pack_into(data, 0, b'FAC1', 4, digest(data[-4*ENTRY.size:]))
            pack.write_bytes(data)
            with self.assertRaisesRegex(ValueError, 'texture layout'):
                check(pack)
            if sys.platform == 'darwin':
                subprocess.run([exe, pack, '--missing', 'A/B'], check=True)

    def test_model_path_lookup(self):
        # One bucket and a two-leaf dictionary encoding the path A/B.
        def archive(blob, child=2):
            names = struct.pack('<5I2I2H3H2B', 40, 20, 28, 32, 38, 0, 1, 1, 1,
                                child, 0x8042, 0x8041, 0, 1)
            return (struct.pack('<7I', 0x31736662, 0, 92, 1, 1, 68, 0) + names +
                    struct.pack('<6I', 0, 92, len(blob), len(blob), 0, 1 << 16) + blob)

        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            first, second = folder/'data.bfs', folder/'zoom_platform.bfs'
            blob = self.geometry()
            first.write_bytes(archive(blob, 0))
            with self.assertRaises(ValueError):
                archive_paths(first)
            first.write_bytes(archive(blob))
            self.assertEqual(archive_paths(first), {1 << 16: b'a/b'})
            replacement = blob.replace(b'body', b'test')
            second.write_bytes(archive(replacement))
            pack = folder/'model.bin'
            build(folder, pack, 0)
            check(pack)
            coverage = inventory(folder, pack)
            self.assertEqual(coverage['native_model_paths'], 0)
            self.assertEqual(coverage['reference_only_models'], ['a/b'])
            if sys.platform == 'darwin':
                exe = folder/'model'
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_model_check.cpp'),
                                '-o', exe], check=True)
                first.unlink()
                second.unlink()
                subprocess.run([exe, pack, '--path', 'test'], check=True)
                first.write_bytes(archive(blob))
                second.write_bytes(archive(replacement))
                (folder/'filesystem').write_text('zoom_platform.bfs\ndata.bfs\n')
                build(folder, pack, 0)
                subprocess.run([exe, pack, '--path', 'body'], check=True)

    def test_compressed_model_file(self):
        names = b'long-texture-name-123.dds\0\0glass\xff.dds\0'
        blob = self.geometry(fields=bytes(range(116))+names) + b'opaque object table'
        packed = zlib.compress(blob)
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            pack = folder/'a.bin'
            (folder/'data.bfs').write_bytes(
                struct.pack('<6I', 0x31736662, 0, 48, 1, 0, 24) +
                struct.pack('<6I', 1, 48, len(blob), len(packed), 0, 15) + packed)
            build(folder, pack, 0)
            self.assertEqual(check(pack), (5, 1))
            if sys.platform == 'darwin':
                exe = folder/'model'
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_model_check.cpp'),
                                '-o', exe], check=True)
                (folder/'packed').write_bytes(packed)
                (folder/'raw').write_bytes(blob)
                subprocess.run([exe, pack, '--file', folder/'packed', folder/'raw'], check=True)
            # Corrupt the string length, then restore both outer checksums.
            damaged = bytearray(pack.read_bytes())
            start = len(damaged) - 5*ENTRY.size
            for pos in range(start, len(damaged), ENTRY.size):
                kind, *_, offset, length = ENTRY.unpack_from(damaged, pos)
                if kind == MODEL_MATERIALS:
                    self.assertEqual(struct.unpack_from('<4I', damaged, offset), (4, 25, 0, 10))
                    struct.pack_into('<I', damaged, offset, 0xffffffff)
                    damaged[pos+48:pos+80] = digest(damaged[offset:offset+length])
            damaged[8:40] = digest(damaged[start:])
            bad = folder/'bad.bin'
            bad.write_bytes(damaged)
            with self.assertRaisesRegex(ValueError, 'material string'):
                check(bad)
            if sys.platform == 'darwin':
                subprocess.run([exe, bad, '--no-materials', folder/'packed', folder/'raw'], check=True)
            # Even an internally checksummed recipe must match the original model ID.
            data = bytearray(pack.read_bytes())
            directory = len(data) - 5*ENTRY.size
            for pos in range(directory, len(data), ENTRY.size):
                kind, *_, offset, length = ENTRY.unpack_from(data, pos)
                if kind == MODEL_FILE:
                    data[offset+length-1] ^= 1
                    data[pos+48:pos+80] = digest(data[offset:offset+length])
            data[8:40] = digest(data[directory:])
            pack.write_bytes(data)
            with self.assertRaisesRegex(ValueError, 'model reconstruction'):
                check(pack)
            if sys.platform == 'darwin':
                subprocess.run([exe, pack, '--reject', folder/'packed', folder/'raw'], check=True)

    def test_model_objects(self):
        word = lambda n: struct.pack('<I', n)
        group = (word(1) + b'BMOD' + word(0) + b'body\0' +
                 struct.pack('<7f', 1, 2, 3, 3, 4, 0, 0) + word(1) + word(0))
        mesh = word(1) + b'MESHdoor_left\0alt\0' + bytes(72) + word(1) + word(0)
        node = word(1) + b'OBJCwheel_fl\0\0' + bytes(68)
        tail = group + mesh + node
        table = object_table(tail, 1)
        self.assertEqual(struct.unpack_from('<10f', table, 20),
                         (-2, -2, 3, 4, 6, 3, 1, 2, 3, 5))
        for bad in (tail[:-1], tail+b'x', tail.replace(b'BMOD', b'XMOD'),
                    group[:-4]+word(1)+mesh+node, group+mesh[:-4]+word(1)+node,
                    group+mesh[:-8]+word(4)+bytes(16)+node,
                    group+mesh+word(1)+b'OBJCunterminated'):
            self.assertIsNone(object_table(bad, 1))

        # The mesh count is one, while its first group ordinal is zero.
        # Keep these adjacent fields distinct across the pack round trip.
        blob = self.geometry() + tail
        packed = zlib.compress(blob)
        # One compressed entry and two raw aliases share a single mesh,
        # material table and hierarchy. Only the storage keys differ.
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            pack = folder/'objects.bin'
            offset = 24 + 3*24
            archive = bytearray(struct.pack('<6I', 0x31736662, 0, offset, 3, 0, 24))
            for key, data in enumerate((packed, blob, blob)):
                archive.extend(struct.pack('<6I', int(key == 0), offset, len(blob), len(data), 0, key))
                offset += len(data)
            (folder/'data.bfs').write_bytes(archive + packed + blob + blob)
            build(folder, pack, 0)
            self.assertEqual(check(pack), (9, 1))
            aliases = {0: b'first.bgm', 1: b'second.bgm', 2: b'third.bgm'}
            with patch('prepare_content.archive_paths', return_value=aliases), \
                    patch('audit_content.archive_paths', return_value=aliases):
                named = folder/'named.bin'
                build(folder, named, 0)
                coverage = inventory(folder, named)
                self.assertEqual(coverage['native_model_paths'], 3)
                self.assertEqual(coverage['reference_only_models'], [])
            content = pack.read_bytes()
            directory = len(content) - HEADER.unpack_from(content)[1] * ENTRY.size
            keys = {(a,b,sha) for kind,a,b,_,sha,*_ in ENTRY.iter_unpack(content[directory:])
                    if kind == MODEL_FILE}
            self.assertEqual(keys, {(len(blob),len(data),digest(data)) for data in (packed,blob)})
            if sys.platform == 'darwin':
                exe = folder/'model'
                subprocess.run(['c++', '-std=c++17', Path(__file__).with_name('content_model_check.cpp'),
                                '-o', exe], check=True)
                (folder/'packed').write_bytes(packed)
                (folder/'raw').write_bytes(blob)
                subprocess.run([exe, pack, '--file', folder/'packed', folder/'raw'], check=True)

                subprocess.run([exe, pack, '--file', folder/'raw', folder/'raw'], check=True)
                (folder/'changed').write_bytes(blob[:-1] + b'x')
                subprocess.run([exe, pack, '--reject', folder/'changed', folder/'raw'], check=True)

            # Make the first material name exceed the scratch limit. Both
            # checksums are repaired so the decoder must validate the row.
            damaged = bytearray(content)
            for pos in range(directory, len(content), ENTRY.size):
                kind, _, size, _, _, _, start, length = ENTRY.unpack_from(content, pos)
                if kind == MODEL_TABLES and size == len(packed):
                    self.assertEqual(content[start:start+4], b'FMD1')
                    struct.pack_into('<I', damaged, start+40, 0xffffffff)
                    damaged[pos+48:pos+80] = digest(damaged[start:start+length])
            damaged[8:40] = digest(damaged[directory:])
            pack.write_bytes(damaged)
            with self.assertRaisesRegex(ValueError, 'native model tables'):
                check(pack)
            if sys.platform == 'darwin':
                subprocess.run([exe, pack, '--bad-tables', folder/'packed', folder/'raw'], check=True)

    def test_surface_ranges(self):
        records = model(self.geometry())
        self.assertEqual([key[0] for key, _ in records], [VERTICES, INDICES, MESH])
        self.assertEqual(struct.unpack('<8I', records[-1][1][-32:]), (0, 0, 1, 3, 1, 0, 3, 0))
        for bad in [self.geometry(last=4), self.geometry(last=0),
                    self.geometry(material=1), self.geometry(offset=3)]:
            self.assertFalse(model(bad))


if __name__ == '__main__':
    unittest.main()
