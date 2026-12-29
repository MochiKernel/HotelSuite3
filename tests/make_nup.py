"""Small .nup files with made-up data, for test_nup.c: good.nup, damaged.nup (one byte changed) and short.nup, each in its own folder."""
import hashlib
import os
import struct
import sys
try:
    from compression import zstd
except ImportError:         # before Python 3.14
    import zstandard as zstd

FILES = {   # path: (data, stored compressed)
    "a.txt": (b"hello", False),
    "Hotel/Maze.data": (bytes(range(256)) * 4096 * 3, True),            # exactly three pieces of 1 MB
    "Hotel/deep/er/noise.bin": (b"".join(hashlib.sha256(b"%d" % i).digest() for i in range(80000)), True),
    "empty": (b"", False),
}
names, dirs, files, kids, data = bytearray(), [], [], [], bytearray()


def name(text):
    at = len(names)
    names.extend(text.encode())
    return at, len(text)


def folder(prefix, own):
    """returns the index of the folder"""
    index = len(dirs)
    dirs.append(None)
    under = {}
    for path in (p for p in FILES if p.startswith(prefix)):
        under.setdefault(path[len(prefix):].split("/")[0], path)
    children = []
    for child, path in under.items():
        if path == prefix + child:
            raw, packed = FILES[path]
            stored = zstd.compress(raw) if packed else raw
            files.append((*name(child), len(raw), len(data), len(stored), hashlib.sha256(raw).digest(), int(packed)))
            data.extend(stored + bytes(-len(stored) % 16))
            children.append(("file", len(files) - 1))
        else:
            children.append(("dir", folder(prefix + child + "/", child)))
    dirs[index] = (*name(own), len(kids), len(children))
    kids.extend(children)
    return index


romfs = folder("", "romfs")
FILES = {"PM_Game/Floor.data": (b"dlc" * 1000, True)}
dlc = folder("", "romfs")
NONE = 0xFFFFFFFF
# the base game has no data here: only the update's may be used
titles = [(0x0100DCA0064A6000, 0, NONE), (0x0100DCA0064A6800, 327680, romfs), (0x0100DCA0064A7001, 0, dlc)]
strings = 0x30 + 0x40 * len(titles) + 24 * len(dirs) + 80 * len(files) + 4 * len(kids)
blobs = (0x80 + strings + len(names) + 15) // 16 * 16
toc = bytearray(b"TOC\x01" + struct.pack("<IQQQQ", len(titles), len(dirs), len(files), strings, len(names))).ljust(0x30, b"\0")
for title, version, data_folder in titles:
    toc += struct.pack("<QIIII", title, romfs, NONE, data_folder, version).ljust(0x40, b"\0")
for d in dirs:
    toc += struct.pack("<IIIIQ", *d, 0)
for at, n, size, offset, stored, digest, codec in files:
    toc += struct.pack("<IIQQQ", at, n, size, blobs + offset if size else 0, stored) + digest + bytes([codec]) + bytes(15)
for kind, index in kids:
    toc += struct.pack("<I", index if kind == "dir" else len(dirs) + index)
body = (bytes(0x80) + toc + names).ljust(blobs, b"\0") + data
good = bytearray(body)
good[:4] = b"NUP\x01"
good[0x40:0x48] = struct.pack("<Q", len(good))
damaged = bytearray(good)
damaged[blobs + files[[f[2] for f in files].index(80000 * 32)][3] + 1000] ^= 1
for kind, content in (("good", good), ("damaged", damaged), ("short", good[:-100])):
    os.makedirs(os.path.join(sys.argv[1], kind))
    with open(os.path.join(sys.argv[1], kind, kind + ".nup"), "wb") as f:
        f.write(content)
    with open(os.path.join(sys.argv[1], kind, "._" + kind + ".nup"), "wb") as f:
        f.write(b"macOS")
# the pack alone, as somebody may have dumped it: the game's update is another title here
alone = bytearray(good)
alone[0x80 + 0x30 + 0x40:0x80 + 0x38 + 0x40] = struct.pack("<Q", 0x0100000000001000)
os.makedirs(os.path.join(sys.argv[1], "dlc"))
with open(os.path.join(sys.argv[1], "dlc", "a.nup"), "wb") as f:
    f.write(alone)
os.makedirs(os.path.join(sys.argv[1], "two"))
for name, content in (("dlc.nup", alone), ("game.nup", good), ("cut.nup", good[:-100])):
    with open(os.path.join(sys.argv[1], "two", name), "wb") as f:
        f.write(content)
