# HotelSuite3

A project to run LM3 on a jailbroken PS5, from your own copy of the game.

> **Status: early, but it plays.** 60 fps in quiet places on a PS5, with stops where new shaders are compiled. Not every floor has been tried. DLC support is new and has not been tried on a PS5 yet. See [NOTES.md](NOTES.md).

## No game files here

This repository holds only code and scripts. It does **not** contain the game, its code, its assets, keys, or an `eboot.bin`. Everything a build makes (`work/`) is derived from the game: keep it to yourself and do not upload it.

This is an unofficial fan project. It is not affiliated with or endorsed by Nintendo or Sony.

## What you need

- A jailbroken PS5 with ShadowMountPlus and an FTP server. Tested on firmware 13.60 only
- Your own copy of the game, version **1.4.0**, dumped on your own console (see below)
- A computer with about 3 GB of free space besides the game: a **Mac with Apple silicon**, or a PC with **Linux or Windows** (experimental, see below)
- About 8 GB of free space on the PS5

The game is built on a computer. The PS5 cannot build this one, and neither can an Intel Mac with macOS.

> **Linux and Windows are experimental, because I do not have a PC to test on.** If it works for you, please [open an issue](https://github.com/MochiKernel/HotelSuite3/issues) and tell me your system, how long the build took and whether the game starts. If it does not work, tell me that too.

### The dump

One of these two, both with the 1.4.0 update in it (build `79e5950f`):

```text
game.nup                one file, not encrypted

<dump>/exefs/           main, sdk, subsdk1, main.npdm   (decrypted)
<dump>/romfs/           239 files, 7.5 GB
```

Encrypted packages (`.nsp`, `.xci`) are not read, and this project takes no keys.

DLC is optional. If your `.nup` has it, both packs are used (118 files, 0.4 GB).

## Build it, step by step

First set up your computer, once. Then go on with [step 5](#build).

### Set up a Mac

**1. Install Apple's command line tools.** Skip this if you have them.

```bash
xcode-select --install
```

**2. Install the other tools.** They come from [Homebrew](https://brew.sh).

```bash
brew install llvm@18 python
```

Go on with step 3 below.

### Set up Windows

**1. Install Ubuntu in Windows.** Open PowerShell as administrator, type this, then restart the PC. Ubuntu opens and asks for a new user name and password.

```powershell
wsl --install -d Ubuntu-24.04
```

From here on, type everything in the **Ubuntu** window, not in PowerShell. Your `C:` drive is `/mnt/c` there, so a file in your Downloads folder is `/mnt/c/Users/<your name>/Downloads/game.nup`.

**2.** Follow the Linux step 2.

### Set up Linux

**2. Install the tools.** This is for Ubuntu 24.04. Other systems need the same things under their own names, with LLVM 18; if it is not in `/usr/lib/llvm-18/bin`, set `LLVM_BIN` to its folder.

```bash
sudo apt update && sudo apt install clang-18 lld-18 llvm-18 g++ zlib1g-dev git curl zstd python3 python3-zstandard
```

### On every computer

**3. Install [Rust](https://rustup.rs)**, which the translator is written in. Press Enter when it asks.

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
```

**4. Get ps5-kit and this project.** ps5-kit is a download of 129 MB from [its release page](https://github.com/Cloudiny/dkb-ps5-recomp/releases/tag/ps5-kit-v1). Afterwards `~/ps5-kit` must hold `kit` and `tools`.

```bash
curl -L -o ~/ps5-kit-v1.tar.zst https://github.com/Cloudiny/dkb-ps5-recomp/releases/download/ps5-kit-v1/ps5-kit-v1.tar.zst
```

```bash
mkdir -p ~/ps5-kit && tar -xf ~/ps5-kit-v1.tar.zst -C ~/ps5-kit
```

```bash
git clone https://github.com/MochiKernel/HotelSuite3.git ~/HotelSuite3
```

### Build

**5. Build.** Use the path of your own `.nup`, or of the folder with `exefs` and `romfs`. On a Mac you can drag it into the Terminal window instead of typing it.

```bash
cd ~/HotelSuite3 && ./build.sh /path/to/game.nup
```

The first build also downloads the sources and compiles the translator. It took about four minutes on a 10-core Mac. If something is missing, the line that starts with `STOP:` says what it is. When it is finished, the last lines say what to copy.

**6. Unpack the game's data on the computer.** Only for a `.nup`; a dump folder has its `romfs` already. It is 7.5 GB, so choose a disk with enough space.

```bash
python3 -I -B scripts/read_nup.py ~/ps5-kit /path/to/game.nup romfs ~/lm3-romfs
```

If your `.nup` has the DLC, unpack that too:

```bash
python3 -I -B scripts/read_nup.py ~/ps5-kit /path/to/game.nup dlc ~/lm3-dlc
```

You can skip this step and copy the `.nup` itself to `/data/lm3recomp/` on the PS5. The first start then unpacks it there, but that is **very slow** and needs 15 GB free.

On Windows, use a folder of your `C:` drive instead of `~/lm3-romfs`, such as `/mnt/c/lm3-romfs`. To see the finished app in Explorer, type `explorer.exe work/out`.

## Put it on the PS5

1. Copy the folder `work/out/PPSA99438` to `/data/homebrew/PPSA99438`.
2. Copy the game's data, the 239 files, to `/data/homebrew/PPSA99438/romfs`. This is needed only once. From a USB drive it is quicker than over FTP.
3. If you have the DLC, copy the folders `1` and `2` to `/data/homebrew/PPSA99438/dlc`. This is also needed only once.
4. Start **HotelSuite3** from the home screen.

**The first start takes long.** It shows "Preparing shaders" and took 74 minutes in an early test. Let it finish. Later starts reuse the result, so do not delete `/data/lm3recomp/cache`.

### Updating

Close the game, get the new version, build again and replace `eboot.bin`, `main.elf` and `sdk.elf` in `/data/homebrew/PPSA99438`. Leave `romfs` and `dlc` where they are.

```bash
cd ~/HotelSuite3 && git pull && ./build.sh again
```

`again` uses the program files kept from your last `.nup`. If you have a dump folder, give its path as in step 5.

Saves, settings, logs and prepared shaders are in `/data/lm3recomp`, outside the game's folder, so an update does not touch them.

### If it does not start

Look at `/data/lm3recomp/log.txt` first. When you open an issue, add that file, your firmware version and what you did. **Never add game files.**

## Buttons

| DualSense | In the game |
|---|---|
| R2 / L2 | Vacuum / blow (ZR / ZL) |
| ○ | Strobulb, open, confirm (A) |
| ✕ | Back (B) |
| □ | Dark-Light Device (X) |
| △ | Suction Shot (Y) |
| R3 | Gooigi |
| L1, R1 | L, R |
| Options | Pause (+) |
| Touch pad | − |

**Two players on one controller:** hold L3 + R3 for a second, and again to go back. The left half is Luigi, the right half is Gooigi. A second DualSense is player 2 by itself.

## Settings

Press **Options and the touch pad together** while the game runs. L1 and R1 change the tab. Only settings that do something on a PS5 are there.

| Tab | Settings |
|---|---|
| Graphics | Frame rate, preset, internal resolution, shadow resolution, upscaling, sharpness, debanding, colour depth, HUD upscaling |
| General | Language, performance overlay, volume, HUD, ScareScraper timer and traps |
| Mods & Cheats | Your own mods, and 999,999 money. Money stays in your save |

For 4K at 60 fps, set the frame rate to 60, the internal resolution to 2.0 and upscaling to FSR 3 Quality. Changing the frame rate or the language needs a restart, and a new resolution prepares its shaders once more.

**Your own mods:** put `.pchtxt` mods for 1.4.0 in `work/mods`, one folder for each, and build. Each becomes a switch in the menu.

### What has been tested

One PS5 on firmware 13.60, in December 2026. These were short tests of a few minutes, not whole playthroughs.

Seen working, from the log:

- A save copied from Ryujinx loads, and the game writes it back.
- Both DLC packs are mounted. I did not check that every DLC item shows up in the game.
- The settings menu opens, and upscaling, sharpness, debanding, HUD upscaling and the internal resolution change while the game runs.
- 60 fps: 60.0 fps on average over 300 frames, walking around, at internal resolution 2.0 with FSR 3 Quality and sharpness 20. The GPU needed about 10 ms a frame; a frame at 60 fps has 16.7 ms.
- GPU time per frame, rough numbers from different moments: about 6 ms at resolution 1.0 without an upscaler, 13 ms at 2.0 with FSR 3, 9 ms at 2.0 with FSR 3 Quality.
- A new internal resolution, upscaler or colour depth makes new shaders. Expect one stall of 10 to 20 seconds at 2 to 10 fps, then it runs again. The shaders are kept for the next start.

Not tried yet: FSR 1, TAA, frame generation, HDR, ambient occlusion, shadow resolution above 1, and internal resolutions other than 1.0 and 2.0. DLSS, FSR 4 and XeSS are for PCs; on a PS5 the FSR 3.1 mode of the same name runs.

### Known problem: colour depth 16

With colour depth 16 (internal resolution 2.0, FSR 3 Quality, 60 fps) the game froze after about three minutes of walking. No frame appeared for more than 20 seconds, and a shader worker waited for another thread that never finished (the log says `NO FRAME PRESENTED` and `stagelib_ensure`). With colour depth 8 and the same other settings it ran for 150 seconds and 4800 frames without a freeze. That test is short, so the cause is not proven.

Until it is looked into, leave colour depth at 8, which is the default. If the game freezes with other settings, please [open an issue](https://github.com/MochiKernel/HotelSuite3/issues) and add `/data/lm3recomp/log.txt` and `/data/lm3recomp/bin/eboot_freeze.txt`.

## Installing from a PS5 store

If you install HotelSuite3 from a PS5 homebrew store, you get a small app without any game code. It shows how to build the game from your own copy. Build it as described above and copy the result to the PS5: it has the same title ID, so it takes the small app's place.

When you install a newer version from the store, the small app comes back. Build again with that version. Your saves stay, but a store replaces the whole app folder, so copy `romfs` and `dlc` again too.

## For developers

| Command | What it does |
|---|---|
| `./build.sh test` | The tests. No game and no kit needed. Most need a Mac, with `brew install zstd ffmpeg` |
| `./build.sh port` | Compiles the runtime for the PS5 and says what is missing. No game needed |
| `./build.sh trial` | Every step up to the app folder, with a stand-in for the game. It cannot be played |
| `./build.sh store` | The small store app, `work/store/PPSA99438.zip`. With `--test` it gets a tile of its own |

`PS5_KIT` and `LM3_WORK` choose other folders for ps5-kit and for everything that is made. How it all works is in [NOTES.md](NOTES.md).

## Trophies

50 of our own, shown as PS5 notifications: see [TROPHY.md](TROPHY.md).

## Credits

- [Hotel Luigi](https://github.com/Zexyen/Hotel-Luigi) and [Affogato](https://github.com/Zexyen/Affogato) by Zexyen (GPL-3.0): the translator, the runtime and everything known about this game
- [ps5-kit](https://github.com/Cloudiny/dkb-ps5-recomp) by Cloudiny (GPL-3.0): the PS5 side, with Mihawk's Vulkan driver and platform code
- [glslang](https://github.com/KhronosGroup/glslang) by Khronos and others (BSD-3-Clause, Apache-2.0 and others): the shader compiler

## License

[GPL-3.0](LICENSE). This covers the code only, not the game. All names belong to their owners.
