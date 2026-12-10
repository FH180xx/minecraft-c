"""Sample pixels from a PNG screenshot (zlib only, no PIL)."""
import sys
import zlib
import struct


def load(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    idat = b""
    w = h = bit = ct = 0
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        if ctype == b"IHDR":
            w, h, bit, ct = struct.unpack(">IIBB", chunk[:10])
        elif ctype == b"IDAT":
            idat += chunk
        elif ctype == b"IEND":
            break
        pos += 12 + length
    raw = zlib.decompress(idat)
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ct]
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa = abs(b - c)
                pb = abs(a - c)
                pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, bpp, out


def px(img, x, y):
    w, h, bpp, data = img
    o = (y * w + x) * bpp
    if bpp >= 3:
        return tuple(data[o:o + 3])
    v = data[o]
    return (v, v, v)


for path in sys.argv[1:]:
    img = load(path)
    w, h = img[0], img[1]
    print(path, w, "x", h)
    pts = {
        "corner(40,40)": (40, 40),
        "left of panel": (int(w * 0.42), int(h * 0.5)),
        "panel body": (int(w * 0.5), int(h * 0.30)),
        "pill2 center": (int(w * 0.5), int(h * 0.53)),
        "pill1 center": (int(w * 0.5), int(h * 0.42)),
    }
    for name, (x, y) in pts.items():
        print("   %-16s (%d,%d) = %s" % (name, x, y, px(img, x, y)))
