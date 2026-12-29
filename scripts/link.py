#!/usr/bin/env python3
"""Link everything into the console's program and make the app folder.

    link.py <ps5-kit> <llvm folder> <ps5-native-tool> <title folder> <work folder> <out folder> <objects folder>...

The link itself is ps5-kit's (ref/pipeline.py), with only its pad, sound and start-up code: its translator and renderer are for
another console. The program is made from the game: keep it to yourself."""
import glob
import json
import os
import shutil
import subprocess
import sys

BUDGET_MB = 720     # flexibleMemorySize in title/sce_sys/param.json: the loaded program has to fit in it


def main(kit_root, llvm, native, title, work, out, *folders):
    kit = os.path.join(kit_root, "kit")
    sys.path.insert(0, os.path.join(kit_root, "ref"))
    import pipeline
    with open(os.path.join(kit, "kit.json")) as f:
        info = json.load(f)
    info["objects"] = [n for n in info["objects"] if n == "host_ps5_platform.o" or n.startswith("opus_")]
    info["local_symbols"] = ["fnmatch", "pathconf", "posix_fadvise", "isatty", "strsignal"]       # src/platform/libc_ps5.c's: no module has them
    info["link"]["flags"].append("--no-dependent-libraries")       # Affogato's sources name Windows' libraries
    objects = [o for folder in folders for o in glob.glob(os.path.join(glob.escape(folder), "*.o"))]
    try:
        elf = pipeline.link(kit, info, work, objects, os.path.join(llvm, "ld.lld"), os.path.join(llvm, "llvm-nm"))
    except pipeline.Stop as error:
        sys.exit("STOP: %s" % error)
    headers = subprocess.run([os.path.join(llvm, "llvm-readelf"), "-l", "-W", elf], capture_output=True, text=True, check=True).stdout
    loaded = sum(int(p[5], 16) for p in (line.split() for line in headers.splitlines()) if p and p[0] == "LOAD") / 1048576
    print("the program loads as %.0f MB, the limit is %d MB" % (loaded, BUDGET_MB))
    if loaded >= BUDGET_MB:
        sys.exit("STOP: the program is too large to load")

    with open(os.path.join(title, "sce_sys", "param.json")) as f:
        app = os.path.join(out, json.load(f)["titleId"])
    shutil.copytree(title, app, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".*"))
    shutil.copytree(os.path.join(kit, "title", "sce_module"), os.path.join(app, "sce_module"), dirs_exist_ok=True)
    stubs = [os.path.join(kit, "lib", "stubs", n) for n in ("libSceAgc.so", "libSceAgcDriver.so")]
    unsigned, eboot = os.path.join(work, "eboot.elf"), os.path.join(app, "eboot.bin")
    for command in (["link", "--in", elf, "--out", unsigned, "--stub-dir", os.path.join(kit, "sdk", "target", "lib"),
                     "--stub", stubs[0], "--stub", stubs[1], "--module-sdk", "0x02000009", "--companion-sdk", "0x08050001",
                     "--file-name", "eboot.elf"],
                    ["self", "--sign", "--in", unsigned, "--out", eboot, "--magic", "0x1D3D154F"],
                    ["self", "--inspect", "--file", eboot]):
        done = subprocess.run([native, *command], capture_output=True, text=True)
        if done.returncode:
            sys.exit("STOP: ps5-native-tool %s failed:\n%s" % (" ".join(command[:2]), (done.stdout + done.stderr)[-2000:]))
    os.remove(unsigned)
    os.remove(elf)              # as large as eboot.bin; longshot.map beside it has the addresses of a crash
    print("app: %s (eboot.bin %.0f MB)" % (app, os.path.getsize(eboot) / 1048576))


if __name__ == "__main__":
    if len(sys.argv) < 8:
        sys.exit(__doc__)
    sys.dont_write_bytecode = True
    main(*sys.argv[1:])
