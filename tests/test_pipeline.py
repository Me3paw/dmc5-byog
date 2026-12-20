import hashlib
import io
import json
import struct
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import install
import measure
import paks
import profile_data
import tex
from deps import driver


class Sandbox(install.Device):
    def __init__(self, folder):
        super().__init__("test-serial")
        self.root = folder
        self.package = False
        self.stopped = True
        self.model = "amethyst"
        self.serial_calls = []

    def shell(self, script):
        if script.startswith("pidof"):
            return "" if self.stopped else "1234"
        if script.startswith("pm path"):
            return "package:/data/app/path/base.apk" if self.package else ""
        if script.startswith("sha256sum /data"):
            return paks.digest(self.root.parent / "player.apk")
        return {
            "getprop ro.product.device": self.model, "getprop ro.product.cpu.abi": "arm64-v8a",
            "getprop ro.build.version.sdk": "34", "getconf PAGE_SIZE": "4096",
            "am get-current-user": "0", "df -k /data | tail -1": "fs 1 2 40000000 0% /data"
        }[script]

    def private(self, script, stream=None):
        return subprocess.check_output(["sh", "-ec", script], cwd=self.root, stdin=stream,
                                       text=True).strip()

    def launch_install(self, cmd, **kwargs):
        if cmd[:4] != ["adb", "-s", "test-serial", "install"]:
            return self.real(cmd, **kwargs)
        self.package = True
        self.serial_calls.append(cmd)


class Pipeline(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.work = Path(folder.name)
        root = self.work / "device"
        root.mkdir()
        self.d = Sandbox(root)
        self.d.real = subprocess.run
        self.name = "re_chunk_000.pak"
        self.pak = self.work / self.name
        self.pak.write_bytes(b"mock archive")
        self.hash = paks.digest(self.pak)
        self.apk = self.work / "player.apk"
        self.apk.write_bytes(b"mock APK")
        bundle = self.work / "runtime.tar"
        with tarfile.open(bundle, "w") as t:
            name = "ec25/wine01/game/example"
            for filename, data in [(name, self.pak.read_bytes()), ("runtime.sha256", f"{self.hash}  {name}\n".encode())]:
                item = tarfile.TarInfo(filename)
                item.size = len(data)
                t.addfile(item, io.BytesIO(data))
        self.manifest = dict(apk=paks.digest(self.apk), runtime=paks.digest(bundle), content={self.name: str(self.pak)})
        (self.work / "install.json").write_text(json.dumps(self.manifest))
        mapping = patch.object(install, "PAKS", {self.name: dict(dlc=False, sha256=self.hash)})
        mapping.start()
        self.addCleanup(mapping.stop)

    def test_install_then_preserve(self):
        with patch.object(subprocess, "run", self.d.launch_install):
            self.d.install(self.work)
            base = self.d.root / install.BASE
            self.assertEqual((base / "game" / self.name).read_bytes(), self.pak.read_bytes())
            save = base / "current-save"
            save.write_bytes(b"progress")
            self.d.install(self.work)
            self.assertEqual(save.read_bytes(), b"progress")
            self.assertEqual(len(self.d.serial_calls), 1)
            self.apk.write_bytes(b"different")
            with self.assertRaises(ValueError):
                self.d.install(self.work)

    def test_refuse_other_phone_or_running_game(self):
        self.d.model = "other"
        with self.assertRaises(ValueError):
            self.d.install(self.work)
        self.d.model = "amethyst"
        self.d.stopped = False
        with self.assertRaises(ValueError):
            self.d.install(self.work)

    def test_unknown_setup(self):
        self.d.package = True
        with self.assertRaises(ValueError):
            self.d.install(self.work)

    def test_resume(self):
        relative = "files/content/" + self.name
        partial = self.d.root / (relative + ".partial")
        partial.parent.mkdir(parents=True)
        partial.write_bytes(b"bad")
        with self.assertRaises(ValueError):
            self.d.put(self.pak, relative, self.hash)
        partial.write_bytes(b"mock")
        self.d.put(self.pak, relative, self.hash)
        self.assertEqual((self.d.root / relative).read_bytes(), self.pak.read_bytes())
        self.assertFalse(partial.exists())

    def test_invalid_inputs(self):
        with self.assertRaises(ValueError):
            driver(self.pak)
        with self.assertRaises(ValueError):
            profile_data.generate(self.pak, self.work)
        with self.assertRaises(ValueError):
            paks.inspect_paks(self.work)
        with self.assertRaises(ValueError):
            self.d.put(self.pak, "files/content/../../settings.pak", self.hash)

    def test_trim_archive_with_shared_data(self):
        raw = tex.HEADER.pack(b"TEX\0", 11, 256, 256, 1, 3, 1, 71, 0xffffffff, 0, 0)
        start = len(raw) + 3 * tex.MIP.size
        for pitch, size in [(512, 32768), (256, 8192), (128, 2048)]:
            raw += tex.MIP.pack(start, pitch, size)
            start += size
        raw += bytes(43008)
        header = bytes(16)
        offset = 16 + 3 * paks.ENTRY.size
        table = paks.ENTRY.pack(1, offset, len(raw), len(raw), 0, 0)
        for key in (2, 3):
            table += paks.ENTRY.pack(key, offset + len(raw), 4, 4, 0, 0)
        self.pak.write_bytes(header + table + raw + b"tail")
        spec = dict(records=3, size=self.pak.stat().st_size, index_sha256=hashlib.sha256(header + table).hexdigest())
        dst = self.work / "smaller"
        paks.emit(self.work, dst, self.name, spec, {1:dict(drop=1, new=10304)})
        result = dst.read_bytes()
        entries = list(paks.ENTRY.iter_unpack(result[16:offset]))
        self.assertEqual(entries[1][1], entries[2][1])
        self.assertEqual(result[entries[2][1]:], b"tail")
        self.assertEqual(tex.parse_texture(result[offset:-4]).width, 128)

    def test_display_timing(self):
        raw = bytearray(65536)
        struct.pack_into("<I", raw, 0, 0x33445048)
        struct.pack_into("<II", raw, 2208, 13, 1)
        for i in range(13):
            struct.pack_into("<II10f", raw, 2216 + 48*i, 1000 + 20*i, i, 1, 1, 20, .02, 0, 0, 60, 60, 4, 8)
        times = [(1000 + 20*i) * 1000000 for i in range(13)]
        result = measure.analyze([set(times[:1]), set(times)], raw)
        self.assertEqual(result["displayed_fps"], 50)
        self.assertAlmostEqual(result["rate"], 1)
        with self.assertRaises(ValueError):
            measure.analyze([set(times[:1]), set(times[1:])], raw)

    def test_map_and_inventory(self):
        self.assertEqual(len(profile_data.codemap()), 27692)
        self.assertEqual(len(paks.PAKS), 40)
        self.assertEqual(sum(i["dlc"] for i in paks.PAKS.values()), 31)
        self.assertEqual(len((paks.DATA / "textures.tsv").read_text().splitlines()), 13766)
        self.assertIsNone(tex.parse_texture(b"truncated"))
