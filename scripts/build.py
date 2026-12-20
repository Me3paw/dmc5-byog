import argparse
import fcntl
import getpass
import json
import os
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path

import deps
from deps import DATA, ROOT, verify
from install import Device
from paks import inspect_paks, prepare, digest, require
from profile_data import EXE, generate


def check(game):
    verify(game / "DevilMayCry5.exe", EXE)
    inputs = ["DevilMayCry5.exe", "amd_ags_x64.dll", "steam_api64.dll"]
    if (game / "steam_emu.ini").is_file():
        inputs.append("steam_emu.ini")
    for name in inputs:
        p = game / name
        require(p.resolve().parent == game and p.is_file() and p.stat().st_size > 0, f"Missing or external file: {name}")
    selected = inspect_paks(game)
    print(f"Recognized executable, {len(selected)} archive indexes, {len(inputs)} local game files", flush=True)
    return inputs


def runtime(work, output, apkdir, game, names):
    build = work / "build"
    root = "ec25/wine01/"
    files = {root + rel: build / "runtime" / rel for _, rel in
             (s.split(maxsplit=1) for s in (DATA / "wine.sha256").read_text().splitlines())}
    files["ec25/hg02/usr/lib/wine/aarch64-windows/libarm64ecfex.dll"] = build / "libarm64ecfex.dll"
    files[root + "window.exe"] = apkdir / "window.exe"
    for name in ["libasound.so", "libandroid-shmem.so", "libandroid-sysv-semaphore.so"]:
        files[root + "game/" + name] = build / name
    for name in names:
        files[root + "game/" + name] = game / name
    files[root + "game/dmc5config.ini"] = DATA / "default.ini"
    hashes = "".join(f"{digest(path)}  {name}\n" for name, path in sorted(files.items()))
    (apkdir / "runtime.sha256").write_text(hashes)
    files["runtime.sha256"] = apkdir / "runtime.sha256"
    with tarfile.open(output, "w", format=tarfile.USTAR_FORMAT) as tar:
        for directory in ["bin", "live", "seed/drive_c/windows/system32", "game/win64_save"]:
            info = tarfile.TarInfo(root + directory)
            info.type, info.mode = tarfile.DIRTYPE, 0o700
            tar.addfile(info)
        for name, path in sorted(files.items()):
            info = tarfile.TarInfo(name)
            info.size, info.mode = path.stat().st_size, 0o600
            with path.open("rb") as stream:
                tar.addfile(info, stream)


def build(work, game, driver_path, assets):
    names = check(game)
    lib = deps.driver(driver_path)
    require(not game.is_relative_to(work), "Keep input files separate from the build folder")
    for tool in "bash curl git bsdtar tar xz meson ninja cmake patch zip patchelf python3".split():
        require(shutil.which(tool), f"Missing {tool}")
    require(shutil.which("glslang") or shutil.which("glslangValidator"), "Install glslang")
    require(Path("/usr/include/alsa/asoundlib.h").is_file(), "Install ALSA development headers")
    sdk = Path(os.environ.get("ANDROID_HOME", Path.home() / "Android/Sdk")).resolve()
    os.environ["ANDROID_HOME"] = str(sdk)
    for p in ["platforms/android-34/android.jar", "ndk/28.2.13676358", "build-tools/36.0.0/apksigner", "cmake/3.22.1/bin/cmake"]:
        require((sdk / p).exists(), f"Missing {sdk / p}")
    require(os.environ.get("JAVA_HOME"), "Set JAVA_HOME to JDK 17")
    require(not (work / "install.json").exists(), "Completed build exists. Use install or a new work directory.")
    if not os.environ.get("BYOG_PASS"):
        os.environ["BYOG_PASS"] = getpass.getpass("Local signing key password (6+ characters): ")
    require(len(os.environ["BYOG_PASS"]) >= 6, "Password too short")
    password = os.environ.pop("BYOG_PASS")
    require(shutil.disk_usage(work).free >= 4 * 2**30, "Allow 4 GiB free for tools and packaging")
    deps.setup(work)
    for script in ("dxvk.sh", "fex.sh"):
        subprocess.run(["bash", ROOT / "scripts" / script, work], check=True)
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        folder = Path(tmp)
        (folder / "assets").mkdir()
        libs = folder / "lib/arm64-v8a"
        libs.mkdir(parents=True)
        (libs / "libvulkan_freedreno.so").write_bytes(lib)
        generate(game / "DevilMayCry5.exe", folder)
        subprocess.run(["bash", ROOT / "scripts/apk.sh", work, folder], check=True, env=dict(os.environ, BYOG_PASS=password))
        runtime(work, folder / "runtime.tar", folder, game, names)
        for filename in ["player.apk", "runtime.tar"]:
            (folder / filename).replace(work / filename)
    packs = prepare(game, assets)
    manifest = dict(apk=digest(work / "player.apk"), runtime=digest(work / "runtime.tar"),
                    content={name: str(path) for name, path in packs.items()})
    temp = work / "install.tmp"
    temp.write_text(json.dumps(manifest, indent=2) + "\n")
    temp.replace(work / "install.json")
    print("Ready to install from", work)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(prog="./byog")
    subs = parser.add_subparsers(dest="cmd", required=True)
    subs.add_parser("inspect").add_argument("--serial", required=True)
    for cmd in ["check", "build", "install", "all"]:
        p = subs.add_parser(cmd)
        if cmd != "install":
            p.add_argument("--game", required=True, type=Path)
        if cmd != "check":
            p.add_argument("--work", required=True, type=Path)
        if cmd in ("all", "build"):
            p.add_argument("--driver", required=True, type=Path)
            p.add_argument("--assets", type=Path)
        if cmd in ("all", "install"):
            p.add_argument("--serial", required=True)
    args = parser.parse_args()
    if args.cmd == "inspect":
        Device(args.serial).inspect()
        return
    if args.cmd == "check":
        check(args.game.resolve(strict=True))
        return
    work = args.work.resolve()
    require(not work.is_relative_to(ROOT), "Keep build outputs outside this checkout")
    if args.cmd != "install":
        game = args.game.resolve(strict=True)
        assets = args.assets.resolve() if args.assets else work / "textures"
        for path in (work, assets):
            require(not path.is_relative_to(ROOT) and not path.is_relative_to(game), f"Unsafe output location: {path}")
    else:
        require((work / "install.json").is_file(), "Build manifest missing")
    work.mkdir(parents=True, exist_ok=True)
    require(work.stat().st_uid == os.getuid() and not work.stat().st_mode & 0o077, "Use a private work folder (mode 700)")
    os.environ["TMPDIR"] = str(work)
    with (work / "pipeline.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if args.cmd != "install":
            build(work, game, args.driver.resolve(strict=True), assets)
        if args.cmd in ("all", "install"):
            Device(args.serial).install(work)


if __name__ == "__main__":
    main()
