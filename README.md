<p align="center">
  <img src="assets/banner.jpg" alt="Longshot Oberon: the Longshot on the PS5's Oberon die" width="100%">
  <br>
  <sub><sup>Die shot of AMD Oberon (PS5 SoC) by Fritzchens Fritz, via <a href="https://www.tomshardware.com/news/amd-oberon-playstation-5-soc-die-says-cheese-to-the-camera">Tom's Hardware</a></sup></sub>
</p>

<h1 align="center">Longshot Oberon</h1>

<p align="center">
  <b>A static recompilation, running natively on the base PlayStation 5</b><br>
  Title <code>PPSA93339</code> · <b>native 60 fps, stable</b> · AMD FSR 4 and HDR10 · optional frame generation to 120 Hz · built from your own game file in one command, on Linux, WSL, Windows or macOS
</p>

<table align="center">
  <tr>
    <td><a href="#status-and-performance"><b>Status and performance</b></a></td>
    <td><a href="#introduction">Introduction</a></td>
    <td><a href="#upstream-longshot-for-pc">Upstream: Longshot for PC</a></td>
  </tr>
  <tr>
    <td><a href="#lossless-frame-generation">Frame generation (optional)</a> · <a href="#sony-qssr-experimental">Sony QSSR (experimental)</a></td>
    <td><a href="#install-and-play">Install and play</a></td>
    <td><a href="#addons-mods-and-button-prompts">Addons: mods and button prompts</a></td>
  </tr>
  <tr>
    <td><a href="#settings">Settings</a></td>
    <td><a href="#custom-implementations">Custom implementations</a></td>
    <td><a href="#my-own-manual-fixes-and-tests">My own manual fixes and tests</a></td>
  </tr>
  <tr>
    <td><a href="#build-from-source">Build from source</a></td>
    <td><a href="#credits">Credits</a> · <a href="#license">License</a></td>
    <td><a href="!READFIRST_LIMITS_REACHED.md"><b>Limits reached</b></a></td>
  </tr>
</table>

> [!IMPORTANT]
> **kstuff and ShadowMount (ShadowMountPlus) are mandatory.** Both must be running on the console, or the title does not start.

---

## Status and performance

> [!NOTE]
> **4.7.0: 1440p is the default, 4K holds 60, and the controller follows the hero.** The picture goes out at 1440p now, with the 3D at 90% and AMD FSR 4. At 4K, FSR 3.1 draws in FSR 4's place and the render scale finds its own level. HD rumble, light bar and triggers answer to what the hero does and holds. Textures shrink less on turns and come back sooner. Memory no longer goes with every hour of play, a loud note into the microphone no longer halves the frame rate, and frame generation to 120 costs less. Sony's QSSR can be tried as an upscaler, from your own library file: [purely experimental](#sony-qssr-experimental).
>
> **Updating? Copy four files this time:** `eboot.bin`, `longshot_env.txt`, `longshot_options.ini` and `sce_sys/param.json` (into the `sce_sys` folder). The new values for sharper turns, the 1440p default and VRR are in the last three. The new `longshot_options.ini` also puts your own menu settings and button layout back to the defaults.
>
> The builder translates the game once more (5 to 15 minutes on the PC). The console's shader cache is kept. Coming from before 4.5.0, the console also builds a small part of its cache again at the first start (no more than ~10 minutes).

### Measured performance on a base PS5

From the console's kernel logs, with AMD FSR 4 and no frame generation where a row doesn't say otherwise:

| Setup | Measured on a base PS5 |
|---|---|
| **1440p at 1.00** (native, scale fixed) | **59.9 fps** median (**53 of 62** windows of play ≥ 59.5 fps); GPU **14.5 ms** median, **15.4 ms** max of 16.7; render thread **10.3–11.6 ms**; median **2,036** draws, up to **3,392**; **0** slow frames away from the one area change; **0** memory emergencies |
| **1440p at 0.80** | **59.7 fps** average (**93%** of windows ≥ 59.5 fps) over 8 minutes; **97.2%** of frames within 17.8 ms (**2 of 14,694** over 30 ms); GPU **12.1 ms** median, **13.4 ms** p90, **14.5 ms** max; one scene with FSR 3.1 and FSR 4: **7.9 ms** and **12.9 ms** |
| **4K (3840×2160) at 0.80** | **59.9 fps** median, **59.0** average (**74%** of windows ≥ 59.5 fps, **93%** ≥ 57) over 8 minutes; **59.3** new pictures a second on the screen; GPU **13.9 ms** median, **15.4 ms** p90, **17.7 ms** max with **FSR 3.1**; median **2,187** draws, up to **4,026**; the render scale moved by itself between 0.60 and 0.70; 36–47 fps for a few seconds on entering an area; **0** memory emergencies |
| **4K (3840×2160) at 0.75 with Sony QSSR** ([experimental](#sony-qssr-experimental)) | **59.9 fps** median, **59.5** average (**92%** of windows ≥ 59.5 fps, **97%** ≥ 57) over 2 minutes; GPU **13.9 ms** median, **14.4 ms** p90, **15.2 ms** max, **2.85 ms** of it QSSR; median **1,916** draws, up to **3,114**; the render scale stayed at 0.75; 39 fps for about 3 seconds on entering an area |
| **CPU** | about **4.4 µs a draw** on the render thread: **60 fps** up to **4,097** draws, **57.9 fps** at **4,627** |
| **Memory** | **1–2 GB** free in play at 1440p (0.8 at the least), about **0.9 GB** at 4K (0.46 at the least); **0** emergencies in play at 1080p, 1440p and 4K |
| **Frame generation to 120** (optional) | **1080p:** **60.0 fps** median base, **2.26 ms** of the GPU for a made frame, **0** late. **1440p, scale free:** **59.9 fps** median base, **1.67 ms** (**3.28 ms** max), **0–1** late. Two passes that test build left out are on again: about 1.5 ms more at 1440p (an estimate) |
| **Heat** | CPU about **67 °C**, GPU **52 °C**, fan **31%** in play |

The shipped profile (**1440p** output, **0.90** render scale, **AMD FSR 4**, frame generation off) sits between the two 1440p rows: about 13.7 ms of the GPU's time a frame, worked out from them.

- **Settings to start from:** the shipped ones. On a 1080p TV, set **Output resolution** to 1080p: it takes about 3.5 ms less of the GPU a frame, and the TV shows no more than that. At 1440p, **1.00** is a little sharper and holds 60 in most places (in three runs, 77 to 87% of the time at 59.5 fps or more). **0.80** leaves room for heavy scenes or 120 fps frame generation.
- **4K:** choose it under **Output resolution**. FSR 4 takes about 11 ms a frame more than FSR 3.1 at that size (scaled up from 1440p), so FSR 3.1 draws in its place. FSR 4 is back at 1440p and below, or at 4K with the 30 fps cap. Forced on at 4K (`RX_VK_FSR4_4K=1`) it ran at 51 fps with the scale at its floor of 0.50, and at 38 fps at 1.00.
- **FSR 4 or FSR 3.1:** FSR 4 shows most where the 3D is drawn well below the output, such as 1440p at 0.50 to 0.70. Near 1.00 they look much alike. At 1440p it takes about 5 ms more of the GPU a frame (less at 1080p), and 66 MB (1080p) to 112 MB (1440p) of memory. FSR 3.1 draws while there is no room for it.
- **Sony QSSR (experimental):** it takes 1.8 ms of the GPU a frame at 1440p from 0.90 and 2.85 ms at 4K from 0.75, close to FSR 3.1 and well under FSR 4. It needs your own library file and has had one evening of testing. See [Sony QSSR](#sony-qssr-experimental).
- **If a heavy place dips:** the render scale steps down by itself while the GPU is what holds a frame up, and back up after. Lower it a step in the menu, or take FSR 3.1, if that is not enough.
- **Frame generation is optional.** 60 needs none of it. It is there for a 120 Hz TV, or to show 60 from a locked 30. See [Lossless frame generation](#lossless-frame-generation).

**Good to know**
- **The first start takes about 1.5 hours, once:** the console translates every shader of the game. See [First start](#first-start), also for the black title screen that can follow it.
- **HDR needs the new `param.json` on the console.** The console takes HDR10 only from a title whose `sce_sys/param.json` says so. If you
  update by copying `eboot.bin` alone, the menu says "(not active)" and the picture stays SDR: copy `dist/PPSA93339/sce_sys/param.json`
  into `/data/homebrew/PPSA93339/sce_sys/` too, then start the game from the home screen. See [HDR](#hdr).
- **VRR (experimental) needs 4.7.0's `param.json` too.** On a TV with VRR and 120 Hz, both allowed in the console's Screen and Video settings, the screen waits for each frame, so one that comes a little late is no stutter. I have no such TV to test it on.
- **Loading a new area** can still hold a few frames up on fresh builds. Repeated sessions stabilise.
- **Found something else?** Please open an issue with a recorded kernel log (while `HOS_KLOG=1` is set in `longshot_env.txt`). You can use PS5Upload or klogserv to record the kernel log.

Earlier releases, what they brought and their numbers: [NOTES.md](NOTES.md#earlier-releases). What changed in 3.0.0 and how: [RELEASE_VER3_DOC](RELEASE_VER3_DOC/).

---

## Introduction

Longshot Oberon is a port of [Longshot](#upstream-longshot-for-pc), a static recompilation of a console game, to the **base PS5**. *Oberon* is the codename of the base PS5's system-on-chip,
and this port is tuned for it specifically: its 12 GB of memory for a title, its 6.5 cores' worth of CPU time, and its
RDNA2-class GPU driven through RADV, Mesa's Vulkan driver, built for the console.

The game's ARM64 code is translated to C ahead of time and compiled for the console's Zen 2 CPU. The game's NVN graphics
calls are recorded and replayed through Vulkan, and its shaders are translated to SPIR-V. Nothing is emulated at run time.

**The builder.** This repository holds no game files. Its release zip (`longshot-oberon-4.7.0.zip`) carries the source
and every tool the build needs, prebuilt for Linux and for Windows: the compiler, Python, the PS5 payload SDK, the graphics
driver, FFmpeg and the rest. Put your own game file in the unzipped `longshot_oberon` folder and run the builder for your
system, `bash build.sh` on Linux or WSL, or double-click `build.cmd` on Windows. Both make the same `eboot.bin` from the
same zip and game file. Out comes `dist/PPSA93339`, ready to copy to the console: the executable, the game's shader list, the PS5 button
prompts, the data mods, and the settings this port ships with. Nothing is downloaded and nothing is installed on your PC.
See [Install and play](#install-and-play), or [HOW_TO_BUILD.md](HOW_TO_BUILD.md) (also in the release zip) for the build steps alone.

**What it is built on.** The port started from the very first, primitive PS5 Hookshot release
([mihawk-99/PS5_Hookshot](https://github.com/mihawk-99/PS5_Hookshot) `ps5-v0.1.0-beta.2`). That release booted the game on a
PS5; on a base console it hung the GPU on the first 3D frame and ran out of memory at the first area change. From there
it was merged with Longshot v3.0.0-rc.4 and has followed Longshot's releases and nightlies since, porting their fixes
by hand, with the base-console work described below on top.

**What it is not.** It is not a fork of, and does not build on,
[heydemoura/PS5_Longshot](https://github.com/heydemoura/PS5_Longshot). That project was initially aimed at the PS5 Pro (inherited from Mihawk's) and is a
separate line of work. Two fixes are shared because both projects took them from Longshot (the voices' romfs paths,
Longshot #1346, and the stepped character-shadow storage, Longshot #1256), and the mutex index lookup (`HOS_MUTEX_IX`
in `host/nn_os_sync.c`) was ported from `heydemoura/PS5_Longshot` PR #75 (based on `iaminto`'s ProsperoHookshot), credited below.

---

## Upstream: Longshot for PC

**[Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot)** by MagicBeanDev is the PC version and this port's
upstream: the renderer, the runtime, the lifter and most of the fixes come from it. If you want to play on a PC, use
Longshot. Longshot itself grew out of NotRexed's [Hookshot](https://git.notrexed.dev/Hookshot/Hookshot).

What was taken from Longshot, release by release and PR by PR, is in the [Credits](#credits).

---

## Lossless frame generation

**Optional since 4.5.0.** The game runs at its own 60 now, and that is the way to play. Frame generation makes a frame between each two of the game's:

- **from 60 up to 120** on a 120 Hz TV. Experimental: untested on my hardware;
- **from a locked 30 to 60**, as this port did before 4.5.0. The GPU has twice the time for a frame then, which is room for a higher render scale. It looks smooth, but it doesn't feel like 60 so I'd avoid it.

Two makers are there: AMD FSR 3.1's, built in, and Lossless Scaling's, read from **your own** `Lossless.dll`. Nothing of Lossless Scaling is included.

**Supported:** the `Lossless.dll` of Lossless Scaling **3.3** (LSFG 4, since 4.0.1) and of **3.2.2 and earlier** (LSFG 3.1). The title
uses whichever your DLL has.

It is not Lossless Scaling as it runs on a PC. On top of the manual work already done for FSR 3.1's frame generation (the HUD
kept out, fades, speech bubbles, menus, cuts and pacing), it was heavily reworked and optimized for this game to take away
ghosting and judder:

- The world stays straight in camera turns, placed by the game's own camera and depth.
- The hero and other characters follow their own motion: no second, half-transparent hero.
- Trees, gravestones and statues close to the camera no longer leave a ghost.
- 180° turns keep the hero and his shield whole, at 60.
- A made frame takes 5.1 ms of the GPU's time at 1440p output with LSFG 4, 2.1 ms with FSR 3.1's. Only the one in use takes memory.

**To turn it on,** in the in-game menu (`Touchpad + Options`), **Graphics**:

1. **Frame generation** `2x`. It changes at once and is saved.
2. For 120: **Game frame rate cap** `Unlocked` and **Frame generation to 120 Hz** on. For 60 from a locked 30: **Game frame rate cap** `30 fps locked`.
3. For Lossless Scaling's: buy and install [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) on Steam, copy `Lossless.dll` from its install folder to
   `/data/homebrew/PPSA93339/lossless/Lossless.dll` (make the `lossless` folder), start the title, and set **Frame generation by** to `Lossless Scaling`.

Without the file, AMD FSR 3.1 makes the frames. Everything that was made and fixed, with numbers and switches, is in
**[LOSSLESS.MD](LOSSLESS.MD)**.

**With frame generation on:**
- Keep the Upscaler on **AMD FSR 3.1** or **AMD FSR 4** (Sony QSSR is given the same and should do, but I haven't tried it). With Off, it gets only the camera's motion, not the characters': the hero and NPCs ghost on the made frames.
- See-through glowing effects (a dead ghost's soul, the guide's halo, some flames) can ghost or double with FSR 3.1's when they move fast: they are particles with no motion of their own for it to follow.
  Lossless Scaling's works from the picture itself and usually follows them better.
- Fast 180° turns with Lossless Scaling's can show a few stray pixels around the hero for a moment.

---

## Sony QSSR (experimental)

**New in 4.7.0, and purely experimental.** QSSR is the machine-learned upscaler of the PS5 Pro. Here it runs on the base PS5 as a choice on the Upscaler row, read from **your own** `libScePsmlMfsr2b.prx`. Nothing of it is included.

**To try it:**

1. Get `libScePsmlMfsr2b.prx` from a PS5 game **you own** that comes with it, decrypted. Please don't ask for the file here or share it.
2. On the console, make a folder named `qssr` yourself, in the root of `PPSA93339` (the build doesn't come with one), and put the file in it: `/data/homebrew/PPSA93339/qssr/libScePsmlMfsr2b.prx`.
3. Start the title. In the in-game menu, **Graphics**, set **Upscaler** to `Sony QSSR`. It changes at once and is saved.

FSR 3.1 draws until QSSR is ready, and whenever it can't run: the row's help says why, and the kernel log says more. At each start the title writes an adjusted copy (`longshot_mfsr2b.prx`) beside your file, which itself stays as it is.

**Measured in one evening** on one base PS5 (firmware 13.00), frame generation and HDR off:

| | 1440p from 0.90 | 4K from 0.75 |
|---|---|---|
| QSSR's part of the GPU's time, a frame | **1.8 ms** (2.3 ms at most) | **2.85 ms** (3.35 ms at most) |
| The whole frame on the GPU | **10.1 ms** median | **13.9 ms** median |
| Frames a second in play | **59.9** median, **59.7** average | **59.9** median, **59.5** average |
| Its memory | **67 MB** | **97 MB** |

- **At 4K the render scale stops at 0.75 with it.** Its time grows with the scale, and above that it would pass what FSR 3.1 takes, by my estimate.
- **The picture:** no faults seen so far. On a 1080p TV I can't tell it from FSR at 1440p or 4K output, which such a TV shrinks anyway. How it compares on a 4K screen is open.
- **Not tried yet:** frame generation, HDR, 120 Hz and long sessions with it, and any other firmware.
- **One build of the file was tried:** version 1.1, 927,818 bytes, SHA-256 `3e038374368d196c9bc42cc0167e80a63f29d4413d7110e4233b3bfb3ae25a18`. Another one may be refused, and FSR 3.1 draws then.
- **If the title doesn't come up or the picture breaks:** set `RX_VK_QSSR=0` in `longshot_env.txt`, or take the file out of the folder.

---

> [!CAUTION]
> **Files in the title folder that can't be deleted.** Some files the title creates on the console, mostly in
> `cache/` (the shader cache, `longshot_swap.bin`), can refuse to be deleted or overwritten over FTP because of the
> permissions they were created with. Set the folder's permissions to `777` recursively, then delete:
>
> - **FileZilla (or a similar FTP client):** right-click the folder → *File permissions…* → numeric value `777`,
>   tick *Recurse into subdirectories* → *Apply to all files and directories* → OK. Then delete the files.
> - **A shell on the console:** `chmod -R 777 /data/homebrew/PPSA93339` and then `rm` what you need to remove.
>
> Only do this **inside `/data/homebrew/PPSA93339`**. Never change permissions on system folders or anything
> outside your homebrew folders. Close the title before you delete anything from it.

## Install and play

> **Build it from your own copy.** This port ships no game data; you build it from a game you own and dumped yourself.
> Distributing it already built with the game included (a PKG, FPKG or an archive of the whole project) is piracy and is
> not supported. Please keep the credits intact. See [Distribution and repacking](#distribution-and-repacking).

### What you need

- **The game:** your own dump of title `0400486024DEC000`, version 1.1.1 (v131072), dumped by yourself as a `.nup` file. Since 3.0.0 the builder doesn't hash check the game file by default
  (it runs with `--skip-hash-check` and says so when it starts): players with good dumps were told theirs was wrong.
  A damaged dump shows up in the game itself, as crashes or wrong pictures. These are the hashes of a good one:
 
  MD5:e5b85cea14686c5c6c75d05d57cb78a3
  SHA-256:a6c3a78cc8eae635b70c8cf8c4871685fa1fb204279169f30efbb62ab9e98be5

  Other versions are not tested. If builds fail in random places or the game crashes where it didn't before, the
  PC's memory may be returning wrong bytes: test it (MemTest86) and turn off memory overclocking (XMP/EXPO) before
  trusting a build (Including this because my own RAM was going bad while working on this)
- **The console:** a **base PS5** (disc or digital) on a jailbroken firmware. **kstuff and ShadowMount (ShadowMountPlus) are
  mandatory**: the title does not start without them. The Pro has more memory and native mesh shaders; this port does
  not target it. FALLBACK MESH SHADERS AS COMPUTE SHADERS ARE USED HERE, BUT THERE IS A MECHANISM THAT SHOULD ALLOW PRO TO USE NATIVE SHADERS.
- **The PC:** 64-bit Linux, Windows 10/11 with WSL2 (Ubuntu), or plain Windows 10/11 (`build.cmd`, no WSL). At least
  8 GB of memory for the build (the builder runs one compile per 6 GB), about 10 GB of free disk space, and 30–120
  minutes depending on your machine.

### Build the title

1. Download the release zip (`longshot-oberon-4.7.0.zip`) from the [Releases](../../releases) page. On plain Windows,
   skip to [Build on Windows](#build-on-windows-no-wsl).
2. Unzip it **inside Linux or WSL** (your Linux home folder, not a Windows drive: it builds several times faster there).
   On WSL, open *Ubuntu* and run:
   ```bash
   cd ~
   cp /mnt/c/Users/<you>/Downloads/longshot-oberon-4.7.0.zip .
   sudo apt install -y unzip    # if unzip is missing
   unzip longshot-oberon-4.7.0.zip
   cd longshot_oberon
   ```
3. Build, giving it your game file (a Windows path is under `/mnt/<drive>/`):
   ```bash
   bash build.sh /mnt/d/Games/game.nup
   ```
   Or copy `game.nup` into the `longshot_oberon` folder and run `bash build.sh` with no game file: the `.nup` beside
   `build.sh` is used.
   Options: `--jobs N` (files compiled at once; fewer if the build is killed for memory), `--out DIR` (also copy the
   finished folder there). An interrupted build continues where it stopped when you run it again. If one file's
   compile crashes (clang killed for memory), run the same command again: only what failed is compiled again.
   `build.sh` builds with the release's tested settings (`RX_FP_NATIVE=2`, `GAME_LIFT_FAST=1` and the shipped profiles), as
   `build.cmd` does; set one empty (`RX_FP_NATIVE= bash build.sh`) to build without it.

The result is `dist/PPSA93339`. Everything in it that was made from your game (`eboot.bin`, `image.bin`,
`longshot_shaders.bin`, `prompts/`, `loading_icon.bin`) is yours alone: don't share it.

Each build puts the shipped `longshot_env.txt` and `longshot_options.ini` (the menu's settings) into `dist/PPSA93339`. If the ones there were different (your own
edits), they are kept beside them as `longshot_env.previous.txt` and `longshot_options.previous.ini`.

**Updating?** Unzip the new release over your old `longshot_oberon` folder, or into a fresh one, and build as usual: files that only an older release had are left alone and
never built (since 4.6.0; before that, they could stop the build). See [HOW_TO_BUILD.md](HOW_TO_BUILD.md#updating-from-an-earlier-release).

### Build on Windows (no WSL)

The same release zip builds on plain Windows: its `deps\windows\` folder carries LLVM 18.1.8, Python 3.12 and the build's
helpers for Windows, so nothing is installed. Unzip the release zip anywhere (a short path such as `C:\longshot` is best),
copy `game.nup` into the `longshot_oberon` folder, beside `build.cmd`, and double-click `build.cmd`. About an hour the
first time. The title folder is `longshot_oberon\dist\PPSA93339`; the window and `build.log` end with where to put it and
`eboot.bin`'s sha256. Options (`--jobs 3`, `--out DIR`) go in a one-line `build_args.txt` beside `build.cmd`, or after
the game file on a command line (`build.cmd D:\Games\game.nup --jobs 3`). An interrupted build continues where it stopped
when you run it again. From the same zip and game file, `build.cmd` and `build.sh` make the same `eboot.bin`.

### Build on macOS

Community-maintained and **unconfirmed/untested by the maintainer** (Linux/WSL and Windows are the tested builders). The same release zip builds on Apple Silicon macOS using Homebrew's toolchain instead of the Linux binaries in `deps/`.
The PS5 payload SDK, PS5_Vulkan, FFmpeg and zstd still come from the zip. Allow 10 GB of free disk space and
30–120 minutes for the first build.

```bash
brew install llvm lld coreutils python@3.12
unzip longshot-oberon-4.7.0.zip
cd longshot_oberon
"$(brew --prefix python@3.12)/bin/python3.12" -m venv .venv
.venv/bin/python -m pip install -r requirements.txt      # capstone, unicorn, numpy, zstandard, lz4, and the prompt tools
bash build.sh "/path/to/your/game.nup"
```

`build.sh` finds Homebrew's `clang`, `llvm-ar`, `llvm-objcopy`, `llvm-profdata` and `lld` itself, sets `SDKROOT`
from `xcrun`, picks up `.venv/bin/python` automatically (or `PS5_PYTHON` if set), and builds a Mach-O
`work/tools/ps5-native-tool` from the bundled `deps/PS5_Vulkan/tooling/native` sources automatically when the bundled
binary is Linux ELF (or uses `PS5_NATIVE_TOOL` if set). `zbic.so` and `liba64emit.so` are also built from source on
first use, and `ps5/tools/link.sh` falls back to the bundled `libclang_rt.builtins-x86_64.a` when Homebrew Clang does
not ship the Linux-target archive. The result is the same `dist/PPSA93339` the other two builders produce. For more
options and troubleshooting, see [HOW_TO_BUILD.md](HOW_TO_BUILD.md).

### Put it on the console

1. Copy the whole `PPSA93339` folder to `/data/homebrew/PPSA93339`.
2. Copy your game file, named `game.nup`, to one of these (the first one there is used):
   - `/data/homebrew/PPSA93339/game.nup`: in the title folder itself, so everything is in one folder;
   - PS5_Lichii's or Eden's rom folder, if it is there already;
3. Start **Longshot Oberon** from the home screen (ShadowMountPlus puts it there) or from your homebrew launcher.
ALSO TESTED - GAME LAUNCHES FROM EXPANSION SSD (EXT1) UNTESTED ON EXTERNAL SSD

### First start

The first start translates every shader of the game into `/data/homebrew/PPSA93339/cache/` (about 6.8 GB, 1.5 hours).
The title closes itself when it's done, because the translation's memory isn't given back. Start it again to
play. Later starts load from the cache. The cache is rebuilt only when a build changes the shader translator, and each
build prints its stamp (`2ad58d0865030a27`, unchanged since 1.2.0: a cache prepared by 1.2.0 stays valid).

The first start or two after that can show a **black title screen**: right after the cache is built the console reads it
for the first time, and the title screen can finish loading before its background has. Press a button and the title
menu should come up; if not, close the title and start it again (it can take two or three tries). Loading a save on
these first starts can also be slower than usual. It's back to normal after that, and nothing needs to be deleted.

Coming from the old `PPSA99024` Hookshot folder? Move its `cache/` into `PPSA93339/` and you keep the prepared shaders.
Then rename `hookshot_env.txt` to `longshot_env.txt`: this build reads only the new name.

**Bringing saves over?** Copy them into `PPSA93339/user/save/` and make sure the title can write them. A transfer tool
that copies them as another owner (root, read-only) leaves the game on "Saving..." for good. Since 3.0.1 the title takes
such files over itself when it can, and otherwise says so in its log; over FTP, `chmod -R 777` on `user/save/` fixes it.

---

## Addons: mods and button prompts

The title reads *romfs* mods from its `mods/` folder (`mods/<name>/romfs/...`, as emulators lay them out). A folder whose
name starts with `_` is skipped, so renaming a folder turns a mod on or off. The builder puts these in `mods/`:

| Mod | On by default | What it does | Measured |
|---|---|---|---|
| `PerfCombo` | yes | Sun-shadow reach 200 m with two cascades (`gsys/ModelSceneConfigParam`), and NPC shadows that fade out at 13–16 m (`System/GameGraphics/LocalDepthShadowParam`) | Lighter shadow work in busy scenes; MainField's sun shadows fade by 200 m anyway |
| `_PerfShadow500` | no | Sun-shadow distance of the first cascade 3000 → 500 (`gsys/ModelSceneConfigParam`) | 2,500–2,999 draws: 30.7 → 34.3 fps; lighter scenes unchanged |
| `_PerfShadow200` | no | The same at 200 | Further, more visible cut |
| `_PerfShadowLite` | no | 200, and two shadow cascades instead of three | Untested |
| `Saturation115` | yes | Turns on the game's own (shipped but disabled) colour-correction step, at saturation 1.15 with a neutral tint (`agl/ColorCorrectionParam`) | Visual only |
| `_Saturation130` | no | The same at 1.30 | Visual only |

Use one shadow mod (PerfCombo or one PerfShadow) and one saturation mod at a time: each group replaces the same file.
WARNING: Mods have largely been untested. This is very experimental.

**PS5 button prompts.** The builder runs Longshot's prompt generator on your game files. It redraws the game's button
icons (dialogue, hints, menus, the flute notes, the pause-menu controller) for other controllers from Kenney's CC0
Input Prompts, and writes them to `prompts/`. `longshot_options.ini` ships with `button_prompts=4`: PS5 icons. They
follow your button bindings.

---

## Settings

### In-game menu (`Touchpad + Options`)

Press **Touchpad + Options** (Touchpad click + Start) on your DualSense at any time to open and close the in-game settings menu. The menu comes from upstream [Longshot](#upstream-longshot-for-pc) (Dear ImGui) and is tailored for the base PS5 in 3.1.0: PC-only and boot/OOM-breaking rows are hidden, and everything you change is saved straight to `longshot_options.ini`.

| Tab | What's available on PS5 |
|---|---|
| **Graphics** | **Output resolution** (1080p / 1440p / 4K, default 1440p; applies on restart and switches the PS5 HDMI display mode), **Render scale** (`1.00` down to `0.35` in `0.05` steps, default `0.90`, **live**), **Upscaler** (`Off` / `AMD FSR 3.1` / `AMD FSR 4` / `Sony QSSR`, default AMD FSR 4, **live**; QSSR is [experimental](#sony-qssr-experimental) and needs your own file), **Sharpness** (`0–100`, default `30`, **live**), **Anti-aliasing** (the game's own: `On` / `Auto` / `Off`, default `Auto`: left out while FSR 4 or QSSR smooths the edges itself, on with FSR 3.1, **live**), **Reactive mask** (`On`/`Off`, default `On`, **live**; FSR 3.1's), **Frame generation** (`Off` / `2x`, default `Off`, **live**), **Frame generation by** (`FSR 3.1` / `Lossless Scaling`, **live**) and **to 120 Hz** (see [Lossless frame generation](#lossless-frame-generation)), **Game frame rate cap** (`30 fps locked` / `Unlocked`, default `Unlocked`, **live**), **VRR** (`On` / `Off`, default `On`, **live**, experimental: for a TV with VRR and 120 Hz), **CRT filter** & lines, **HDR** (`Off` / `Expanded` / `Native`, applies on restart; with its paper white, peak brightness and contrast, **live**; see [HDR](#hdr)), **Anisotropic filtering**, **Shadow resolution** |
| **Audio** | **Volume**, **Speaker layout** (`Auto`, `Stereo`, `5.1`, `Mono`; channel layout changes apply on restart), **Microphone** (`Off` / DualSense mic for the flute), **Controller speaker** (`Off` / `On` / `On, and the TV`, default `Off`, **live**) and its volume |
| **Gameplay** | **FPS counter** (level, corner, size, details), **Menu size**, **Field of view**, **Text speed**, **Text size**, **Skip title screen**, **Game language**, **Menu language** (Chinese, Japanese and Korean drawn with Noto Sans CJK since 3.3.0), **Skip opening** |
| **Controls** | **Disable camera centering**, **Invert camera X / Y**, **Camera speed**, **Stick dead zone**, **Rumble strength**, **HD rumble**, **Light bar** (`Dynamic` / `Hearts`) and **Trigger feel** (all three `Off` at first, **live**; see [Controller](#controller)), **Motion controls** (DualSense gyro on/off, X/Y sensitivity, invert, deadzone), **Button prompts**, **Layout preset & custom bindings** |
| **Debug** | **Debug tools** (4.0.0: these now work on the PS5): switch between the young and the grown hero, teleport, inventory editor, no-clip, free camera, movement speed, time of day, mark and return, cheats and damage taken |

### HDR

1. Turn HDR on in the console: Settings → Screen and Video → Video Output → HDR → On When Supported (or Always On). The TV's HDMI input has to take HDR too.
2. In the game's menu, Graphics → HDR: **Expanded** or **Native**. It goes in at the next start.
   - **Expanded** takes the game's finished SDR picture and gives its bright parts room above white. It is the safe choice, also for a TV with basic HDR.
   - **Native** takes the scene's light as the game works it out, before it is squeezed into SDR.
3. **HDR paper white** is how bright plain white is (200 nits; lower it if the picture looks washed out in a dark room), **HDR peak brightness** what your TV can reach
   (400 to 600 for a basic HDR TV), **HDR contrast** to taste. They move the picture at once, and show only while HDR runs.

If the row says "(not active)", its help line says why. Most often the console still has the title's old `param.json`: see [Status and performance](#status-and-performance).

### Controller

- **Controller speaker** (Audio tab): the guide's voice, the menus, money, hearts, bottles, the fishing rod and more from the DualSense itself, as Longshot's
  mod does it on a PC. **On**: most of them there alone. **On, and the TV**: from both.
- **HD rumble** (Controls tab): the game sends its fine vibration as four tones, two for each hand. The DualSense's voice coils play them as they are instead
  of the two motors standing in for them.
  Swings, hits, steps, rain and the like are felt in the hands as well, on the side they come from.
- **Light bar**: `Dynamic` follows the tunic, the place, spells, songs and enemies close by, and pulses when hearts are low. `Hearts` is the hearts alone, green over yellow to red,
  with a slow beat on the last one.
- **Trigger feel**: R2 pulls like a string while the bow or the slingshot is drawn, has a click point while the hook is held, and resists while fishing. L2 has the
  shield's weight. A swing, a block, a hit and a strong rumble give a held trigger a short kick. In every menu both are loose.

All of these are off at first and cost nothing while they are.

### Files (`longshot_options.ini` and `longshot_env.txt`)

Two text files beside `eboot.bin` hold the settings. Most everyday options can be edited directly from the in-game menu above; edit the files over FTP only when you want to change an engine switch.

- **`longshot_options.ini`**: the in-game menu's saved options. The shipped defaults are: **2560×1440** output (`output_res=2560x1440`; 1080p before 4.7.0), **0.90** render scale (`render_scale=90`, 2328×1310 upscaled to 1440p by AMD FSR 4), **Sharpness 30** (`sharpness=30`), **Reactive mask On** (`reactive_mask=1`), **AMD FSR 4** (`dlss=4`), **Frame generation Off** (`frame_generation=0`) and **Unlocked**, the game's own 60 (`frame_rate_cap=0`; both since 4.5.0), **FOV 100**, **DualSense gyro and mic on**, **PS5 button prompts** (`button_prompts=4`), FPS counter off.
- **`longshot_env.txt`**: the engine switches, `NAME=value` per line, `#` for comments. Resolution, render scale, sharpness, frame generation and the frame rate cap are not in it: they are the in-game
  menu's, live. The shipped file turns on the native 60 (`RX_VK_TURBO=1`), FSR 3.1 without its jitter (`RX_VK_FSR_JITTER=0`) and the quiet log (`HOS_KLOG=0`), holds the tested performance and texture values,
  and lists the opt-ins and an off switch for every newer part with a `#` in front. A line in the file wins over a built-in value (`NAME=0` turns one off).

**Going back to a locked 30 with frame generation,** the way it was before 4.5.0: set **Frame generation** `2x` and **Game frame rate cap** `30 fps locked` in the menu. To have the renderer as it was
then too, put a `#` in front of `RX_VK_TURBO=1` in `longshot_env.txt`. The premade profiles from before the in-game menu are in [OUTDATED_PREMADE_PROFILES](OUTDATED_PREMADE_PROFILES/), for
reference only.

**Lines you may change in `longshot_env.txt`:**

| Line | Meaning |
|---|---|
| `HOS_KLOG=0` | Quiet log, worth 1–2%. Set it to 1 when you want a log to send with a problem (read via the kernel logger) |
| `RX_VK_TURBO=1` | The native 60. A `#` in front: the renderer as it was before 4.5.0, for a locked 30 |
| `HOS_MENU_60=1` | The pause menu, map, quick menus and Load/Save/Autosave pickers at the game's own 60 (`0`: at 30 like the rest) |
| `RX_VK_MBLUR=0` | Motion blur on the 3D, 0–100. Off since 4.5.0: at 60 it is only GPU time. 15 is a light touch for a raw 30 |
| `HOS_HANDHELD_LOD=1`, `HOS_HANDHELD_FOLIAGE=1`, `HOS_HANDHELD_FOG=1` | The game's handheld LOD start distance, foliage and volume fog resolution, used docked too for GPU and memory room (`0`: the docked ones) |
| `HOS_SPRINT=0`, `HOS_SPRINT_TOGGLE=0` | Not in the file: add one to turn Sprint (L3) off, or to sprint only while L3 is held |
| `RX_VK_FG_FADEFIT=1` | Frame generation makes fades (area transitions, skipped cutscenes) as one model of the whole picture: no fragments, no stepping at 30. Keep it at 1 |
| `RX_VK_FSR_JITTER=0` | FSR 3.1 without its sub-pixel jitter (3.3.0): no effect layers dropping out for a frame. Remove it for the jitter |
| `#RX_VK_FSR4_JITTER=0` | Remove the `#` for FSR 4 without the camera's jitter: softer, but no effect layer can flicker with it |
| `#RX_VK_QSSR=0` | Remove the `#` to take Sony QSSR (experimental) out of the Upscaler row. Nothing of it is loaded then |
| `#RX_VK_REACTIVE_DETAIL=30` | How strongly thin streaks (rain, sparks) are kept crisp under FSR (3.3.0; 30 built in, `0` off). Lower it if thin effects flicker |
| `#HOS_PS5_SAVE_PER_USER=1` | Remove the `#` for separate saves per PS5 user, all guests sharing one (3.3.0). Without it every user shares one save, as before |
| `#RX_VK_MINIMAL_LOADSCREEN=1` | Remove the `#` for the minimal start-up screen: black with the game's emblem loading icon in the corner (3.3.0) |

The rest of the file is marked "tested values, don't change": the memory settings (the texture reserve, whose 2048 crashes
a base PS5, and the texture budget) and the performance settings this port's numbers were measured with.

---

## Custom implementations

What was built for this port, for the base PS5, as it is now. Each part has an off switch. All of them, with their switches, numbers and origins, are in **[NOTES.md](NOTES.md#custom-implementations)**.

**Memory: 12 GB for the game, the driver and every texture**
- **A memory guard.** It holds 128 MB back, makes new textures smaller while room is short, and closes the title cleanly before the console itself runs out. A memory problem never takes the whole console down.
- **A swap file for cold memory.** What the game has not touched for minutes goes to `cache/longshot_swap.bin` while memory is short, and comes back when it is read.
- **Textures that follow the free memory** (reworked in 4.7.0). Up to 1536 texels, single ones up to 2048. They shrink late, and what is on the screen gets its full size back first.
- **Nothing that grows for good.** Pipelines and shadow maps of areas left behind are let go, and the game's finished locks and events are used again (4.7.0).

**GPU: RADV on Oberon**
- **AMD FSR 4 without the hardware it is made for.** AMD's small INT8 network (4.1.2 Lite) as plain compute shaders, the same picture bit for bit. See [`third_party/fsr4_lite`](third_party/fsr4_lite/NOTICE.md).
- **Sony's QSSR on a base PS5** (4.7.0, experimental), from your own library file. Its work for the GPU is put into the Vulkan driver's own commands in the middle of each frame.
- **A render scale that moves by itself,** with FSR 3.1's history kept through its steps (4.7.0).
- **Mesh shaders as compute.** The base console has none, and the native path hangs its GPU on the first 3D frame.
- **Textures encoded anew on the GPU.** The console can't read the game's ASTC; with memory to spare they become BC7.
- **HDR10** through the console's own video calls, with SDR at once if it refuses.
- **Frame generation on the async compute queue,** by FSR 3.1 or your own Lossless Scaling, cheaper at 120 since 4.7.0.
- **A GPU-hang watchdog.** Three seconds without a finished frame end the title, not the console.

**CPU: the replay and the game's threads**
- **The native 60.** The game and the renderer work on two frames at once, each on cores of its own, in the order the console itself does it.
- **Native floats** for the game's code, its 4,157 hottest functions at -O2, and the renderer built with a profile recorded on the console and ThinLTO.
- **Threads of their own** for GPU submits, for handing frames to the screen and for decoding the movies.

**Picture, sound and DualSense**
- **HD rumble, light bar and triggers.** The vibration is played as sound through the console's vibration port. 4.7.0: the tones, the motors' stand-in and the triggers' kicks are those of [RenHDrum](https://github.com/trzz1214/RenHDrum) v0.8.1, and what the hero does is felt as in [Pulse of Time](https://github.com/Balemuni/pulse-of-time).
- **The controller's speaker,** a port of [@chulinx](https://github.com/chulinx)'s [branch](https://github.com/chulinx/longshot-oberon/tree/feat/ps5-dualsense-speaker).
- **Gyro aiming and the microphone for the flute,** ported from [@morpheus302](https://github.com/morpheus302)'s [PS5_Grapnel](https://github.com/morpheus302/PS5_Grapnel), the microphone with [@mihawk-99](https://github.com/mihawk-99)'s method. Your voice never leaves the console.
- **Native 5.1 surround,** by [@mtp-24](https://github.com/mtp-24).

**The builder**
- **Self-contained.** `build.sh` and `build.cmd` bring the compiler, Python and every library, and make the same `eboot.bin` from the same zip and game file.
- **Hard to stop** (4.7.0). A step that crashes is started again, and a damaged translation is made again instead of failing for good.

---

## My own manual fixes and tests

Everything here was found and confirmed by me playing on a base PS5 with a kernel log (klog) running: more than 150 logged runs.
Each change was TESTED AND FIXED on its own, with a backup and an off switch, and the logs are the evidence.
These are the latest. The whole list, from the first black screen on, is in **[NOTES.md](NOTES.md#my-own-manual-fixes-and-tests)**.

| Problem | What was seen | Cause | Fix |
|---|---|---|---|
| Triggers heavy in menus (4.7.0) | The shield's and the slingshot's resistance stayed in the game's menus and in the settings menu | The game's pause flag does not cover them | Both triggers free while a menu is up (`HAP4`) |
| 4K below 60 (4.7.0) | 51 fps with the render scale at its floor | FSR 4 alone takes most of a frame at 4K | FSR 3.1 draws there (`UHD1`) |
| Hitches as the render scale moves (4.7.0) | Its 22 images, some 250 MB at 4K, made again at every step | They followed the picture's size | Kept while the picture fits them (`DRS4`, after Longshot #3096) |
| Memory going with every hour of play (4.7.0) | About 4 MB a minute, and a 5 ms hold now and then | The game's finished locks and events kept their places | Used again after 30 s (`OBJT1`, found by Longshot #2907) |
| 30 to 50 fps while the microphone hears a loud note (4.7.0, #84) | Stutter at the flute; cause found by [@chulinx](https://github.com/chulinx) | The game's own filters over the sound filled a core | Worked out eight taps at a time (`MIC1`) |
| Walls and floors white, black or missing (4.6.0, #68, #71) | Dungeon walls gone, with 4.5.0's leaner shaders on | The leaner shaders' check for the game's pointers was four gigabytes short, and what lay beyond was read as zeros | The second window of addresses added (`TW1`). Ruled out: the copies the console's order binds (a watch for exactly that never saw one) |
| Short stalls in busy places (while testing 4.6.0) | 57 to 58 fps where 60 held before, up to 8 ms at a time | The memory guard's thread went before the game's at every look, a game thread moved to the recorder's core, and the recorder waited for it: 226 times in 9 minutes | The guard on cores of its own, ahead only while memory is short (`ROOM2`) |
| Single flashing frames, judder, crashes (4.6.0) | A frame of the wrong picture or without the HUD now and then, the picture shaking, a crash after minutes | The driver read the two numbers its count of the GPU's progress comes from in the wrong order. A thread paused between them broke the count for the rest of the run, and memory was used again while the GPU still read it | The numbers read in the right order (`SEQ1`) |
| The title closing on an area change (4.6.0, #73) | Closed at 60 MB free while an area loaded | The free memory was up to a quarter of a second old, and the guard gave up at the same look at which its reserve would have saved it | What is taken counts at once, and the reserve goes first (`ROOM1`, `GUARD2`) |

---

## Build from source

The [release zip](#build-the-title) is this repository plus `deps/`. The build steps for every system are also in
[HOW_TO_BUILD.md](HOW_TO_BUILD.md). To build from a clone instead:

```bash
git clone https://github.com/rimidalv333/longshot-oberon.git
cd longshot-oberon
# take deps/ from the release zip of the same version (it holds the Linux and the Windows tools):
unzip -q ../longshot-oberon-4.7.0.zip 'longshot_oberon/deps/*' -d /tmp/lo && mv /tmp/lo/longshot_oberon/deps .
bash build.sh /path/to/game.nup    # or, on Windows, build.cmd
```

What `build.sh` runs, step by step, if you want to do it by hand (from the repository root, with
`deps/llvm/bin` and `deps/python/bin` first in `PATH`):

```bash
ulimit -s unlimited
export PS5_CLANG=$PWD/deps/llvm/bin/clang LLVM_CONFIG=$PWD/deps/llvm/bin/llvm-config \
       PS5_PAYLOAD_SDK=$PWD/deps/ps5-payload-sdk PS5_VULKAN=$PWD/deps/PS5_Vulkan \
       PS5_DEPS=$PWD/deps
# 1. the game's program out of the .nup, lifted to C with Longshot's hot list
python3 -I recomp/nup.py game.nup --only exefs --extract work/game
export RX_FP_NATIVE=2 GAME_LIFT_FAST=1
GAME_WORK=$PWD/work/lift A64_HOT_FUNCS=$PWD/ps5/profiles/hot_funcs_longshot_v4.txt A64_HOT_CHUNK=1 \
  python3 -I -X utf8 recomp/lift.py --standalone --write --exefs work/game/exefs --work work/lift
python3 -I recomp/split_hot.py work/lift/sa/gen 16
python3 -s -E recomp/game_patches.py work/lift/sa/gen
# 2. the shader list and the button prompts, from the game's files
python3 -I recomp/nup.py game.nup --only romfs --extract work/rx \
  --romfs-parts "Shader/,Layout2Shader/,Lib/,Movie/Ndve/,Effect/,Pack/ZsDic.pack.zs,System/Resource/,UI/Layout2Archive/,Font2/"
python3 -I recomp/shader_census.py work/rx/romfs --out longshot_shaders.bin
python3 -I recomp/prompt_assets.py --romfs work/rx/romfs --out prompts
python3 -I -X utf8 recomp/loading_icon.py --romfs work/rx/romfs --out loading_icon.bin   # the opt-in start-up screen's icon
# 3. compile and link: native floats for the game's code, the console profile and ThinLTO
PS5_PGO=$PWD/ps5/profiles/vk.profdata PS5_VK_PGO=$PWD/ps5/profiles/vk_render.profdata PS5_VK_LTO=thin \
  python3 -I ps5/build.py --jobs 4
```

Then copy `longshot_shaders.bin`, `prompts/`, `loading_icon.bin` and the contents of `title/` into `dist/PPSA93339/`.

**Where things are**

| Path | What |
|---|---|
| `host/` | The runtime that stands in for the Switch's OS and SDK; `host/ps5/` is the PS5 layer (memory guard, swap file, romfs from the `.nup`) |
| `gpu/vk/` | The Vulkan renderer and Eden's shader recompiler |
| `recomp/`, `third_party/a64-kit/` | The lifter, the patches applied to the lifted game, the `.nup` reader, the shader list and prompt tools |
| `ps5/` | The PS5 build (`build.py`), link (`tools/link.sh`; `tools/link.py` on Windows), the Windows builder's steps (`win_build.py`), title metadata and icon (`sce_sys/`), the console profile and hot list (`profiles/`) |
| `build.sh`, `build.cmd` | The builders, Linux/WSL and Windows, from the same release folder |
| `title/` | The settings and mods that ship in the title folder |

**Rules for changes**
- Don't change the *stamped* files (`gpu/vk/vk_shader.cpp`, `vk_bank.cpp`, `vk_state.h`, `gpu/vk/eden/`, `sirit/`,
  `compat/`) unless you mean to. Any change to them makes every console translate all its shaders again. (THIS CAN TAKE 1.5H AGAIN)
  The build prints the stamp.
- A new source file in `host/`, `host/ps5/` or `gpu/vk/` goes into that folder's `sources.txt` too (`python3 recomp/source_files.py --write` does it).
- Nothing that raises memory use goes in without a guard that backs off under the texture reserve.

---

## Credits

**This port** by [vladimir (rimidalv333)](https://github.com/rimidalv333) - developed with the help of Claude (Anthropic) & Neon (Gemini).

**Upstream and the projects ported from**

| Project | By | What was taken and how it was used |
|---|---|---|
| [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot) | MagicBeanDev and contributors | The base: renderer, runtime and lifter, merged at v3.0.0-rc.4 (`53f96d78`). Ported by hand since, through rc.6–rc.8, v3.0.0, v3.1, v3.2.0 and the nightlies up to nightly-805: #341, #391, #446, #472, #637, #903, #910, #923, #924, #936, #943, #952, #977, #1031, #1091, #1150, #1158, #1162, #1167, #1188, #1209, #1220, #1222, #1235, #1241–#1244, #1248, #1250, #1251, #1255, #1256, #1346, #1402, #1418, #1422, #1462, #1478, #1484, #1553, #1555, #1564, #1594, #1603, #1617, #1632, #1635, #1662, #1663, #1683, #1763, #1781, #1814, #1828, #1844, #1866, #1870, #2015, #2194, #2258, #2343, #2366; in 2.0: the exact ASTC decoder (#2314), the heap retry handing a full model heap's build to its parent (#2452), the static shadow map at reduced size (#1367, 75% on the PS5), command recordings handed over instead of copied (#1780), replay progress from the last timeline read (#1994), the background-bank throttle (#1642, included, off by default), and BC1 for finer opaque ASTC after #521's approach; in 3.2.0, from v4.1.0 / nightly-1356: #2558, #2810, #3001, #3048, #3259, #3328, #3435, #3438, #3474, #3493, #3494; in 3.3.0: #2899, #2952; in 4.0.0, from the nightlies up to 1648: #2895, #3374, #3490, #3664 (own version), #3903, #4025. Also its hot-function list, its button-prompt generator, and its Steam Deck findings (late readbacks, #238) |
| [Hookshot](https://git.notrexed.dev/Hookshot/Hookshot) | NotRexed and contributors | Longshot's own upstream; the a64-kit lifter and runtime (TOTKPort). The OptimizeChangeBank heap retry (`55d68e8cd6`, `65c1998222`) |
| [PS5_Hookshot](https://github.com/mihawk-99/PS5_Hookshot) | Mihawk-99 | The starting point: the first PS5 Hookshot release (`ps5-v0.1.0-beta.2`) and its PS5 build and link |
| [PS5_Longshot](https://github.com/heydemoura/PS5_Longshot) | heydemoura and contributors; mutex index idea by iaminto (ProsperoHookshot) | Mutex index lookup (PR #75, `HOS_MUTEX_IX` in `host/nn_os_sync.c`, after iaminto's ProsperoHookshot `3ed454af`) |
| [PS5_Grapnel](https://github.com/morpheus302/PS5_Grapnel/tree/v0.2.1) | [@morpheus302](https://github.com/morpheus302); mic `sceAudioIn` method by [@mihawk-99](https://github.com/mihawk-99) (`PS5_RetroArch`) | DualSense gyro motion controls (`hos_sdl_pad_has_sensor`, `hos_sdl_pad_sensor_enable`, `hos_sdl_pad_sensor` via `scePadSetMotionSensorState`, `host/posix/hos_sdl_ps5.c`) and DualSense microphone (`hos_sdl_mic_*` via `sceAudioIn`, `host/posix/ps5_mic.h`) |
| macOS builder | [@yimengfan](https://github.com/yimengfan) | `build.sh` on Apple Silicon macOS: Homebrew LLVM/LLD, BSD tools, per-platform helper rebuilds (#28) |
| Start-up loading | [@feliperugai](https://github.com/feliperugai) | Positioned reads of the pipeline notes and a moving bar on starts with the shaders ready (#26) |
| Reports and suggestions for 3.3.0 | [@valerian-constantin](https://github.com/valerian-constantin), [@bluegaterune](https://github.com/bluegaterune), [@Master-Leee](https://github.com/Master-Leee), [@novais1st](https://github.com/novais1st) | The touchpad prompts, the Basic Controls page, the CJK menu fonts and separate saves per user; see [CONTRIBUTORS.md](CONTRIBUTORS.md) |
| Reports and suggestions for 4.6.0 | [@jacks2k](https://github.com/jacks2k), [@ATLASHUB05](https://github.com/ATLASHUB05), [@RocketMandrake](https://github.com/RocketMandrake), [@cualquiercosa327](https://github.com/cualquiercosa327), [@Master-Leee](https://github.com/Master-Leee) | The flat-walls report (#68), the area-change memory guard diagnosis (#73), and the DualSense speaker, HD rumble, light bar and trigger requests (#21, #55); see [CONTRIBUTORS.md](CONTRIBUTORS.md) |
| [dpatzos' fork](https://github.com/dpatzos/longshot-oberon) | [@dpatzos](https://github.com/dpatzos) | The idea of a larger memo for the blocks a frame binds as copies (`gpu/vk/vk_memory.cpp`) |
| HDR10 on the PS5 | [KrisEnigma](https://github.com/KrisEnigma), punktfunk | The HDR10 pixel format's code and the title attribute (PS5_Mesa, branch `hdr10`); how the display's answer is read (`client-ps5`) |
| VRR on the PS5 | [punktfunk](https://github.com/punktfunk/client-ps5), [BlackBearRevived](https://github.com/BlackBearRevived/ProsperoLight), bizkut | The console's two calls and the wait between refreshes (`client-ps5`, MIT or Apache-2.0), the flip at the next line (`ProsperoLight`, GPL-3.0), and that an idle variable link runs at 48 Hz ([PS5_Mesa #5](https://github.com/mihawk-99/PS5_Mesa/pull/5), MIT) |
| FSR 4 Lite outside Windows | [bbport](https://github.com/deadinside28/bloodborne_pc) (deadinside28), [FSR-4.1.1-linux](https://github.com/johnpanos/FSR-4.1.1-linux) (johnpanos), [beamng-fsr4-linux](https://github.com/Mob1K7105/beamng-fsr4-linux) (Mob1K7105), [ps5-vicefx](https://github.com/windystrife/ps5-vicefx) (windystrife) | The capture and translation of AMD's programs, and the code that runs them, which `gpu/vk/vk_fsr4_lite.cpp` is after; the last one showed that FSR 4 Lite works on a base PS5 |
| Controller speaker (PS5) | [@chulinx](https://github.com/chulinx) | The port of upstream's controller-speaker mod to the console's pad port (`248b3f6`) |
| The microphone's slowdown (PS5) | [@chulinx](https://github.com/chulinx) | #84: found that the game's microphone filters fill a core while a loud note lasts, and the fix ours is based on (`MIC1`) |
| [RenHDrum](https://github.com/trzz1214/RenHDrum) | Three-Dola | MIT. HD Rumble by RenHDrum: the tones, the motors' stand-in and the triggers' short kicks (v0.8.1, ported to C) |
| [Pulse of Time](https://github.com/Balemuni/pulse-of-time) | Balemuni | GPL-3.0. Where the hero's action is read, and what is felt of it: the effects in the hands, the triggers, the light bar |
| [KytyPS5](https://github.com/KytyPS5/KytyPS5) | pull request 843 | The type of the console's vibration port |
| 5.1 surround audio (PS5) | [@mtp-24](https://github.com/mtp-24) | Native 5.1 surround sound on PS5 (`sceAudioOut` 8-channel port with stereo fold-down fallback) |
| [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan) | Mihawk-99, BlackBearReloaded | The Vulkan bring-up on the PS5: the RADV link recipe, the clang wrapper, the title converter, `libc.prx` |
| [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa) | Mihawk-99, on Mesa | RADV, Mesa's Vulkan driver, built for the console (`0f86253`) |
| [PS5_Mariachii](https://github.com/mihawk-99/PS5_Mariachii) | Mihawk-99 | The idea of AVX2 `memcmp`/`bcmp` across the whole title (`platform/ps5/fast_mem.cpp`); ours (`FM1`, `host/ps5/fast_mem.c`) was written anew after it |
| [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) | John Törnblom; fork by Aleksei Kulaev | The platform layer the title is compiled and linked with; the form of a signed library (`make_fself.py`), for the title's copy of QSSR's |
| [ProjectReLink](https://github.com/pixl27/ProjectReLink) | pixl27 | Water-volume draws (`3af2a28`), pipelines by program (`e894874`), sync table (`b63c02a`), memory freed off the render thread (`4decf67`), retired pools (`d2c3497`), shared fallback buffers (`da8b11b`), native floating point in the lifter (`0a05c24`), upscaler sharpening before the HUD (0.7.9.3), the neighbouring-area rule (0.7.9.4), the parallel-snapshot idea (#102); 0.7.9.5 as the reference for the Longshot 4.1 ports in 3.2.0 |
| [HeyListen](https://github.com/Sacrappy/HeyListen) | Sacrappy | Texel copies without the virtual core (0.4.1), the exposure-meter fix (`33873659`, from Hookshot `53eb0441` by pixl27), kept descriptor pools (`6ed31109`) |
| [Rekarina](https://git.rekarina.dev/rekarina/rekarina) | Rekarina | Ideas only: reading the light-injection uniforms in place, early light results |
| [totk-pc-recomp](https://github.com/valentderah/totk-pc-recomp) | valentderah | Through Hookshot: the virtual cores' design and the host zstd decoder |

**Lossless frame generation**

| Project | By | What was taken and how it was used |
|---|---|---|
| [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) | THS | The frame generation and its shaders, read at run time from the player's own `Lossless.dll`. Nothing of it is included |
| [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) | PancakeTAS | Worked out which of Lossless Scaling's shaders reads and writes what: the knowledge `gpu/vk/vk_lossless.cpp` is based on. The code was written anew |
| Eden emulator, [PS5SX2](https://github.com/Swordpdf/PS5SX2) | Eden and PS5SX2 contributors | The ports through which that knowledge came here |

**Sony QSSR (experimental)**

| Project | By | What was taken and how it was used |
|---|---|---|
| QSSR (`libScePsmlMfsr2b.prx`) | Sony Interactive Entertainment | The upscaler, read at run time from the player's own file. Nothing of it is included |
| [qssr-bridge](https://github.com/mtp-24/qssr-bridge) | [@mtp-24](https://github.com/mtp-24) | GPL-3.0. Showed that the library runs on a base PS5, and what its functions take: the knowledge `host/ps5/qssr.c` is based on. The code was written anew |
| [VI.QSSR](https://github.com/Clippy95/VI.QSSR) | [@Clippy95](https://github.com/Clippy95) | GPL-3.0. The same from another game, and the build of the library that ours was tried with |

**Libraries and tools**

| What | License | Used for |
|---|---|---|
| Eden / suyu / yuzu shader recompiler, sirit | GPL-2.0+/GPL-3.0+ | Translating the game's shaders to SPIR-V |
| suyu's AArch64 → C translator | GPL | The lifter's instruction translation |
| AMD FidelityFX SDK (FSR 3.1), FSR API headers | MIT | The upscaler and anti-aliasing |
| AMD FSR 4.1.2 Lite (FSR SDK 2.4.0), made over | MIT | The FSR 4 choice of the Upscaler row (`third_party/fsr4_lite/NOTICE.md`) |
| dxil-spirv | MIT | Translated FSR 4 Lite's programs to SPIR-V |
| Dear ImGui | MIT | The in-game menu, FPS counter, start screen |
| Libertinus fonts | OFL 1.1 | The overlays' fallback font |
| Noto Sans CJK (JP, SC, TC, KR) | OFL 1.1 | The settings menu in Japanese, Chinese and Korean (`title/fonts/`) |
| Kenney Input Prompts | CC0 | The PS5, Xbox, Steam Deck and keyboard button prompts |
| libopus 1.5.2 | BSD-3-Clause | The game's Opus audio |
| zstd 1.5.7, zbic (Atmosphere-NX's ZBIC zstd) | BSD / GPLv2 | Game data and module decompression |
| FFmpeg, dav1d | LGPL-2.1+ / BSD-2-Clause | The game's AV1 movies |
| Vulkan-Headers, SPIRV-Headers, VulkanMemoryAllocator | Apache-2.0 / MIT | Building the renderer |
| Intel XeSS headers, libretro CRT shaders | MIT / per file | Carried from Longshot (not used on PS5) |
| LLVM/Clang 18.1.8 (Linux and Windows releases) | Apache-2.0 WITH LLVM-exception | The bundled compiler and linker |
| llvm-mingw, zlib 1.3.1 | Apache-2.0 WITH LLVM-exception / zlib | Building `a64emit.dll`, `zbic.dll` and `ps5-native-tool.exe` for the Windows builder |
| CPython 3.12 for Linux and Windows (python-build-standalone), capstone, unicorn, numpy, lz4, zstandard, fontTools, Pillow, astc-encoder-py, texture2ddecoder | Various (in `deps/python`) | The build's tools |

Every vendored component's provenance and license text is beside it: `third_party/*/PROVENANCE.md`,
`gpu/PROVENANCE.md`, `host/PROVENANCE.md`, and `deps/SOURCES.txt` in the release.

**Banner:** Oberon die photography by Fritzchens Fritz
([Tom's Hardware](https://www.tomshardware.com/news/amd-oberon-playstation-5-soc-die-says-cheese-to-the-camera)), beside a
blueprint drawing of the longshot.

This project contains no game code or data and is not affiliated with the game's publisher or with Sony. Build only from a game you own.

---

## License

Longshot Oberon is free software, licensed under the **GNU General Public License v3.0**, as Longshot and Hookshot are.
See [`LICENSE`](LICENSE). You may copy, change and share it under the GPL's terms. Anything you distribute that is built
from it must carry its source under the same license. Third-party components keep their own licenses, listed in
[Credits](#credits) and beside each component.

### Distribution and repacking

This is a port. It ships no game data, and the only lawful way to use it is the way it is meant to be used: you build it
yourself, from a copy of the game you own and dumped yourself, and run it on your own console. Building from your own dump
is encouraged - that is what the one-command build is for.

Distributing this project **already built** - as a PKG, an FPKG, or an archive of the whole project with the game included
distributes that copyrighted game to people who do not own it. That is piracy. It is not endorsed or supported by this
project's author, whatever form it takes.
