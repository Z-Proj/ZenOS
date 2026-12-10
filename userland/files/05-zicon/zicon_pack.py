#!/usr/bin/env python3
import os
import struct
import sys

STYLES = (("line-round", 0), ("solid-round", 1))
SIZES = (16, 32, 48)
MAGIC = b"ZICN"
VERSION = 1
ENTRY = struct.Struct("<32sBBHII")
HEADER = struct.Struct("<4sIII")


def collect(root):
    items = []
    for style_dir, style_id in STYLES:
        for size in SIZES:
            d = os.path.join(root, "png", style_dir, str(size))
            if not os.path.isdir(d):
                sys.exit("missing directory: " + d)
            for fn in os.listdir(d):
                if not fn.endswith(".png"):
                    continue
                name = fn[:-4]
                if len(name) > 31:
                    sys.exit("name too long: " + name)
                with open(os.path.join(d, fn), "rb") as f:
                    items.append((name, style_id, size, f.read()))
    items.sort(key=lambda t: (t[0].encode(), t[1], t[2]))
    return items


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: zicon_pack.py <ui-assets-dir> <out.zpk>")
    items = collect(sys.argv[1])
    if not items:
        sys.exit("no icons found")
    index_off = HEADER.size
    blob_off = index_off + ENTRY.size * len(items)
    index = bytearray()
    blobs = bytearray()
    for name, style, size, data in items:
        index += ENTRY.pack(name.encode(), style, size, 0, blob_off + len(blobs), len(data))
        blobs += data
    out = HEADER.pack(MAGIC, VERSION, len(items), index_off) + bytes(index) + bytes(blobs)
    os.makedirs(os.path.dirname(os.path.abspath(sys.argv[2])), exist_ok=True)
    with open(sys.argv[2], "wb") as f:
        f.write(out)
    print("zicon_pack: %d icons, %d bytes" % (len(items), len(out)))


main()
