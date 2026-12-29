#!/usr/bin/env python3
"""Read a .nup, an unencrypted package of your own dump. Its tables are read by ps5-kit's nup.py; no keys are involved.

    python3 -I -B scripts/read_nup.py <ps5-kit> <file.nup> <exefs|romfs|dlc> <out folder>

Writes the program files or the game's data (7.5 GB) of version 1.4.0, or its DLC (0.4 GB): pack 1 into <out folder>/1,
pack 2 into <out folder>/2, whichever the package has. Each file's SHA-256 is checked. Files that are already
there with the right size are kept, so an interrupted copy can go on. Needs Python 3.14, for its Zstandard, or the
zstandard package (python3-zstandard on Ubuntu)."""
import hashlib
import os
import sys

UPDATE = 0x0100DCA0064A6800     # version 1.4.0's update holds the whole game's files
VERSION = 327680
DLC = 0x0100DCA0064A7000        # + the pack's number
NONE = 0xFFFFFFFF


class Bad(Exception):
    pass


def decompressor():
    try:
        from compression import zstd
        return zstd.ZstdDecompressor()
    except ImportError:
        pass
    try:
        import zstandard
        return zstandard.ZstdDecompressor().decompressobj()
    except ImportError:
        raise Bad("A .nup needs Python 3.14, or the zstandard package (on Ubuntu: sudo apt install python3-zstandard)") from None


class Package:
    def __init__(self, kit_root, path, game=True):
        sys.path.insert(0, os.path.join(kit_root, "kit", "src", "nx2"))
        import nup
        self.nup = nup.Nup(path, strict=True)
        self.title = next((t for t in self.nup.titles if t["id"] == UPDATE and t["version"] == VERSION and
                           NONE not in (t["exefs"], t["romfs"])), None)
        self.dlc = {t["id"] - DLC: t for t in self.nup.titles if 1 <= t["id"] - DLC <= 2 and t["romfs"] != NONE}
        if game and not self.title:
            raise Bad("This .nup has no version 1.4.0 (v%d) of LM3" % VERSION)

    def files(self, part, title=None):
        """(name, record) of each file; record[2] is its size"""
        return list(self.nup.walk((title or self.title)[part]))

    def copy(self, name, record, write):
        _, _, size, at, stored, codec = record
        digest, done, left, f = hashlib.sha256(), 0, stored, self.nup.f
        unpack = None
        if codec == 1:
            unpack = decompressor()
        elif codec:
            raise Bad("%s is stored in a way this reader does not know (%d)" % (name, codec))
        f.seek(at)
        while left:
            data = f.read(min(left, 4 << 20))
            if not data:
                raise Bad("%s: the .nup is cut short" % name)
            left -= len(data)
            if unpack:
                data = unpack.decompress(data)
            digest.update(data)
            done += len(data)
            write(data)
        if done != size or digest.digest() != self.nup.file_details[self.nup.files.index(record)][0]:
            raise Bad("%s is damaged in the .nup" % name)

    def extract_dlc(self, out):
        if not self.dlc:
            raise Bad("This .nup has no DLC of LM3")
        for pack, title in sorted(self.dlc.items()):
            self.extract("romfs", os.path.join(out, str(pack)), title)
            print("DLC pack %d: %s" % (pack, os.path.join(out, str(pack))))

    def extract(self, part, out, title=None):
        out = os.path.realpath(out)
        for name, record in self.files(part, title):
            path = os.path.join(out, *name.split("/"))
            if os.path.commonpath([out, os.path.realpath(path)]) != out:
                raise Bad("unsafe path in the package: %r" % name)
            if os.path.isfile(path) and os.path.getsize(path) == record[2]:
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path + ".part", "wb") as f:
                self.copy(name, record, f.write)
            os.replace(path + ".part", path)


if __name__ == "__main__":
    if len(sys.argv) != 5 or sys.argv[3] not in ("exefs", "romfs", "dlc"):
        sys.exit(__doc__)
    try:
        if sys.argv[3] == "dlc":
            Package(*sys.argv[1:3], game=False).extract_dlc(sys.argv[4])
        else:
            Package(*sys.argv[1:3]).extract(*sys.argv[3:])
    except (Bad, OSError, ValueError) as error:
        sys.exit("STOP: %s" % error)
