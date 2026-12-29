#!/usr/bin/env python3
"""Your own .pchtxt mods as switches of the settings menu's Mods & Cheats tab.

    mods.py <folder with mods> <exefs/main> <main.switches>

Affogato's translator reads main.switches and writes both instructions, the game's and the mod's. Only words of the game's
code can be switched; a mod that changes anything else, or is for another version, is left out and named."""
import os
import re
import sys


def blocks(path):
    """(build id, the bytes to write by address) of a .pchtxt file's enabled lines"""
    build, shift, enabled, found = "", 0, False, {}
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        for line in f:
            line = re.split(r"//|#", line)[0].strip()
            word = line.split()
            if not word:
                continue
            if word[0].startswith("@nsobid-"):
                build = word[0][8:].lower()
            elif word[0] == "@flag" and word[1:2] == ["offset_shift"]:
                shift = int(word[2], 0)
            elif word[0] == "@enabled":
                enabled = True
            elif word[0] in ("@disabled", "@stop"):
                enabled = False
            elif enabled and re.fullmatch(r"[0-9a-fA-F]{8}", word[0]):
                found[int(word[0], 16) + shift - 0x100] = bytes.fromhex(word[1])      # the shift counts the file's header
    return build, found


def main(folder, nso, out):
    with open(nso, "rb") as f:
        head = f.read(0x100)
    build, code_end = head[0x40:0x60].hex(), int.from_bytes(head[0x18:0x1C], "little")
    names, words, used = [], [], {}
    paths = [os.path.join(d, n) for d, _, files in os.walk(folder) for n in files if n.lower().endswith(".pchtxt")] if folder else []
    for path in sorted(paths):
        rel = os.path.relpath(path, folder)
        name = re.sub(r"\s*v1\.4\.0\s*|[\[\]=;#\t]", "", rel.split(os.sep)[0])
        wanted, found = blocks(path)
        why = ""
        if not found or not wanted or not build.startswith(wanted.rstrip("0")):
            why = "it is not for this version of main"
        elif not name.isascii() or name in names:
            why = "its name is not plain, or there twice"
        elif any(a % 4 or len(b) != 4 or not 0 <= a <= code_end - 4 for a, b in found.items()):
            why = "it changes more than single instructions of the code"
        elif any(int.from_bytes(b, "little") & 0xFE000000 == 0xD6000000 for b in found.values()):
            why = "it writes a jump to a register"
        elif set(found) & set(used):
            why = "it changes the same code as " + used[min(set(found) & set(used))]
        if why:
            print("mod left out: %s: %s" % (rel, why))
            continue
        for a, b in found.items():
            used[a] = name
            words.append((a, len(names), int.from_bytes(b, "little")))
        names.append(name)
        print("mod: %s (%d instructions)" % (name, len(found)))
    text = "".join("s 1\t%s\t%s/mod\t%s/mod :: mod\t%s\n" % (n.lower(), n.lower(), n.lower(), n) for n in names)
    text += "".join("w %x %d %08x\n" % w for w in sorted(words))
    if not text:
        if os.path.exists(out):
            os.remove(out)
        return
    with open(out, "w", encoding="ascii") as f:
        f.write(text)


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
