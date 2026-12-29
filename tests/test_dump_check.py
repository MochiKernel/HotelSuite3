"""dump_check.py with made-up files."""
import hashlib
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "scripts"))
import dump_check  # noqa: E402


def refused(folder, words):
    try:
        dump_check.check(folder)
    except dump_check.Bad as error:
        assert words in str(error), error
    else:
        raise AssertionError("accepted, but should say: " + words)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


with tempfile.TemporaryDirectory() as top:
    refused(top, "no exefs folder")
    write(top + "/game.nsp", b"PFS0")
    refused(top + "/game.nsp", "decrypted exefs/ and romfs/")
    os.makedirs(top + "/romfs")
    write(top + "/exefs/main", b"")
    refused(top, "exefs/sdk is missing")
    for name in ("sdk", "subsdk1", "main.npdm"):
        write(top + "/exefs/" + name, name.encode())
    refused(top, "not a decrypted program")
    write(top + "/exefs/main", b"NSO0" + bytes(0x100))
    refused(top, "build 0000000000000000")
    main = b"NSO0" + bytes(0x3C) + bytes.fromhex(dump_check.BUILD) + bytes(0x100)
    write(top + "/exefs/main", main)
    refused(top, "exefs/main is not the one")
    for name in dump_check.EXEFS:
        with open(top + "/exefs/" + name, "rb") as f:
            data = f.read()
        dump_check.EXEFS[name] = (len(data), hashlib.sha256(data).hexdigest())
    refused(top, "romfs has 0 files")
    write(top + "/romfs/movie/a", b"12345")
    write(top + "/romfs/movie/._a", b"macOS")
    dump_check.ROMFS = (1, 5)
    assert "1.4.0" in dump_check.check(top)
print("dump_check: ok")
