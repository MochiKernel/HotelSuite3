"""scripts/mods.py with made-up mods: which become switches, and what is written for Affogato's translator."""
import os
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = "11" * 20
MODS = {
    "[Good one v1.4.0]": "@nsobid-%s\n@flag offset_shift 0x100\n// text\n@enabled\n00000010 1F2003D5 // nop\n// 00000014 1F2003D5\n@stop\n00000018 1F2003D5\n" % BUILD,
    "Other version": "@nsobid-%s\n@flag offset_shift 0x100\n@enabled\n00000020 1F2003D5\n" % ("22" * 20),
    "Data": "@nsobid-%s\n@flag offset_shift 0x100\n@enabled\n00001000 1F2003D5\n" % BUILD,
    "same place": "@nsobid-%s\n@flag offset_shift 0x100\n@enabled\n00000010 00008052\n" % BUILD,
    "Jump": "@nsobid-%s\n@flag offset_shift 0x100\n@enabled\n00000030 C0035FD6\n" % BUILD,
}
with tempfile.TemporaryDirectory() as d:
    nso = bytearray(0x100)
    nso[:4] = b"NSO0"
    nso[0x18:0x1C] = (0x1000).to_bytes(4, "little")
    nso[0x40:0x54] = bytes.fromhex(BUILD)
    with open(d + "/main", "wb") as f:
        f.write(nso)
    for name, text in MODS.items():
        os.makedirs(os.path.join(d, "mods", name, "exefs"))
        with open(os.path.join(d, "mods", name, "exefs", "1.4.0.pchtxt"), "w") as f:
            f.write(text)

    def run(folder):
        return subprocess.run([sys.executable, "-I", "-B", root + "/scripts/mods.py", folder, d + "/main", d + "/out"],
                              check=True, capture_output=True, text=True).stdout
    said = run(d + "/mods")
    with open(d + "/out") as f:
        assert f.read() == "s 1\tgood one\tgood one/mod\tgood one/mod :: mod\tGood one\nw 10 0 d503201f\n"
    assert said.count("mod left out") == 4 and "mod: Good one (1 instructions)" in said, said
    run(d + "/nothing")
    assert not os.path.exists(d + "/out")      # no mods any more: no switches of the last build
print("mods: ok")
