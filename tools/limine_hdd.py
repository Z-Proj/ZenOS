import sys

SIG = bytes.fromhex("eb3c904c494d494e45202000020000000000000000000000")
SIZE = 19222

src = open(sys.argv[1], "rb").read()
off = src.find(SIG)
if off < 0 or off + SIZE > len(src):
    sys.exit("limine_hdd: stage1 image not found in " + sys.argv[1])
img = src[off:off + SIZE]
if img[510:512] != b"\x55\xaa":
    sys.exit("limine_hdd: bad boot signature, limine version mismatch")
open(sys.argv[2], "wb").write(img)
