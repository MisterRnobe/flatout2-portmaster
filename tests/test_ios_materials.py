import plistlib
import struct
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from build_ios import ROOT, package_ipa
from check_ios_build import check_materials, platform
from ios_game_files import game_files


class IOSMaterials(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.app = self.root / 'FlatOut2.app'
        self.game = self.app / 'gamedata'
        self.game.mkdir(parents=True)
        (self.game / 'filesystem').write_text('data.bfs\n')
        for name in ('FlatOut2.exe', 'data.bfs'):
            (self.game / name).touch()
        self.assets = game_files(self.game)
        self.original = self.root / 'fo2-materials.bin'
        (self.game / 'fo2-content.bin').write_bytes(b'FAC1')
        self.pack = self.game / self.original.name
        self.original.write_bytes(struct.pack('<4sI32s', b'FMT1', 1, bytes(32)) + b'record')
        self.pack.write_bytes(self.original.read_bytes())

    def test_iphone6_rejects_modern_device_object(self):
        obj = self.root / 'decoder.o'
        for major in (12, 17):
            header = struct.pack('<8I', 0xFEEDFACF, 0x0100000C, 0, 1, 1, 24, 0, 0)
            obj.write_bytes(header + struct.pack('<6I', 0x32, 24, 2, major << 16, 0, 0))
            self.assertEqual(platform(obj), 2)
            if major == 12:
                self.assertEqual(platform(obj, max_ios=12), 2)
            else:
                with self.assertRaisesRegex(ValueError, 'newer than iOS 12'):
                    platform(obj, max_ios=12)

    def test_ipad4_device_object(self):
        obj = self.root / 'guest.o'
        for subtype, major in ((9, 10), (9, 11), (11, 10)):
            header = struct.pack('<7I', 0xFEEDFACE, 12, subtype, 1, 1, 16, 0)
            obj.write_bytes(header + struct.pack('<4I', 0x25, 16, major << 16, 0))
            with self.assertRaises(ValueError):
                platform(obj)
            if (subtype, major) == (9, 10):
                self.assertEqual(platform(obj, armv7=True, max_ios=10), 2)
            else:
                with self.assertRaises(ValueError):
                    platform(obj, armv7=True, max_ios=10)

    def test_build_audit(self):
        self.assertEqual(self.assets, ('FlatOut2.exe', 'filesystem', 'data.bfs'))
        self.assertEqual(check_materials(self.app, self.original), 1)
        self.pack.write_bytes(self.original.read_bytes() + b'stale')
        with self.assertRaisesRegex(ValueError, 'stale'):
            check_materials(self.app, self.original)
        (self.game / 'D3DX9_30.DLL').touch()
        with self.assertRaisesRegex(ValueError, 'Legacy'):
            check_materials(self.app, self.original)

    def test_ipa_requires_pack_and_rejects_dll(self):
        resources = ROOT / 'ios/Resources'
        for name in ('FlatOut2', 'PkgInfo', '_CodeSignature/CodeResources', 'embedded.mobileprovision',
                     'licenses/Port-license.txt', 'licenses/THIRD_PARTY_NOTICES.md',
                     'licenses/SDL2-license.txt', 'licenses/FFmpeg-license.txt',
                     *(p.relative_to(resources) for p in resources.glob('*.lproj/Localizable.strings'))):
            target = self.app / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.touch()
        (self.app / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleSupportedPlatforms': ['iPhoneOS']}))
        ipa = self.root / 'game.ipa'
        package_ipa(self.app, ipa, self.assets)
        with ZipFile(ipa) as archive:
            self.assertEqual(archive.read('Payload/FlatOut2.app/gamedata/fo2-materials.bin'),
                             self.original.read_bytes())
            self.assertEqual(archive.read('Payload/FlatOut2.app/gamedata/fo2-content.bin'), b'FAC1')
        content = self.game / 'fo2-content.bin'
        content.unlink()
        with self.assertRaisesRegex(SystemExit, 'Missing files'):
            package_ipa(self.app, ipa, self.assets)
        content.write_bytes(b'FAC1')
        self.pack.unlink()
        with self.assertRaisesRegex(SystemExit, 'Missing files'):
            package_ipa(self.app, ipa, self.assets)
        self.pack.touch()
        (self.game / 'd3dx9_30.dll').touch()
        with self.assertRaisesRegex(SystemExit, 'Unexpected files'):
            package_ipa(self.app, ipa, self.assets)
