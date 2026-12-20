import hashlib
import shutil
import subprocess
import io
import tarfile
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data"
WINE = "proton-11.0-3-arm64ec.wcp"
DRIVER = "8f0b7110b4f669df3059cbb683533969e733931822fd5e82dc05e8de11e8d616"
ADRENO = "8fae8ce254dfc1344527e05301e43f37dea2df80"
GITHUB = "https://github.com/"
DEPS = {
    WINE: ("1a611770066f855dfddebfb9c248fd8bbfc4e41edc9f1b3de5f4d79e520cb9a1", GITHUB + "GameNative/proton-wine/releases/download/proton-11.0-3-20261213/" + WINE),
    "ho.tar": ("b5493f5903ab3c05f78bf4c03b06ac0005eb26f732437748c1592fefa45e861a", GITHUB + "AndreRH/hangover/releases/download/hangover-11.16/hangover_11.16_debian13_trixie_arm64.tar"),
}
AUDIO = []
for line in (DATA / "audio.lock").read_text().splitlines():
    sha, url = line.split()
    name = Path(url).name
    DEPS[name] = sha, "https://packages.termux.dev/apt/termux-main/" + url
    AUDIO.append(name)
repos = {
    "234c4b7370a8ea3239a214c9e871e4b17c89f4ab": "KhronosGroup/Vulkan-Headers",
    "275e6459c7ab1ddd4b125f28d0440716e4888078": "doitsujin/libdisplay-info",
    "8b246ff75c6615ba4532fe4fde20f1be090c3764": "KhronosGroup/SPIRV-Headers",
    "2c50a567945381d0c45035902eaae62f0293e6d4": "AndreRH/dxvk",
}
for line in (ROOT / "patches/dxvk/inputs.sha256").read_text().splitlines():
    sha, name = line.split()
    if name == "ec.tar.xz":
        url = GITHUB + "bylaws/llvm-mingw/releases/download/20250920/llvm-mingw-20250920-ucrt-ubuntu-22.04-x86_64.tar.xz"
    else:
        commit = "2c50a567945381d0c45035902eaae62f0293e6d4" if name == "source.tar.gz" else name.split(".")[0]
        url = f"https://codeload.github.com/{repos[commit]}/tar.gz/{commit}"
    DEPS[name] = sha, url


def verify(path, expected):
    with path.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != expected:
            raise ValueError(f"SHA-256 mismatch for {path}")


def fetch(cache):
    cache.mkdir(exist_ok=True)
    for name, (sha, url) in DEPS.items():
        dest = cache / name
        if not dest.exists():
            print("Fetching", name, flush=True)
            tmp = dest.with_suffix(".download")
            subprocess.run(["curl", "--proto", "=https", "--retry", "3", "--connect-timeout", "15", "-fLsS", "-o", tmp, url], check=True)
            verify(tmp, sha)
            tmp.replace(dest)
        verify(dest, sha)


def extract(archive, folder, strip=0):
    if folder.is_dir():
        return
    temp = folder.with_name(folder.name + ".partial")
    temp.mkdir()
    subprocess.run(["bsdtar", "-xf", archive, "--no-same-owner", f"--strip-components={strip}", "-C", temp], check=True)
    temp.rename(folder)


def deb_file(deb, name, target):
    payload = subprocess.check_output(["bsdtar", "-xOf", deb, "data.tar.*"])
    with tarfile.open(fileobj=io.BytesIO(payload)) as tar:
        target.write_bytes(tar.extractfile(name).read())


def setup(work):
    build = work / "build"
    cache = work / "cache"
    build.mkdir(exist_ok=True)
    fetch(cache)
    extract(cache / "ec.tar.xz", build / "ec", 1)
    wine = build / "wine"
    extract(cache / WINE, wine)
    adr = build / "adrenotools"
    if not (adr / ".git").exists():
        subprocess.run(["git", "clone", "--no-checkout", GITHUB + "bylaws/libadrenotools.git", adr], check=True)
        subprocess.run(["git", "-C", adr, "checkout", "--detach", ADRENO], check=True)
    if subprocess.check_output(["git", "-C", adr, "rev-parse", "HEAD"], text=True).strip() != ADRENO:
        raise ValueError("Unexpected libadrenotools revision")
    subprocess.run(["git", "-C", adr, "submodule", "update", "--init", "--recursive"], check=True)
    dest = build / "runtime"
    dest.mkdir(exist_ok=True)
    with tarfile.open(wine / "prefixPack.txz", "r:xz") as txz:
        for line in (DATA / "wine.sha256").read_text().splitlines():
            sha, rel = line.split(maxsplit=1)
            target = dest / rel
            target.parent.mkdir(exist_ok=True, parents=True)
            if rel.startswith("seed/"):
                target.write_bytes(txz.extractfile(".wine/" + target.name).read())
            else:
                src = wine / "lib/wine/aarch64-windows" / target.name if rel.startswith(("display/", "extra/")) else wine / rel
                shutil.copyfile(src, target)
            verify(target, sha)
    with tarfile.open(cache / "ho.tar") as tar:
        deb = build / "fex.deb"
        deb.write_bytes(tar.extractfile("hangover-libarm64ecfex_11.16_arm64.deb").read())
    jit = build / "libarm64ecfex.dll"
    deb_file(deb, "./usr/lib/wine/aarch64-windows/libarm64ecfex.dll", jit)
    verify(jit, "45522fdea5edaf58066d0f265c0b42a4eac361393718625caf4a3639bf9246bf")
    for name, lib in zip(AUDIO, ("libasound.so", "libandroid-shmem.so", "libandroid-sysv-semaphore.so"), strict=True):
        deb_file(cache / name, "./data/data/com.termux/files/usr/lib/" + lib, build / lib)


def driver(src):
    data = ZipFile(src).read("libvulkan_freedreno.so") if src.suffix.lower() == ".zip" else src.read_bytes()
    if hashlib.sha256(data).hexdigest() != DRIVER:
        raise ValueError("Expected the A8XX-Y v3.2 Turnip library. Check README.md before adapting for another GPU.")
    return data
