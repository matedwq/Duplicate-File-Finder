"""Compare committed final resources with 0.4.12, using only Python stdlib."""
import base64
import pathlib
import re
import struct
import subprocess
import zlib

def png(data):
    assert data.startswith(b"\x89PNG\r\n\x1a\n")
    pos = 8
    parts = []
    while pos < len(data):
        size, kind = struct.unpack_from(">I4s", data, pos)
        end = pos + 12 + size
        assert end <= len(data)
        body = data[pos+8:end-4]
        assert zlib.crc32(kind+body) == struct.unpack_from(">I", data, end-4)[0]
        parts.append((kind, body))
        pos = end
        if kind == b"IEND":
            break
    assert pos == len(data) and parts[-1] == (b"IEND", b"")
    return ([p for p in parts if p[0] != b"IDAT"], zlib.decompress(b"".join(b for t,b in parts if t == b"IDAT")))

header = pathlib.Path("src/win32/embedded_images.h").read_text()
items = re.findall(r'inline constexpr char (\w+)\[\] =\s*(.*?);', header, re.S)
assert len(items) == 11 and len({name for name,_ in items}) == 11
total_old = total_new = 0
for name, text in items:
    filename = "app.ico" if name == "app_ico" else "assets/" + name.replace("_","-") + ".png"
    old = subprocess.check_output(["git","show","8621dec59813c1956e7d8a60ca98af51a6332aa9:src/win32/"+filename])
    new = base64.b64decode(re.sub(r'[\s"]', '', text), validate=True)
    assert len(new) <= len(old)
    assert (old == new) if name == "app_ico" else (png(old) == png(new))
    total_old += len(old)
    total_new += len(new)
    print(f"FINAL {name}: {len(old)} -> {len(new)} bytes PASS")
assert (total_old,total_new) == (62958,57898)
print(f"FINAL TOTAL {total_old} -> {total_new} bytes PASS")
