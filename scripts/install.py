import hashlib
import json
import re
import shlex
import subprocess
from pathlib import Path

from deps import verify
from paks import PAKS, digest, require

PACKAGE = "io.github.dmc5byog.player"
BASE = "files/ec25/wine01"


def prefix(path, length):
    h = hashlib.sha256()
    with path.open("rb") as f:
        while length:
            chunk = f.read(min(length, 4 << 20))
            require(chunk, "Unexpected end of file")
            length -= len(chunk)
            h.update(chunk)
    return h.hexdigest()


class Device:
    def __init__(self, serial):
        self.command = ["adb", "-s", serial]

    def shell(self, script):
        return subprocess.check_output(self.command + ["shell", "-T", script], timeout=900, stdin=subprocess.DEVNULL, text=True).strip()

    def private(self, script, stream=None):
        command = f"run-as {PACKAGE} sh -c " + shlex.quote("set -eu; umask 077; " + script)
        if stream is None:
            return self.shell(command)
        subprocess.run(self.command + ["shell", "-T", command], stdin=stream, check=True)

    def put(self, local, remote, expected):
        require(re.fullmatch(r"files/(?:runtime\.tar|content/(?:[0-9]+/)?[a-z0-9_.]+\.pak)", remote), remote)
        tmp = remote + ".partial"
        offset = int(self.private(
            f"mkdir -p {remote.rsplit('/',1)[0]}; test ! -L {remote}; test ! -L {tmp}; "
            f"if test -f {remote}; then echo -1; elif test -f {tmp}; then stat -c %s {tmp}; else echo 0; fi"))
        if offset == -1:
            require(self.private(f"sha256sum {remote}").split()[0] == expected, f"Unexpected existing file {remote}")
            return
        require(0 <= offset <= local.stat().st_size, tmp)
        if offset:
            require(self.private(f"sha256sum {tmp}").split()[0] == prefix(local, offset), f"Corrupt partial transfer: {tmp}")
        print(f"Sending {remote} from byte {offset}", flush=True)
        with local.open("rb") as f:
            f.seek(offset)
            self.private(f"cat >> {tmp}", f)
        require(self.private(f"sha256sum {tmp}").split()[0] == expected, f"Transfer incomplete: {tmp}")
        self.private(f"mv {tmp} {remote}")

    def inspect(self):
        print(self.shell("""
            for k in ro.product.manufacturer ro.product.model ro.product.device ro.soc.model ro.board.platform ro.product.cpu.abi ro.build.version.sdk ro.build.version.incremental; do
                echo "$k=$(getprop "$k")"
            done
            getconf PAGE_SIZE
            grep -E '^(MemTotal|MemAvailable|SwapFree):' /proc/meminfo
            df -k /data
            dumpsys SurfaceFlinger | grep -m 1 GLES || true
            for p in /sys/devices/system/cpu/cpufreq/policy*; do
                if test -r "$p/scaling_max_freq"; then echo "$p $(cat "$p/scaling_max_freq") kHz"; fi
            done
        """))

    def check(self):
        device = self.shell("getprop ro.product.device")
        abi = self.shell("getprop ro.product.cpu.abi")
        sdk = self.shell("getprop ro.build.version.sdk")
        page = self.shell("getconf PAGE_SIZE")
        print("Target", device, abi, sdk, page)
        require((device, abi, sdk, page) == ("amethyst", "arm64-v8a", "34", "4096"),
                "Unvalidated device profile. See for_agent.md before porting.")
        require(self.shell("am get-current-user") == "0", "Primary Android user required")
        require(not self.shell(f"pidof {PACKAGE} || true"), "Close the app first")

    def install(self, folder):
        manifest = json.loads((folder / "install.json").read_text())
        apk, bundle = folder / "player.apk", folder / "runtime.tar"
        verify(apk, manifest["apk"])
        verify(bundle, manifest["runtime"])
        packs = manifest["content"]
        require(all(name in PAKS for name in packs), "Unexpected PAK")
        require(all(info["dlc"] or name in packs for name, info in PAKS.items()), "Missing base or patch")
        identity = digest(folder / "install.json")
        self.check()
        paths = self.shell(f"pm path {PACKAGE} || true")
        if paths:
            require(re.fullmatch(r"package:/data/app/[A-Za-z0-9_~=/.-]+/base.apk", paths), paths)
            installed = self.shell(f"sha256sum {paths[8:]}").split()[0]
            require(installed == manifest["apk"], "Different APK already installed. No replacement attempted.")
            marker = self.private("if test -f files/byog.id; then cat files/byog.id; fi")
            require(marker == identity, "Existing setup differs from this build. No data replaced.")
            if self.private(f"if test -f {BASE}/ready; then cat {BASE}/ready; fi") == identity:
                print("Already installed. Existing profile preserved.")
                return
        need = bundle.stat().st_size * 2 + (1 << 30)
        for name, value in packs.items():
            local = Path(value)
            verify(local, PAKS[name]["sha256"])
            need += local.stat().st_size
        if paths:
            need -= int(self.private("du -sk files | cut -f1")) * 1024
        free = int(self.shell("df -k /data | tail -1").split()[3]) * 1024
        require(free > need, f"Insufficient device storage. Need {need / 2**30:.2f} GiB free")
        if not paths:
            subprocess.run(self.command + ["install", "--no-incremental", "-R", str(apk)], check=True)
            self.private(f"mkdir -p files; test ! -e files/byog.id; echo {identity} >files/byog.id")
        self.private("test ! -e files/ec25")
        for name, value in packs.items():
            self.put(Path(value), "files/content/" + name, PAKS[name]["sha256"])
        self.put(bundle, "files/runtime.tar", manifest["runtime"])
        self.check()
        self.private("mkdir -p files/unpack; cd files/unpack; tar xf ../runtime.tar; sha256sum -c runtime.sha256 >/dev/null")
        links = sorted({n.split("/")[0] for n in packs})
        script = "cd files/unpack/ec25/wine01/game; " + " ".join(f"ln -sfn ../../../content/{n} {n};" for n in links)
        self.private(script)
        self.private(f"test ! -e files/ec25; echo {identity} >files/unpack/ec25/wine01/ready; "
                     "mv files/unpack/ec25 files/ec25; unlink files/runtime.tar; "
                     "unlink files/unpack/runtime.sha256; rmdir files/unpack")
        print("Installed. Launch DMC5 BYOG manually.")
