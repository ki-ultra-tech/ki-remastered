// Minimal PNG writer (RGB or RGBA, uncompressed deflate): no zlib needed.
#include "png.h"
#include <stdio.h>
#include <string.h>

static uint32_t crc_table[256];

static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xedb88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n)
{
    uint8_t h[8];
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    fwrite(data, 1, n, f);
    uint32_t c = crc(crc(0, (const uint8_t *)type, 4), data, n);
    be32(h, c);
    fwrite(h, 1, 4, f);
}

// The pixels go out a stored deflate block (64 KB) at a time, so any size
// works without a buffer for the whole image.
typedef struct {
    FILE *f;
    uint32_t crc, a, b;             // the chunk's CRC, the zlib stream's Adler-32
    uint8_t blk[65535];
    size_t n, left;                 // bytes in blk, raw bytes still to come
} out_t;

static void emit(out_t *o, const uint8_t *p, size_t n)
{
    o->crc = crc(o->crc, p, n);
    fwrite(p, 1, n, o->f);
}

static void flush_block(out_t *o)
{
    uint8_t h[5] = { o->left == 0, o->n & 0xff, (uint8_t)(o->n >> 8), ~o->n & 0xff, (uint8_t)(~o->n >> 8) };
    emit(o, h, 5);
    emit(o, o->blk, o->n);
    o->n = 0;
}

static void put(out_t *o, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        o->a = (o->a + p[i]) % 65521; o->b = (o->b + o->a) % 65521;
        o->blk[o->n++] = p[i];
        o->left--;
        if (o->n == sizeof o->blk || !o->left) flush_block(o);
    }
}

static bool write(const char *path, const uint32_t *px, int w, int h, bool alpha)
{
    const size_t bpp = alpha ? 4 : 3;
    static out_t o;
    if (!(o.f = fopen(path, "wb"))) return false;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    fwrite(sig, 1, 8, o.f);
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w); be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = alpha ? 6 : 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(o.f, "IHDR", ihdr, 13);

    // raw scanlines (filter byte 0 + RGB or RGBA), wrapped in stored deflate blocks
    size_t raw_n = (size_t)h * (1 + bpp * (size_t)w);
    size_t z_n = 2 + raw_n + (raw_n + 65534) / 65535 * 5 + 4;
    uint8_t hd[8];
    be32(hd, (uint32_t)z_n);
    memcpy(hd + 4, "IDAT", 4);
    fwrite(hd, 1, 8, o.f);
    o.crc = crc(0, hd + 4, 4);
    o.a = 1; o.b = 0; o.n = 0; o.left = raw_n;
    static const uint8_t zh[2] = { 0x78, 0x01 };
    emit(&o, zh, 2);
    uint8_t row[1 + 4 * 4096];
    for (int y = 0; y < h; y++) {
        uint8_t *r = row;
        *r++ = 0;
        for (int x = 0; x < w; x++) {
            uint32_t p = px[(size_t)y * w + x];
            *r++ = p >> 16; *r++ = p >> 8; *r++ = p;
            if (alpha) *r++ = p >> 24;
            if (r - row > (long)sizeof row - 4) { put(&o, row, (size_t)(r - row)); r = row; }
        }
        put(&o, row, (size_t)(r - row));
    }
    uint8_t ad[4];
    be32(ad, (o.b << 16) | o.a);
    emit(&o, ad, 4);
    be32(ad, o.crc);
    fwrite(ad, 1, 4, o.f);
    chunk(o.f, "IEND", 0, 0);
    bool ok = !ferror(o.f);
    fclose(o.f);
    return ok;
}

bool png_write(const char *path, const uint32_t *xrgb, int w, int h) { return write(path, xrgb, w, h, false); }
bool png_write_argb(const char *path, const uint32_t *argb, int w, int h) { return write(path, argb, w, h, true); }
