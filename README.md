# DMC5 BYOG for Android

> [!NOTE]
> fully AI work. pls point your own AI at the repo for bugs or problem cause I dont know shit either xD

> [!WARNING]
> **Steam compatibility is unverified.** Development and testing used a modified PC build of Devil May Cry 5. An unmodified Steam installation is unlikely to work out of the box. Passing `./byog check` does not guarantee the game will launch.
>
> Use a legitimate copy you own. This repository provides no game files, cracks or DRM bypass tools. Please do not request or share them in issues or discussions.

Build a local Android launcher for your own compatible Windows installation of Devil May Cry 5. The pipeline compiles the launcher and translation components, prepares smaller game archives, signs an APK and transfers the runtime and content over ADB. The repository contains source, patches, configuration and build metadata. Bring your own game and driver.

**Strong recommendation for anyone using a different phone** — point an AI coding agent at this repo and have it read [for_agent.md](for_agent.md) first. OEM game boosters can assign different CPU limits by app package. Your CPU features, GPU, firmware and compatible Turnip build can differ even between phones with similar names. On one Redmi, changing the package alone moved a short run from 23.65 to 32.58 displayed FPS. This repo uses its own package ID, so expect different results even on that Redmi.

Give your agent this prompt before trying an install.

> Read README.md and for_agent.md. Inspect my authorized phone with ./byog inspect and compare its CPU, page size, firmware, booster profile and Vulkan driver with the reference. Explain what is unknown. Propose the smallest device-specific changes and tests. Keep the original profile, game files and saves intact. Ask me before installing or launching, and keep all private inputs local.

**Experimental.** Four full phone reboots occurred on HyperOS 1.0.5.0.UOPMIXM. One Prologue playthrough completed on 1.0.7.0.UOPMIXM. The cause remains unresolved. Avoid the affected firmware. Stop after a system freeze, loss of battery readings or a reboot. Read [the failure notes](for_agent.md#system-reboots) before testing.

## What has been tested

| Area | Evidence |
| --- | --- |
| Reference phone | Redmi Note 14 Pro+ 5G, `amethyst`, Snapdragon 7s Gen 3, Adreno 810, Android 14, 4 KiB pages |
| Earlier private build | Prologue completed on v21. Player confirmed audio and saved progress on v22. |
| This source build | Host build and APK signature verified. All 40 prepared archives matched the reference hashes. Installer and transfer recovery tested against a local simulation. **No on-device run of this package yet.** |
| Other phones | Read-only inspection works independently of the install check. Installation currently requires `amethyst`, Android API 34, `arm64-v8a`, 4096-byte pages and Android user 0. |

This is a compatibility layer. Wine 11 runs the Windows environment. FEX translates x86-64 code on ARM64 using a small ahead-of-time cache and runtime JIT. ARM64EC DXVK translates D3D11 to Vulkan. An Android SurfaceView displays frames, XInput handles one gamepad and an ALSA plugin outputs stereo through AAudio. See [the findings](for_agent.md) for frame times, caveats and design details.

## Bring your own files

- A locally playable PC installation with `DevilMayCry5.exe`, `amd_ags_x64.dll`, `steam_api64.dll` and the nine matching base and patch archives. Use the original DLLs from your licensed installation. The build checks that both DLLs are present and nonempty, but it cannot confirm their origin. Keep the numbered subdirectories for any matching DLC. The pipeline supplies its own graphics defaults and skips local PC configuration files. It includes no Steam client or account services.
- The supported executable has SHA-256 `1ba17bb03b4666be03e42fe04f214bea23898765a2d37934da73b045320ac6d5`. Similar filenames are insufficient. The clock code and translation map depend on this exact build. Run `check` before downloading dependencies.
- For the reference GPU, get [DiskDVD's Turnip A8XX-Y v3.2](https://github.com/DiskDVD/TurniptoolsA8XX/releases/tag/tu_A8XX-Y3.2). Supply `AXXX-Y3.2.zip` with `libvulkan_freedreno.so` at its root or the extracted library. The build verifies the library's [pinned digest](scripts/deps.py).

## Build on x86-64 Linux

Allow **26 GiB free on the host** beyond your installed game, SDK and toolchain, and **28 GiB free on the phone** for the full reference set. Use a local Linux filesystem with executable files and symlinks for the private build directory. Keep all inputs and outputs outside this checkout. Use paths without spaces for the SDK and work directory.

Install Bash, Git, curl, GNU coreutils and tar, bsdtar, xz, zip, patch, a C/C++ toolchain, CMake, Ninja, Meson, glslang, ALSA development headers, JDK 17, Python 3.11+ with venv and pip, and Android SDK command-line tools. Set the two paths below for your host. Run the commands from the repo root.

```bash
export JAVA_HOME=/usr/lib/jvm/java-17-openjdk
export ANDROID_HOME="$HOME/Android/Sdk"
export PATH="$JAVA_HOME/bin:$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$PATH"
sdkmanager 'platform-tools' 'platforms;android-34' 'build-tools;36.0.0' 'ndk;28.2.13676358' 'cmake;3.22.1'
python3 -m venv "$HOME/.venvs/dmc5-byog"
source "$HOME/.venvs/dmc5-byog/bin/activate"
python -m pip install -r requirements.txt
bash tests/run.sh
```

Choose a new work directory. The build will create it with private permissions. Set `JOBS=2` on a memory-constrained host. The default is four parallel jobs.

```bash
GAME="/path/to/your/PC/game"
DRIVER="$HOME/Downloads/AXXX-Y3.2.zip"
WORK="$HOME/dmc5-private"
./byog check --game "$GAME"
./byog build --game "$GAME" --driver "$DRIVER" --work "$WORK"
```

The quick check verifies the executable, required files, archive sizes and index hashes. The build downloads pinned dependencies, builds FEX, DXVK and the Android components, asks for a local signing password and verifies the resulting archives. To store converted archives on a second disk, pass `--assets /path/to/empty/directory` to `build`. Leave the PC installation in place. Unchanged archives are referenced directly.

The full reference set shrank from **40.05 to 23.34 GiB** by removing high-resolution texture levels. This trades detail for space. Only two archives are rewritten. The original files stay untouched.

## Install over ADB

Enable USB debugging, connect a trusted computer, authorize it on the phone and use the exact serial shown by ADB. Inspect the phone and check the firmware before proceeding.

```bash
adb devices -l
SERIAL="your-adb-serial"
./byog inspect --serial "$SERIAL"
./byog install --work "$WORK" --serial "$SERIAL"
```

For a fresh work directory on a phone you have already checked, one command runs both stages.

```bash
./byog all --game "$GAME" --driver "$DRIVER" --work "$WORK" --serial "$SERIAL"
```

- The APK alone cannot run the game. The installer uses Android's `run-as` with the debuggable app `io.github.dmc5byog.player`. It installs no system driver and needs no root. Keep debugging access limited to trusted hosts.
- Wait for the installed message. If a transfer disconnects, rerun **install** with the same work directory and serial. It checks partial files before resuming. An unknown install, changed manifest or mismatched APK stops the process. There is no automatic upgrade or uninstall. Clearing app storage or uninstalling can erase progress.
- Pair a controller and open **DMC5 BYOG** manually. First launch may spend several minutes preparing the local FEX cache. The reference uses Borderless Window, 960 × 544 output, Interlaced, 70% image quality and TAA. A saved profile can override graphics settings.
- Keep `local.p12`, its password, `install.json`, the resulting APK, runtime, game content and all diagnostics private. The generated runtime contains files from your PC installation. The APK contains driver code and executable-specific checks. Share only the source tree.

## Credits and scope

Thanks to [DiskDVD](https://github.com/DiskDVD/TurniptoolsA8XX) for the reference Turnip build. The pipeline uses [GameNative Proton Wine](https://github.com/GameNative/proton-wine), [FEX](https://github.com/FEX-Emu/FEX), [Hangover](https://github.com/AndreRH/hangover), [DXVK](https://github.com/AndreRH/dxvk), [LLVM-MinGW](https://github.com/bylaws/llvm-mingw), [libadrenotools](https://github.com/bylaws/libadrenotools), Khronos headers and [Termux packages](https://github.com/termux/termux-packages). Versions and digests live in [scripts/deps.py](scripts/deps.py), [scripts/fex.sh](scripts/fex.sh), [data](data) and [patches](patches). Upstream licenses apply to their respective components. This independent experiment has no affiliation with Capcom.
