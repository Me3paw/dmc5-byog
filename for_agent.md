# DMC5 Android engineering handoff

Read [README.md](README.md) first. This guide records experiments on a single Redmi Note 14 Pro+ 5G (24115RA8EG, codename `amethyst`, Snapdragon 7s Gen 3, Adreno 810). Version numbers below refer to earlier private prototypes. This checkout rebuilds the v22 design under a separate package. There is no measured FPS or stability result for this package yet.

## Start with the phone

1. Ask the owner which phone and PC installation to use. Keep all local game files, account identifiers, saves, signing material and diagnostic reports out of version control, uploads and agent prompts.
2. With an authorized serial, run `./byog inspect --serial "$SERIAL"` and `./byog check --game "$GAME"`. These checks do not install or launch the app. Record the SoC, API, CPU ABI, page size, firmware, RAM, swap, available storage, GPU and visible frequency policies. Missing sysfs data means unknown. SurfaceFlinger's GLES string describes the system renderer. Confirm the actual app Vulkan device separately.
3. Compare the table below. Preserve the reference profile. Add a distinct profile and matching tests for new hardware. Keep explicit validation of the device, executable, driver and archives. Changing the accepted device name alone cannot establish compatibility.
4. Run `bash tests/run.sh`. Build locally before proposing a phone test. Get the owner's agreement before installing or starting the game. Use a new private work directory and a separate application ID for incompatible variants. Stop on the first system-level fault. Leave existing apps, profiles, system drivers, thermal limits and root settings alone.
5. Test one change at a time. Start with a tiny Windows x64 program, thread callbacks, exception unwinding and known D3D11 pixels. Then verify actual display, menu, controller, audio, add-on check, save/reload and a short Prologue action sequence. An x86 Android virtual device failed in Wineboot while physical hardware worked. A working emulator or menu is insufficient evidence of gameplay stability.

| Variable | Reference and consequence | Where to inspect |
| --- | --- | --- |
| Booster and scheduling | Xiaomi firmware assigned different CPU ceilings to different packages. Recheck the user's ordinary game booster inclusion and power mode. Compare idle and foreground policy values. Use an original ID. | `src/android/AndroidManifest.xml`, Java package and JNI names, `scripts/apk.sh`, `scripts/install.py` |
| CPU | ARM64 with ARMv8.1-A LSE atomics in DXVK and XInput. Inspect readable CPU features, e.g. `adb -s "$SERIAL" shell cat /proc/cpuinfo` for `atomics`. Check all native dependencies if changing the minimum ISA. | `scripts/dxvk.sh`, `scripts/apk.sh`, `scripts/fex.sh` |
| OS and memory | API 34, primary user, 4 KiB pages. Some objects use 16 KiB alignment. A 16 KiB device still needs validation of every ELF file, Wine mappings and translation cache. | `scripts/install.py`, `src/native/guard.c`, `src/native/budget.h` |
| GPU | Adreno 810, DiskDVD A8XX-Y v3.2, Turnip with `TU_DEBUG=sysmem`. Other Adrenos may need a different revision. A Mali or other non-Adreno GPU needs a different Vulkan backend. | `scripts/deps.py`, `src/native/turnip.h`, `src/native/wsi-*.c`, `src/shell/run.sh` |
| Game revision | Executable SHA-256, PE fields, timing fields, startup map, PAK indexes and resident/streaming pairs all depend on the build. | `scripts/profile_data.py`, `src/controller/xinput.c`, `src/shell/prepare.sh`, `data/`, `scripts/paks.py` |

## Why partial recompilation worked

An early custom SE64 and Win32 prototype reached an obscured world with a visible HUD. Large registered function tables received zero calls in some experiments. A static sweep emitted eligible ARM64 bodies for 390,337 of 407,832 candidates. Only three isolated leaf bodies were checked under QEMU. The translator's CPU state layout differed from FEX's. Calling those bodies safely also requires compatible helper calls, relocations, return paths and exception handling. Counting emitted functions would overstate coverage.

The working approach runs x86-64 game code via FEX inside Wine 11 Bionic. ARM64EC allows the translated Windows program to call native ARM64 components. A matched FEX-2608 offline compiler and loader share revision `e869aa644a16e4332cdc15c1ea0b4d13d482385d`. The compiler initialization patch loads configuration before logging. Keep compiler and loader together.

- v9 accepted 24,630 start addresses and produced a 363,600,376-byte cache. Startup crashed. A possible compiler rollover remained unproven. A later split-cache experiment had limited host checks only.
- v10 requested 2,302 startup and clock addresses. The loader reported 5,175 mapped entries. The runtime map still contained 32,284 distinct game addresses. Only 21 of those addresses overlapped the cache. None of these counts measures how often the code ran. JIT handles code outside the cache.
- `scripts/profile_data.py` creates the startup map from relative addresses. `src/shell/prepare.sh` generates the cache **on the target CPU** at first launch. It checks input hashes, a successful compiler log, FXCC magic and cached output integrity. On setup failure it selects a stock Hangover 11.16 JIT loader. Inspect `live/launch.log` for cache activation and the session's `compile.log` for compiler errors. Never transplant a phone's generated cache.

## Game clock and frame delivery

On the reference build, a two-tick maximum and three-tick reset lost simulation time below 30 FPS. A DXVK callback at Present and the XInput bridge adjust those thresholds to four and eight while retaining the 60 Hz base. The code checks image identity, clock state and timing method signatures. This checkout generates ten small C field accessors from the pinned layout. The prototype used precompiled timing methods. A new executable needs independent validation before enabling this code.

At one point the visible game ran at 23.17 FPS and 0.8373× speed. A warm window reached 27.09 FPS and 0.9911×. Large stalls still cost game time. Always measure the clock alongside frame intervals.

The renderer uses patched AndreRH DXVK 2.7.1 ARM64EC with D3D11 and DXGI. Adreno changes and disabling D3D11 float controls corrected a known-pixel mismatch. The build retains the Win32 surface request. A private Vulkan bridge converts Wine's headless path to an Android AImageReader. A shared three-buffer RGBA transport feeds a SurfaceView. The final CPU copy has a cost. Earlier synchronous GPU display work ran near 14 FPS, a fence experiment closed a descriptor twice, and acquiring the newest image stalled one trial. Preserve buffer ownership and test disconnects.

The initial Wine dimensions are 1030 × 748. The window helper restores a zero-size client after a swapchain error. Check for the final 960 × 544 swapchain. The Java view scales to that aspect ratio. A menu percentage of 70% describes the requested image quality. Internal render dimensions were never independently measured.

The launcher requests three DXVK compiler threads, frame latency 1, a 60 FPS cap, sync interval 0, raw SSBO disabled and reported device/shared memory of 1152 MiB each. These reported limits do not enforce a process memory cap. The budget monitor is compiled in observation mode. A 30 FPS cap from startup remains an unverified experiment.

## Performance evidence

Earlier Prologue action samples used displayed timestamps. Different rows can have different cache, temperature and charging states. The package comparison used the same Qualcomm 0.784.0 renderer. The v21 comparison used Turnip before audio was enabled.

| Earlier run | Displayed FPS | 1% low | Game speed |
| --- | ---: | ---: | ---: |
| v10 original ID, 70% | 23.65 | 3.71 | 0.891× |
| v13 changed ID, 70% | 32.58 | 7.01 | 0.968× |
| v13 changed ID, 100% | 28.20 | 6.18 | 0.965× |
| v21 Normal, 70% TAA | 30.45 | 14.55 | 0.996× |
| v21 Interlaced, 70% TAA | 36.12 | 12.86 | 0.988× |

All 15 non-script payloads matched in the old package comparison. The scripts differed in paths. CPU7 and CPU4 ceilings changed from 1.459 and 1.498 GHz to 2.496 and 2.400 GHz. These were policy ceilings. Actual frequencies varied. The precise booster rule was never established. The new ID `io.github.dmc5byog.player` may receive a different policy.

Each v21 row pools two short windows totaling about 25 seconds. Interlaced improved the mean but had a worse 1% low and a 241.6 ms worst hitch. About 220.8 ms elapsed before the next Present call, which took 0.32 ms. This sample alone cannot attribute the delay to the GPU. Sustained play and v22 audio performance were never benchmarked.

For an already running game with the owner's consent, use `python3 -B scripts/measure.py --serial "$SERIAL"` during approximately 12 seconds of uninterrupted gameplay. It reads overlapping SurfaceFlinger latency histories and a final XInput clock snapshot. The 1% low is 1000 divided by the mean of the slowest 1% of frame intervals in milliseconds. Speed is accumulated game time divided by elapsed wall time. The tool rejects missing overlap and less than 95% clock coverage. Layer names and clock availability vary. This version was tested with synthetic timing samples only. Report missing data if it fails. Vulkan Presents, image acquisitions, Java posts and gamepad polls can all disagree with displayed FPS.

## Graphics driver and system reboots

The reference driver came from [DiskDVD](https://github.com/DiskDVD/TurniptoolsA8XX/releases/tag/tu_A8XX-Y3.2). ZIP SHA-256 was `92597fb7a58a463be69288c73a0b7764cabd1da72be542db44ea92c710271a7a`. The build pins the extracted library separately. The app loads it via libadrenotools and checks for one Mesa Turnip device. `TU_DEBUG=sysmem` forces system-memory rendering. Verify the driver name and ID in session stderr. A newer release requires its own tests.

### System reboots

Four full reboots on OS1.0.5.0.UOPMIXM followed a battery communication stall on `PMIC_RTR_ADSP_APPS`, an ADSP restart attempt and the kernel panic `srcu notifier chain for lpass:before_shutdown taking too long`. The panic followed the restart request by about 20–22 seconds. An older unrelated trace contained an audio heap assertion, absent from these four. Their initial trigger remains unknown. There were 46 earlier GPU hangs associated with the game. None appeared in the observed Turnip boot, yet the same panic recurred. The issue also predates audible playback.

Available RAM reached 132.5 MiB in the menu. The process tree peaked at roughly 2,442 MiB swapped. The last recovered segment tracked about 1,567.5 MiB of Vulkan allocations. Logs had missing tails. There was no confirmed memory-kill, temperature threshold or device-lost explanation. The player later completed the Prologue on OS1.0.7.0.UOPMIXM. One success does not establish a firmware fix.

Stop testing after a system hang, stalled battery telemetry or a reboot. Avoid repeatedly querying unresponsive Android services. Once the phone has recovered, ask before collecting a private bug report. The reference evidence survived in `dumpstate_board.txt` inside the post-reboot report. Previous-boot logcat was empty and unprivileged pstore access failed. A persistent ADB connection during gameplay was unnecessary. Never post a raw bug report.

## Audio, input and saves

- Earlier builds routed ALSA to a null output. v22 used Wine's ALSA driver, a custom ALSA ioplug and Android AAudio on the default route. Output is signed 16-bit stereo at 48 kHz. AudioFlinger showed an active track with zero reported xruns during a short sample and the owner heard audio. This establishes the output path. The game's internal middleware was not established. Check `src/native/aaudio.c`, the generated ALSA config and `HOM27Audio`.
- Android events update a shared `live/pad.bin` page. ARM64EC XInput reads one slot, latches short presses and clears on focus loss. Five simulated jumps gave 18 ms median press-to-poll and about 112–164 ms until visible movement. Physical Bluetooth latency and rumble remain unverified. Pair the controller before launching.
- Each launch creates a fresh Wine prefix. User data persists under `live/player/users`. Some game builds also use `game/win64_save`. The installer never imports an old account or save. Preserve all matching files together and leave unrelated accounts alone.
- An imported profile overrode the INI, set Normal 100%, high details and ultimately a 640 × 480 fullscreen output. Mixing a previous `data00-1.bin` with different progress produced “No save data exists”. The successful recovery used the matching account and save set, changed Options → PC Options → Graphics in-game, exited Options to save, then cold-loaded and checked progress. Keep `data000.bin` and `data003slot.bin` paired with their profile.
- Choose Borderless Window, the first resolution entry, Interlaced, 70%, TAA, Minimum shadows and Shadow Cache on. The menu may still say 640 × 480 while the borderless buffer follows the 960 × 544 desktop. Verify the actual buffer and a subsequent cold load. See `data/default.ini` for the remaining settings.

## Repacking and build verification

The reference had 84,248 records in 40 archives. The two rewritten PAKs are the base and patch 005. The plan trims upper mip levels from both sides of 6,883 resident/streaming pairs. It leaves retained BC blocks intact and preserves shared payloads, record order and all 31 numbered DLC archives. With all inputs present the output totals 25,064,501,518 bytes. DLC recognition does not prove every character or mission playable.

`data/textures.tsv` stores archive ordinal, record key, dropped level count and new length. Ordinals depend on the order in `data/paks.json`. Keep the order stable. `index_sha256` checks the original header and table. `sha256` verifies each final file. Never substitute new hashes just to pass an unexplained mismatch.

The host build verified all pinned HTTP downloads, 326 Wine files and a signed ARM64 APK. The generated startup map, D3D11/DXGI DLLs, Vulkan bridge and AAudio plugin matched the private v22 reference byte for byte. The FEX pair was rebuilt from the matched revision. The launcher, package, clock accessors and fresh profile setup differ. The simulated installer tests cover corrupt transfers, resume, existing progress, wrong devices and active processes. A real fresh install, launch and cold reload of this repository's APK remain unverified.

## Read-only diagnostics

Run these on an authorized device after the owner has launched the app. Read logs before another launch replaces them.

```bash
PKG=io.github.dmc5byog.player
BASE=files/ec25/wine01
adb -s "$SERIAL" shell run-as "$PKG" tail -60 "$BASE/live/launch.log"
adb -s "$SERIAL" shell run-as "$PKG" tail -20 "$BASE/live/budget.log"
adb -s "$SERIAL" shell run-as "$PKG" cat "$BASE/current"
adb -s "$SERIAL" logcat -d -t 1500 -s HOM25Live HOM25Budget HOM27Audio
```

The `current` file names the latest session directory. Inspect its `stderr`, `frames.log`, `compile.log`, DXVK logs and `rc` locally when present. A truncated or zero-filled tail can miss the failure. The launch and budget logs are replaced on startup. Preserve user saves and omit private paths, serials and identifiers from any shared findings.
