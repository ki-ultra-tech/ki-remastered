#!/usr/bin/env python3
"""Turn the sprites captured with KI2_SPRITES=DIR into PNG files.

    tools/sprites.py DIR [OUT]

Each DIR/sprite_<hash>.bin becomes OUT/<hash>.png (default OUT: DIR/png),
drawn with the palette it was drawn with most often (from DIR/draws.txt;
glow sprites, which use a palette this doesn't capture, in grey levels),
unscaled, the right way up and not mirrored. Edge pixels the game blends
with what is under them are half transparent. OUT/sprites.csv lists each
sprite's size, origin, draws and palettes.

The PNGs are the game's art: keep them on this machine, never commit them.
The sprite format is described in src/sprites.h.
"""
import collections
import os
import struct
import sys
import zlib


def decode_rle(data):
    """The glow and fire sprites (modes 0x60-0x80, added to what is under them):
    each row is a skip byte, then codes, colour << 3 | (run length - 1), up to a
    zero, which is followed by the next skip, or the end of the row. Colours index a 32-colour table
    that this tool doesn't capture, so they come out as grey levels."""
    ox, oy, w, h = struct.unpack_from('<4h', data)
    rows, p = [], 8
    for _ in range(h):
        end = p + data[p]
        p += 1
        px, x = [None] * w, 0
        while p < end:
            x += data[p]
            p += 1
            while p < end and data[p]:
                c = data[p]
                p += 1
                for i in range((c & 7) + 1):
                    if 0 <= x + i < w:
                        px[x + i] = (c >> 3) * 8
                x += (c & 7) + 1
            p += 1              # the zero (a row may end without one)
        p = end
        rows.append((px, [0] * w))
    rows.reverse()
    return (ox, oy, w, h), rows


def decode(data):
    """The plain format (modes 0, shadows 0x30-0x50, translucent 0x90-0xb0): rows of
    palette offsets (None = transparent) and blends, top row first. A blend is 0
    for a solid pixel, else how much of the sprite's colour the pixel keeps over
    what is under it (0.25, 0.5 or 0.75: the run's first or last pixel, edge
    smoothing)."""
    ox, oy, w, h = struct.unpack_from('<4h', data)
    rows, p = [], 8
    for _ in range(h):
        end = p + data[p]
        p += 1
        px, blend, x = [None] * w, [0] * w, 0
        while p < end:
            flags, skip, count = struct.unpack_from('<bBB', data, p)
            p += 3
            x += skip
            for i in range(count):
                if 0 <= x + i < w:
                    px[x + i] = data[p + i]
            if count and flags & 0x30 and 0 <= x + count - 1 < w:
                blend[x + count - 1] = (flags >> 4 & 3) / 4
            if count and flags & 6 and 0 <= x < w:
                blend[x] = (flags >> 1 & 3) / 4
            p += count
            x += count
        rows.append((px, blend))
    rows.reverse()          # stored bottom row first
    return (ox, oy, w, h), rows


def rgb555(c):
    """The games' colours: red in the low bits."""
    return ((c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31)


def write_png(path, w, h, rgba_rows):
    raw = b''.join(b'\0' + bytes(r) for r in rgba_rows)
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(src, 'png')
    os.makedirs(out, exist_ok=True)
    draws, pals = collections.Counter(), collections.defaultdict(collections.Counter)
    modes = collections.defaultdict(collections.Counter)
    with open(os.path.join(src, 'draws.txt')) as f:
        for line in f:
            if line.startswith('#'):
                continue
            fr = line.split()
            if fr[9] == '0':            # plain draws only: shadows (mode 48) don't use the palette
                pals[fr[1]][fr[2]] += 1
            draws[fr[1]] += 1
            modes[fr[1]][int(fr[9]) & 0xff0] += 1
    rows_csv = ['sprite,width,height,origin_x,origin_y,draws,palettes,mode']
    for name in sorted(os.listdir(src)):
        if not (name.startswith('sprite_') and name.endswith('.bin')):
            continue
        h = name[7:-4]
        mode = modes[h].most_common(1)[0][0] if modes[h] else 0
        rle = 0x60 <= mode <= 0x80
        (ox, oy, w, hh), rows = (decode_rle if rle else decode)(open(os.path.join(src, name), 'rb').read())
        pal_name = pals[h].most_common(1)[0][0] if pals[h] and not rle else None
        pal = None
        if pal_name and os.path.exists(os.path.join(src, 'pal_%s.bin' % pal_name)):
            raw = open(os.path.join(src, 'pal_%s.bin' % pal_name), 'rb').read()
            pal = [rgb555(c) for c in struct.unpack('<128H', raw)]
        img = []
        for px, blend in rows:
            line = []
            for v, b in zip(px, blend):
                if v is None:
                    line += (0, 0, 0, 0)
                else:
                    c = pal[v // 2] if pal else (v, v, v)
                    line += (*c, 128 if b else 255)
            img.append(line)
        if w > 0 and hh > 0:
            write_png(os.path.join(out, h + '.png'), w, hh, img)
        rows_csv.append('%s,%d,%d,%d,%d,%d,%d,%d' % (h, w, hh, ox, oy, draws[h], len(pals[h]), mode))
    with open(os.path.join(out, 'sprites.csv'), 'w') as f:
        f.write('\n'.join(rows_csv) + '\n')
    print('%d sprites written to %s' % (len(rows_csv) - 1, out))


if __name__ == '__main__':
    main()
