"""Qualification only: optimize PNG IDAT losslessly; never change non-IDAT data."""
import base64
import pathlib
import re
import struct
import sys
import zlib
import zopfli.zlib

signature = b"\x89PNG\r\n\x1a\n"

def chunks(data):
    assert data.startswith(signature)
    pos = len(signature)
    out = []
    while pos < len(data):
        n, typ = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + n]
        end = pos + 12 + n
        assert end <= len(data)
        assert zlib.crc32(typ + body) == struct.unpack_from(">I", data, end - 4)[0]
        out.append((typ, body))
        pos = end
        if typ == b"IEND":
            assert pos == len(data)
            break
    assert out[-1][0] == b"IEND"
    return out

def pack(typ, data):
    return struct.pack(">I", len(data)) + typ + data + struct.pack(">I", zlib.crc32(typ + data))

def optimize(data):
    old = chunks(data)
    ids = [i for i, (t, _) in enumerate(old) if t == b"IDAT"]
    assert ids and ids == list(range(ids[0], ids[-1] + 1))
    raw = zlib.decompress(b"".join(old[i][1] for i in ids))
    candidates = []
    for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED, zlib.Z_RLE, zlib.Z_HUFFMAN_ONLY, zlib.Z_FIXED):
        comp = zlib.compressobj(9, zlib.DEFLATED, 15, 9, strategy)
        candidates.append(comp.compress(raw) + comp.flush())
    candidates.append(zopfli.zlib.compress(raw, numiterations=50))
    best = min(candidates, key=len)
    packed = signature + b"".join(pack(t, b) for t, b in old[:ids[0]]) + pack(b"IDAT", best) + b"".join(pack(t, b) for t, b in old[ids[-1] + 1:])
    chosen = min((data, packed), key=len)
    new = chunks(chosen)
    assert [(t, b) for t, b in old if t != b"IDAT"] == [(t, b) for t, b in new if t != b"IDAT"]
    assert zlib.decompress(b"".join(b for t, b in new if t == b"IDAT")) == raw
    return chosen

source, target = map(pathlib.Path, sys.argv[1:3])
pattern = r'inline constexpr char (\w+)\[\] =\s*(.*?);'
items = re.findall(pattern, source.read_text(), re.S)
assert len(items) == 11
header = "#pragma once\n\n// Lossless PNG/ICO resources; decoded only at configure time.\n// All image data needed by the build is contained in this header.\nnamespace dff_embedded {\n"
total_old = total_new = 0
for name, literals in items:
    data = base64.b64decode(re.sub(r'[\s"]', '', literals), validate=True)
    result = data if name == "app_ico" else optimize(data)
    total_old += len(data)
    total_new += len(result)
    encoded = base64.b64encode(result).decode("ascii")
    header += f"inline constexpr char {name}[] =\n" + "\n".join('    "' + encoded[i:i+96] + '"' for i in range(0, len(encoded), 96)) + ";\n"
    print(f"ASSET {name}: {len(data)} -> {len(result)} bytes; lossless=PASS")
    if result != data:
        # Log chunks small enough for reliable retrieval in the next review.
        for i in range(0, len(encoded), 1000):
            print(f"OPT64 {name} {i//1000} {encoded[i:i+1000]}")
print(f"TOTAL {total_old} -> {total_new} bytes; saved={total_old-total_new}")
target.parent.mkdir(parents=True, exist_ok=True)
target.write_text(header + "}\n", encoding="ascii", newline="\n")
