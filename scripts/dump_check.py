#!/usr/bin/env python3
"""Accept only LM3, version 1.4.0: a decrypted folder with exefs/ and romfs/, or a .nup.

    python3 -I -B scripts/dump_check.py <folder>                            checked in place
    python3 -I -B scripts/dump_check.py <file.nup> <ps5-kit> <out folder>   checked, then the program files are written to <out>

The dump is only read. It must be of your own copy: base game and 1.4.0 update merged, programs as plain NSO files. A .nup is
not encrypted. Packages that are (.nsp, .xci) are refused: this project reads no keys. Every address in the runtime is of this one build of the
program, so any other is refused too. The sizes and hashes are Hotel Luigi's (games/lm3/agbuild/mod.rs, GPL-3.0)."""
import hashlib
import os
import sys

EXEFS = {   # name: (size, SHA-256)
    "main": (11830677, "0689854bc8af51316daaa1978a8aceecd45bb2ba19a4c39496739201946c6283"),
    "sdk": (5310646, "754cf4b581d749fbe3d457cf66497b141ef994cf592d247919d64a37dcc30d27"),
    "subsdk1": (3558582, "1778b9934561f24cbdae72314add6236645b906a411787f58f7cc328c7648c55"),
    "main.npdm": (1508, "605570894f4d4d9c0491262d14cf91776cb4c0b1ce01b457aa1131f7b04cf1b9"),
}
BUILD = "79e5950ffa85acf6"
ROMFS = (239, 7551759103)   # files, bytes


class Bad(Exception):
    pass


def check(folder):
    if os.path.isfile(folder):
        raise Bad("This is a file. Give a .nup, or the folder with the decrypted exefs/ and romfs/ of your own dump")
    exefs, romfs = os.path.join(folder, "exefs"), os.path.join(folder, "romfs")
    for path in (exefs, romfs):
        if not os.path.isdir(path):
            raise Bad("There is no %s folder in %s" % (os.path.basename(path), folder))
    for name in EXEFS:
        if not os.path.isfile(os.path.join(exefs, name)):
            raise Bad("exefs/%s is missing" % name)
    check_programs(exefs)
    count = total = 0
    for place, _, names in os.walk(romfs):
        for name in names:
            if not name.startswith("._") and name != ".DS_Store":   # made by macOS on exFAT disks
                count, total = count + 1, total + os.path.getsize(os.path.join(place, name))
    return check_data(count, total)


def check_programs(exefs):
    with open(os.path.join(exefs, "main"), "rb") as f:
        head = f.read(0x60)
    if head[:4] != b"NSO0" or len(head) < 0x60:
        raise Bad("exefs/main is not a decrypted program (NSO)")
    build = head[0x40:0x60].hex()
    if not build.startswith(BUILD):
        raise Bad("This is build %s of the game. Only version 1.4.0, build %s, works: dump it with the update" % (build[:16], BUILD))
    for name, (size, digest) in EXEFS.items():
        path = os.path.join(exefs, name)
        with open(path, "rb") as f:
            data = f.read()
        if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
            raise Bad("exefs/%s is not the one of version 1.4.0, or it is damaged" % name)


def check_data(count, total):
    if (count, total) != ROMFS:
        raise Bad("romfs has %d files with %d bytes, version 1.4.0 has %d with %d" % (count, total, *ROMFS))
    return "LM3, version 1.4.0, build %s" % BUILD


def check_nup(path, kit_root, out):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import read_nup
    try:
        package = read_nup.Package(kit_root, path)
        sizes = [record[2] for _, record in package.files("romfs")]
        line = check_data(len(sizes), sum(sizes))
        package.extract("exefs", os.path.join(out, "exefs"))
    except (read_nup.Bad, ValueError) as error:
        raise Bad(error)
    check_programs(os.path.join(out, "exefs"))
    return line


if __name__ == "__main__":
    if len(sys.argv) not in (2, 4):
        sys.exit(__doc__)
    try:
        print(check(sys.argv[1]) if len(sys.argv) == 2 else check_nup(*sys.argv[1:]))
    except (Bad, OSError) as error:
        sys.exit("STOP: %s" % error)
