# Technical notes

The project was called lm3recomp first. The folder on the PS5 (`/data/lm3recomp`), the content id and names in the code keep that name, so that saves and prepared shaders stay valid.

## Why not the kit of the other projects

ps5-kit's translator and renderer are made for the games of Wild2Recomp and Squid2Recomp: a newer graphics API and newer shaders. LM3 is an older game: NVN, Maxwell shaders, nnSdk 7.3.2. So:

| Part | From |
|---|---|
| ARM64 to C, SDK functions, NVN on Vulkan, Maxwell shaders | Affogato, at the commit Hotel Luigi names |
| This game's addresses and fixes | Hotel Luigi, `games/lm3` |
| PS5 headers, libraries, Vulkan driver, linker script | ps5-kit |
| Logs, trace, shader fallback, the button layout | `src/runtime` |
| Memory, threads, fibers, screen, controllers, sound, start and end on the console | `src/platform` |

Neither source is changed in place: `scripts/affogato_patch.py` patches copies in the work folder, and stops when a text it looks for is not there exactly once.

## What is in src/runtime

- `log.c`: `/data/lm3recomp/log.txt` and `shader_miss.log`, each with the session before as `.prev`. No game thread writes to a file.
- `shader_fallback.c`: Affogato ends the program (exit code 7) at the first draw whose shader it cannot translate. Now an opaque draw gets a plain grey stage, a blended one (light cones, Gooigi) is left out, and `shader_miss.log` has the hash, the floor and the instruction that was not known. It does not help against a shader that hangs the GPU. Not seen on a screen yet.
- `trace.c`: a recompiled game makes no system calls, it calls SDK functions, so those are traced. Each thread keeps its last 48 calls. They are written when the floor changes and when the game has not read the pad for 10 seconds; after a change of floor, calls are logged live for 10 seconds.
- `floor_watch.c`: reads the floor from the game, in place of Hotel Luigi's `presence.c`, and logs the main thread's call stack when it changes.
- `pad_map.c`: the DualSense's buttons and the two-player split. `src/platform/pad_ps5.c` calls it.

## What is in src/platform

It stands where Affogato has Linux, Windows and SDL. **None of it has run on a PS5.** What the tests cover on a Mac is said below.

- `memory.c`: direct memory for the game's image, heap and stacks. An anonymous `mmap` and libkernel's thread stacks come out of the 720 MB of flexible memory that also holds the loaded program, so neither is used. Stacks get memory as they are used (the game's main thread asks for 1 GB). The renderer's question "which pages were written" is answered with write faults, as Affogato does on macOS. Tested with a kernel played by `mmap`, on 16 KB pages.
- `fiber.c`: the x86-64 stack switch. Tested through Rosetta.
- `win32.c`: the Win32 names for the two above, and modules: everything is linked in, so `LoadLibrary` knows only the Vulkan driver, Opus and glslang. Not tested.
- `sdl_ps5.c`: the 32 SDL functions the window and Vulkan code use. The surface is a display plane, 3840x2160 at 60 Hz (`LM3_DISPLAY=1920x1080` for another size). Not tested.
- `pad_ps5.c`: controllers, rumble, the split. A second DualSense is player 2 by itself. No gyro: ps5-kit's pad code does not read it. Tested with made-up controllers.
- `audio_ps5.c`: the game's sound on the one 48 kHz stereo output. No surround. Tested.
- `main_ps5.c`: folders and start. The program's folder is `/app0` (`main.elf`, `sdk.elf`, `main.npdm`, `romfs/`); all it writes goes to `/data/lm3recomp`.

The game's image keeps its address, 0x7100000000 (452 GB). The graphics driver uses 256 to 512 GB too, but fills it from the bottom and does not reserve it, so the two should not meet. If they do, the log says `cannot map guest image`.

Things to look at first when it runs: the heap is backed and zeroed at once (`VirtualAlloc` in `win32.c`), which takes time and direct memory; and a system call that writes into a part of a stack never touched before fails instead of faulting (`ReadFile` is covered, others are not).

Offline answers for `nn::account`, `nn::nifm`, `nn::friends` and `nn::ssl` are Affogato's own (`nnfs.c`, `nnnet.c`, `nnnet_c4a.inc`): one local user, no network, no friends. They are not repeated here.

## Shaders past the lobby

Hotel Luigi's own docs say that the floors past the lobby are not tested, not that their shaders fail. So which shaders are missing is not known: `shader_miss.log` is there to find out.

## Shader compiler

The renderer turns the game's shaders into GLSL while the game runs, and glslang 16.6.0 (Affogato's version) turns that into SPIR-V for the driver. `build.sh` compiles glslang for the PS5 from its own source and links it in: 43 files, 9 MB loaded, without HLSL and without SPIRV-Tools' optimizer. `LoadLibrary("ag_glslang.dll")` in `win32.c` answers with the linked-in functions.

Every stage is compiled the first time the game draws with it, so expect stutter in each new place. Results are kept in `/data/lm3recomp/cache/vk`, which makes the next start faster. Affogato can also prepare shaders ahead, but Hotel Luigi has no list of this game's shaders (`nvn_vk_store.c` is a stand-in).

`tests/test_shader.c` goes the whole way on the Mac, from hand-written Maxwell code to SPIR-V that `spirv-val` accepts, and covers the stand-in stage and eight threads at once. Not tested: the same on a PS5, and whether RADV takes the result.

## Movies

The game has nine movies (the Penthouse, Studio, Seafood and Shiny_GuestRooms archives, `global`, and the one in `Movies/`): VP9 in WebM, 1600x900 or 1280x720, up to 68 s, without a sound track. The game hands each over as one piece of memory. Affogato's player, `nnmovie_mf.c`, needs FFmpeg's `avformat` and `swresample`, which ps5-kit is made without. `src/runtime/webm.c` stands in for the first: a reader of WebM alone, behind the same function names (`src/compat/libavformat`). `src/compat/libswresample` has nothing behind it, so a movie's own sound could not be played. The decoder is ps5-kit's FFmpeg, on four threads.

`tests/test_webm.c` compares every packet with what `ffprobe` reads, decodes all pictures, seeks, and reads damaged files. The same test was run by hand on the game's movies: seven of them, 5,513 frames, all the same. `AG_MOVIE_LOG=1` logs every call of the player.

## The build (2026-12-26)

`build.sh <dump>` goes from the dump to the app folder. From 1.4.0: 50,840 functions, 75 MB of compiled game code with `-Os`, an `eboot.bin` of 103 MB, loaded as 144 MB of the 720 MB allowed. About four minutes the first time, 1.5 GB of disk with Rust in the work folder.

- Mac, Linux and Windows (WSL) use the same `build.sh`. The headers of Vulkan, SDL, Zstandard and FFmpeg are fetched at fixed versions, so they are the same everywhere. `.github/workflows/build.yml` runs `trial` on Ubuntu 24.04 and in WSL; nobody has made a full build of the game there yet.
- The link is ps5-kit's `pipeline.link`, with only its pad, sound and start-up objects (`scripts/link.py`). The title is PPSA99438 (PPSA99303 until 2026-12-26: another program in the PS5 stores has that one; then PPSA99333 until 2026-12-29: PS5SX3 uses PPSA99331 to PPSA99334 for its disc tiles). Before choosing an ID, check both stores and GitHub code search.
- The game is in the same program as the runtime here, not in a library as Affogato has it, so `game_shim.c`'s forwarding functions are cut out.
- The game's data: the player puts the `.nup` in `/data/lm3recomp`, and the first start unpacks it to `/data/lm3recomp/romfs` (`src/platform/nup.c`), 7.5 GB more, with the progress as notifications. The files in a `.nup` are compressed as single pieces of up to 2 GB, so the game cannot read from the middle of them. A `romfs` folder in the app's folder is used instead when there is one. Tested on the Mac with made-up packages, and with the real one without writing: every SHA-256 was right.
- `build.sh trial` makes every step with Affogato's stand-in modules, which hold nothing of the game. It links and is packed, and cannot be played.
- A `.nup` is not encrypted. `scripts/read_nup.py` reads version 1.4.0 out of it with ps5-kit's table reader and checks each file's SHA-256.
- `work/link/link/longshot.map` has the address of each function, for a crash.

## What is left

1. The start on a PS5, all on 2026-12-26. First: an "XO violation" at once, as Affogato reads its own machine code (`audit_trivial`, `code_prefetch`) and the console's code can be run and not read; both are off, and that works. Second: "Preparing shaders" took 74 minutes on 14 workers (10,097 stages; 1,697 s of worker time in the driver, the rest not measured), then the game showed 248 frames and crashed in our own `floor_watch.c`, which asked for Luigi's floor before a level ran. It now asks under the same conditions as Hotel Luigi's `presence.c`. Third: the title screen is right and holds 30 fps (its limit in graphics.ini), a new game reaches the first cutscene. No sound: Affogato mutes a program that has not its own name (`AG_VOLUME=100` now). The cutscene stops for 1 to 20 s at a time while workers make new shaders, about 0.4 s for each one overall; the likely cause is the three small files written per shader, which `src/runtime/cache_writer.c` now writes in the background. `log.txt` has a "new shaders" line with what each step costs, to prove or refute that. Both are not yet tried. The load before the cutscene (over 20 s) is not looked into. The prepared shaders are kept in `/data/lm3recomp/cache/vk`, and a new eboot.bin does not void them (the driver's cache id is a constant in ps5-kit's library). `printf` went past the log until now (`src/compat/ps5.h`). A crash writes `/data/lm3recomp/crash.txt` (`src/platform/crash.c`); `scripts/where.py` names its addresses. `build.sh again` rebuilds from the code of the last `.nup`.
2. The fourth start (cache writer, sound level) ran 21 minutes at about 30 fps. 74 waits for new shaders took 4.2 s together, the longest 1 s, where one alone took up to 20 s before; the sound output got sound for 1,264 s with no gaps. It ended in a crash at the first movie: `f_7100b763b0`, the game's player, does not check that a movie opened.
3. The fifth start played the first movie to its end (21 s, see "Movies") and went on for over 20 minutes. Cross did not leave the poster of the hotel, as it was the Strobulb in play: it is always B now.
4. The sixth start, with a save from late in the game: the fight with King Boo to its end, then B2 and 15F, 26 minutes, 46,200 frames, no crash, no shader that could not be translated. Saving works. The other floors are not tried.
5. 60 fps, 4K and FSR 3.1 are Affogato's own settings, in `/data/lm3recomp/config/graphics.ini`: `frame_rate`, `resolution_scale`, `upscaler`. Options and the touch pad together should open its settings menu. Not tried on a PS5 yet. Another resolution than 1.0 makes the fragment shaders again; those for 1.0 are kept.
6. The settings menu (PS5 Settings) shows only the rows that do something here (`lm3_row_shown`; Console mode and the resolutions above 4K are out since 2026-12-29) and has a Mods & Cheats tab: `.pchtxt` mods from `work/mods` (`scripts/mods.py`, off until switched on, kept in `config/mods.ini`) and the cheats of `src/runtime/cheats.c` (off at every start). Not tried on a PS5 yet.
7. The shader cache is `cache/vk/shaders.bin` and `shaders.idx` (`src/runtime/cache_writer.c`). Affogato opens each piece as a file, and `plat_path` reads the whole folder when one is missing (26,000 files: about 0.5 s a shader). The old files in `spv/` and `stage/` are still read. Measured on a PS5: 3,423 new shaders in the first 20 s, 0.6 ms a write.
8. While the game runs, every call on the PS5 that makes, writes, renames or deletes a file takes up to 0.96 s; reads are quick (26 December logs). So no thread of the game or of the picture may do it:
   - the menu's settings, and the renderer's lists (`pipes.bin`, `extpipes2.bin`, `vlayouts.bin`): `src/runtime/settings_file.c`. The picture's thread wrote `pipes.bin` after each new pipeline, a stop of 0.4 to 1 s each;
   - the save data: `src/runtime/save_mem.c` keeps it in memory, `save_nnfs.h` connects it. A commit is written whole to `save/save.pending`, then its files get their places. An autosave stopped the game for 4 to 8 s before;
   - the shader cache: during play new pieces go to `new.bin` and `new.idx`, and the next start adds them to `shaders.bin`.
   On a PS5 (5 minutes, 4 commits, 3 floors): no file call over 80 ms, and commits wait in the background (safe after 1.2 to 2.1 s, in place after 5 to 10 s). Three stops of 0.4, 1.7 and 2.3 s are left, The longest, in a fight, was the picture's thread waiting for new shaders to compile (`stagelib_ensure`, `pipe_get`); the others are not looked into. log.txt has `save:`, `slow file:` and `new shaders:` lines.
9. DLC (2026-12-29): Hotel Luigi tells the game that none is installed; `src/runtime/dlc_nnfs.h` answers with what is there. The game asks for the list once at its start, mounts pack 1 as `aoc1` and pack 2 as `aoc2`, and tries `aoc1:/` then `aoc2:/` for a file of a pack. A pack is `dlc/<n>` in the app's folder, else `/data/lm3recomp/dlc/<n>`, unpacked there from a `.nup` that has it (`src/platform/nup.c`). Without one the game starts as before. Tested on the Mac: the three calls, and both unpackers with the real packs (118 files, the same). Not tried on a PS5: log.txt has `dlc` lines.

## The small app for the PS5 stores

`src/store/` has no game code: it shows `store/screen.png` with the steps and a QR code of this repository, and whether the game's data is in `/data/lm3recomp`. It is the one of Wild2Recomp and Squid2Recomp; Wild2Recomp's was tested on a PS5, this one was not yet. `scripts/store_zip.py` packs it (`./build.sh store`), `scripts/store_screen.py` draws the pictures. The zip must never hold a game build. Raise `VERSION` and `contentVersion` (`title/sce_sys/param.json`) together for a release: the stores compare `contentVersion`. A store replaces the whole app folder, so the driver's own shader cache in it is lost with an update; saves and `/data/lm3recomp/cache` stay.
