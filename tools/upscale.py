#!/usr/bin/env python3
"""Build an HD sprite pack from the game's own sprites, on this machine.

    tools/upscale.py SPRITES PACK [--capture DIR]... [--scale N]
                     [--upscaler PATH] [--model NAME] [--backdrop-model NAME]
                     [--text-model NAME] [--text-height N]
                     [--blend-model NAME] [--blend W]
                     [--only-captured] [--limit N] [--backgrounds-only]
    tools/upscale.py SPRITES PACK --fix-edges

SPRITES is what `ultracombo --game ki1|ki2 --extract-sprites SPRITES` wrote:
every sprite and palette on the disk image. --capture adds folders written
with KI2_SPRITES=DIR while playing; they say which palette each sprite was
drawn with. A sprite never seen drawn takes the palette its neighbours on the
disk were drawn with, or else the palette on the disk that makes them look
least like noise.

Each sprite is drawn at its own size with that palette, upscaled N times
(default 4; its outline too, for clean edges), and written to PACK/<hash>.png, with the palette it was drawn
with in PACK/<hash>.pal (the game recolours sprites as it goes: fades,
flashes, costumes; the renderer applies the game's colours to the HD art
by how far they are from these). Glow sprites (fire, sparks: added to what
is under them) are drawn in grey, dark to bright by their colour numbers,
and the renderer looks up the colours the game picks by brightness. The
stages' scrolling backdrops (found on the disk, or seen in the captures) go
to PACK/bg_<hash>.png, upscaled 4x (--backdrop-model, default
realesrgan-x4plus: they are photographic), and so do the pictures the
stages' background videos are pieced together from (about 7 a stage), and
the textures of the floors, which the program saves to PACK/todo when it
first shows a stage without them: run this again (--backgrounds-only is
quick) after playing to add those. They are kept in PACK/src afterwards, so
a pack can be remade with another model: delete the PNGs to remake and run
this again.

The upscaler: --upscaler names a realesrgan-ncnn-vulkan program (Real-ESRGAN,
runs on the GPU, --model default realesrgan-x4plus-anime); without it, a
plain Lanczos resize stands in, which tests the pipeline but adds no detail.
Or --model (and --backdrop-model) names a model file (.pth, .safetensors),
such as the ones on OpenModelDB (4x-UltraSharp, 4x-NMKD-Superscale), run
with PyTorch and spandrel (pip install torch spandrel), the library
chaiNNer uses, on the GPU where there is one. --text-model is used instead
for sprites at most --text-height (24) pixels tall: the scoreboard's digits
and names, which models made for drawn art tend to garble. Compared on
fights in both games: 4x-UltraSharp V2 keeps the most of the fighters'
detail but takes about 0.5 s a sprite (hours a game); realesrgan-x4plus-anime
is minutes and clean but smoother; 4x-UltraSharp suits the backgrounds and
the scoreboard. --blend-model runs a second model over what --model does
and mixes them, --blend of --model's (0.5): V2 half and half with
4x-PixelPerfectV4 keeps its detail with fewer blotches. Factors above 4 run
the AI at 4x and resize the rest.

--fix-edges mends the sprites of a pack made before this tool left the
game's edge smoothing out of their outlines, which left a see-through line
just inside each sprite's edge, dashed down its sides: quick, as nothing is
upscaled again. The sprites mended, and those made since, are listed in
PACK/edges.txt.

Needs numpy and Pillow (pip install numpy pillow). The pack is the game's
art, remade: keep it on this machine, never commit or share it.
"""
import argparse
import collections
import os
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sprites as sp   # noqa: E402


def read_index(src):
    order, pals_on_disk = [], []
    with open(os.path.join(src, 'disk.txt')) as f:
        for line in f:
            if line.startswith('#'):
                continue
            p = line.split()
            if p[0] == 'pal':
                pals_on_disk.append((int(p[1], 16), p[2]))
            elif p[0] == 'sprite':
                order.append((int(p[1], 16), p[2], int(p[7])))
    return order, pals_on_disk


def captured_palettes(dirs):
    """sprite hash -> Counter of palette hashes it was drawn with (plain draws),
    and where each palette file is."""
    use, files = collections.defaultdict(collections.Counter), {}
    for d in dirs:
        for name in os.listdir(d):
            if name.startswith('pal_'):
                files[name[4:-4]] = os.path.join(d, name)
        with open(os.path.join(d, 'draws.txt')) as f:
            for line in f:
                if line.startswith('#'):
                    continue
                p = line.split()
                if p[9] == '0':
                    use[p[1]][p[2]] += 1
    return use, files


def banks_of(order, sprites_dir, gap):
    """Runs of sprites packed together on the disk (at most `gap` bytes apart)."""
    banks, bank, end = [], [], None
    for off, h, glow in order:
        if end is not None and off - end > gap and bank:
            banks.append(bank)
            bank = []
        bank.append((off, h))
        end = off + os.path.getsize(os.path.join(sprites_dir, 'sprite_%s.bin' % h))
    if bank:
        banks.append(bank)
    return banks


def index_map(data):
    """The sprite's colour numbers (-1 = transparent), the right way up."""
    (_, _, w, h), rows = sp.decode(data)
    m = np.full((h, w), -1, np.int16)
    for y, (px, _) in enumerate(rows):
        for x, v in enumerate(px):
            if v is not None:
                m[y, x] = v // 2
    return m


def best_palette(maps, pals):
    """The palette that makes these sprites look most like pictures: the one
    where neighbouring pixels differ least, against how much pixels differ
    anywhere in the sprite. Wrong palettes give noise."""
    near = np.zeros((128, 128))
    use = np.zeros(128)
    for m in maps:
        m = m.astype(np.int32)
        for a, b in ((m[:, :-1], m[:, 1:]), (m[:-1, :], m[1:, :])):
            ok = (a >= 0) & (b >= 0) & (a < 128) & (b < 128)
            np.add.at(near, (a[ok], b[ok]), 1)
        v = m[(m >= 0) & (m < 128)]
        np.add.at(use, v, 1)
    anywhere = np.outer(use, use)
    keys = list(pals)
    P = np.stack([pals[k] for k in keys]).astype(np.float32)            # N x 128 x 3
    D = np.abs(P[:, :, None, :] - P[:, None, :, :]).sum(-1)             # N x 128 x 128
    score = (D * near).sum((1, 2)) / ((D * anywhere).sum((1, 2)) / max(anywhere.sum(), 1) * near.sum() + 1e-6)
    return keys[int(np.argmin(score))]


def choose_palettes(order, pals_on_disk, use, sprites_dir, pal_files):
    """Palette for every sprite: as drawn; else as drawn for its bank; else
    the one that suits the bank best (best_palette)."""
    choice, candidates = {}, None
    plain = {h for _, h, glow in order if not glow}
    for b in banks_of(order, sprites_dir, 64):
        votes = collections.Counter()
        for _, h in b:
            votes.update(use.get(h, {}))
        for off, h in b:
            if use.get(h):
                choice[h] = use[h].most_common(1)[0][0]
            elif votes:
                choice[h] = votes.most_common(1)[0][0]
        if votes or not pal_files:
            continue
        if candidates is None:
            candidates = {}
            for ph, path in pal_files.items():
                c = np.array([sp.rgb555(v) for v in struct.unpack('<128H', open(path, 'rb').read())], np.float32)
                if np.ptp(c[1:125], axis=0).max() > 64:     # not a fade or a single tone
                    candidates[ph] = c
        datas = sorted((open(os.path.join(sprites_dir, 'sprite_%s.bin' % h), 'rb').read() for _, h in b if h in plain), key=len)[-6:]
        if not datas:
            continue
        ph = best_palette([index_map(d) for d in datas], candidates)
        for _, h in b:
            choice[h] = ph
    return choice


GLOW = 'glow'   # the palette of glow sprites: 32 greys, by colour number
GLOW_PAL = struct.pack('<128H', *([i * 0x421 for i in range(32)] + [0] * 96))


def render_glow(data):
    """A glow sprite in grey (colour number n: n * 255 / 31), as render()."""
    (_, _, w, h), rows = sp.decode_rle(data)
    img = np.zeros((h, w, 4), np.uint8)
    for y, (px, _) in enumerate(rows):
        for x, v in enumerate(px):
            if v is not None:
                img[y, x, :3] = (v // 8) * 255 // 31
                img[y, x, 3] = 255
    return img, np.full((h, w), 255, np.uint8)


def opacity_of(rows, w, h, sides=False):
    """How opaque each pixel of a sprite is, at its own size: its blends (a
    run's first or last pixel part see-through). Those at the sides of its
    shape are the game's edge smoothing, which the upscaled outline does
    itself: multiplied in, they made a see-through line just inside the
    edge, dashed down the sides where blended rows alternate. So they are
    left out, unless sides (as packs made before had them)."""
    opacity = np.full((h, w), 255, np.uint8)
    for y, (px, blend) in enumerate(rows):
        for x, (v, b) in enumerate(zip(px, blend)):
            if v is None or not b:
                continue
            side = x == 0 or px[x - 1] is None or x == w - 1 or px[x + 1] is None
            if sides or not side:
                opacity[y, x] = int(b * 255)
    return opacity


def render(data, pal):
    """RGBA at the sprite's own size, the right way up (alpha: where it
    draws), and how opaque each pixel is (opacity_of)."""
    (_, _, w, h), rows = sp.decode(data)
    img = np.zeros((h, w, 4), np.uint8)
    for y, (px, blend) in enumerate(rows):
        for x, v in enumerate(px):
            if v is not None:
                img[y, x, :3] = pal[v // 2]
                img[y, x, 3] = 255
    return img, opacity_of(rows, w, h)


def bleed(img):
    """Spread the edge colours into the transparent area, so an upscaler that
    ignores alpha doesn't pull black into the edges."""
    rgb = img[..., :3].astype(np.float32)
    known = img[..., 3] > 0
    if not known.any():
        return img[..., :3].copy()
    for _ in range(8):
        if known.all():
            break
        acc = np.zeros_like(rgb)
        cnt = np.zeros(known.shape, np.float32)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            k = np.roll(known, (dy, dx), (0, 1))
            acc += np.roll(rgb, (dy, dx), (0, 1)) * k[..., None]
            cnt += k
        grow = ~known & (cnt > 0)
        rgb[grow] = acc[grow] / cnt[grow][:, None]
        known = known | grow
    return np.clip(rgb, 0, 255).astype(np.uint8)


def resize(arr, size):
    return np.array(Image.fromarray(arr).resize(size, Image.LANCZOS))


EDGES = 'edges.txt'


def fix_edges(sprites, pack):
    """The sprites of a pack made with the edge smoothing in their alpha
    (opacity_of): taken out again, as it was put in (each pixel's alpha
    divided by the smoothing's opacity there, resized as it was), and
    nothing else changed. Each one done, or made since, is in PACK/edges.txt."""
    path = os.path.join(pack, EDGES)
    done = set(open(path).read().split()) if os.path.exists(path) else set()
    order, _ = read_index(sprites)
    todo = sorted({h for _, h, glow in order if not glow} - done)
    todo = [h for h in todo if os.path.exists(os.path.join(pack, h + '.png'))]
    fixed = 0
    with open(path, 'a') as listed:
        for i, h in enumerate(todo):
            (_, _, w, hh), rows = sp.decode(open(os.path.join(sprites, 'sprite_%s.bin' % h), 'rb').read())
            was, now = opacity_of(rows, w, hh, True), opacity_of(rows, w, hh)
            if (was != now).any():
                png = os.path.join(pack, h + '.png')
                im = np.array(Image.open(png).convert('RGBA'))
                size = (im.shape[1], im.shape[0])
                o0 = np.array(Image.fromarray(was).resize(size, Image.BILINEAR), np.uint32)
                o1 = np.array(Image.fromarray(now).resize(size, Image.BILINEAR), np.uint32)
                a = im[..., 3].astype(np.uint32)
                im[..., 3] = np.minimum((a * o1 + o0 // 2) // np.maximum(o0, 1), 255).astype(np.uint8)
                # a new file in its place: a pack may share this one with another by a hard link
                Image.fromarray(im, 'RGBA').save(png + '.new', format='PNG', compress_level=6)
                os.replace(png + '.new', png)
                fixed += 1
            listed.write(h + '\n')
            if (i + 1) % 500 == 0:
                listed.flush()
                print('\r%d / %d' % (i + 1, len(todo)), end='', flush=True)
    print('\r%d sprites checked, %d mended' % (len(todo), fixed))


def finish_alpha(a):
    """Upscaled coverage to clean, antialiased edges."""
    a = a.astype(np.float32) / 255.0
    a = np.clip((a - 0.25) / 0.5, 0.0, 1.0)
    a = a * a * (3 - 2 * a)
    return (a * 255 + 0.5).astype(np.uint8)


MODEL_FILES = ('.pth', '.pt', '.safetensors', '.ckpt')


def is_model_file(model):
    return model.lower().endswith(MODEL_FILES)


_models = {}


def run_tiled(m, x, tile=192, pad=16):
    """The model over x (1, 3, h, w) in overlapping tiles, to bound the
    memory it takes on big pictures."""
    _, _, h, w = x.shape
    s = m.scale
    if h <= tile + pad and w <= tile + pad:
        return m(x)
    y = x.new_zeros((1, 3, h * s, w * s))
    for ty in range(0, h, tile):
        for tx in range(0, w, tile):
            y0, x0 = max(ty - pad, 0), max(tx - pad, 0)
            ey, ex = min(ty + tile, h), min(tx + tile, w)
            part = m(x[:, :, y0:min(ey + pad, h), x0:min(ex + pad, w)])
            y[:, :, ty * s:ey * s, tx * s:ex * s] = part[:, :, (ty - y0) * s:(ey - y0) * s, (tx - x0) * s:(ex - x0) * s]
    return y


def torch_upscale(path, inputs):
    """Run a model file (any that spandrel loads) over the pictures, on the
    GPU if there is one; returns name -> array at 4x."""
    import torch
    import spandrel
    if path not in _models:
        dev = 'cuda' if torch.cuda.is_available() else 'mps' if torch.backends.mps.is_available() else 'cpu'
        m = spandrel.ModelLoader().load_from_file(path)
        m.to(dev).eval()
        _models[path] = (m, dev)
    m, dev = _models[path]
    out = {}
    with torch.no_grad():
        for name, arr in inputs.items():
            h, w = arr.shape[:2]
            x = torch.from_numpy(np.ascontiguousarray(arr)).to(dev).permute(2, 0, 1)[None].float() / 255
            o = (run_tiled(m, x)[0].clamp(0, 1) * 255 + 0.5).byte().permute(1, 2, 0).cpu().numpy()
            out[name] = o if o.shape[:2] == (h * 4, w * 4) else resize(o, (w * 4, h * 4))
            # every picture is another size, and the GPU's allocator keeps a
            # block of each: let them go, or it grows past the machine's memory
            if len(out) % 16 == 0:
                free_gpu_cache(torch, dev)
    free_gpu_cache(torch, dev)
    return out


def free_gpu_cache(torch, dev):
    if dev == 'mps':
        torch.mps.empty_cache()
    elif dev == 'cuda':
        torch.cuda.empty_cache()


def ai_upscale(upscaler, model, inputs, tmp):
    """Run the AI over the pictures at 4x; returns name -> array."""
    if is_model_file(model):
        return torch_upscale(model, inputs)
    src, dst = os.path.join(tmp, 'in'), os.path.join(tmp, 'out')
    os.makedirs(src, exist_ok=True)
    os.makedirs(dst, exist_ok=True)
    for name, arr in inputs.items():
        Image.fromarray(arr).save(os.path.join(src, name + '.png'))
    cmd = [upscaler, '-i', src, '-o', dst, '-n', model, '-s', '4', '-f', 'png']
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                   cwd=os.path.dirname(os.path.abspath(upscaler)))
    out = {}
    for name in inputs:
        out[name] = np.array(Image.open(os.path.join(dst, name + '.png')).convert('RGB'))
    shutil.rmtree(src)
    shutil.rmtree(dst)
    return out


def backdrops(dirs, pack, upscaler, model):
    """The stages' backdrops found on the disk or seen in the captures, and
    the pictures the stages' background videos are made of, which the
    program saves to PACK/todo when it first shows a video without their art:
    backdrop_<hash>.bin, int16 width and rows, then 15-bit pixels; to
    PACK/bg_<hash>.png, 4x. Backdrops wrap round sideways, so the upscaler
    sees them wrapped; a video's picture (screen-sized) has edges. Floors'
    textures (tile_<hash>.bin, saved the same way) repeat both ways."""
    todo = {}
    for d in dirs:
        if not os.path.isdir(d):
            continue
        for name in os.listdir(d):
            kind, _, h = name[:-4].partition('_')
            if kind in ('backdrop', 'tile') and name.endswith('.bin') and not os.path.exists(os.path.join(pack, 'bg_%s.png' % h)):
                todo[h] = (os.path.join(d, name), kind == 'tile')
    pad = 32
    for i, (h, (path, tiled)) in enumerate(sorted(todo.items())):
        raw = open(path, 'rb').read()
        w, rows = struct.unpack_from('<2h', raw)
        c = np.frombuffer(raw, '<u2', w * rows, 4).reshape(rows, w).astype(np.uint32)
        rgb = np.dstack([(c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31]).astype(np.uint8)
        py = pad if tiled else 0
        if tiled:
            padded = np.pad(rgb, ((pad, pad), (pad, pad), (0, 0)), mode='wrap')
        elif w > 320:
            padded = np.concatenate([rgb[:, -pad:], rgb, rgb[:, :pad]], axis=1)
        else:
            padded = np.pad(rgb, ((0, 0), (pad, pad), (0, 0)), mode='edge')
        if upscaler or is_model_file(model):
            with tempfile.TemporaryDirectory() as tmp:
                big = ai_upscale(upscaler, model, {'b': padded}, tmp)['b']
        else:
            big = resize(padded, (padded.shape[1] * 4, padded.shape[0] * 4))
        big = big[py * 4:(py + rows) * 4, pad * 4:(pad + w) * 4]
        Image.fromarray(big).save(os.path.join(pack, 'bg_%s.png' % h), compress_level=6)
        if os.path.dirname(path) == os.path.join(pack, 'todo'):
            os.makedirs(os.path.join(pack, 'src'), exist_ok=True)
            os.replace(path, os.path.join(pack, 'src', os.path.basename(path)))
        print('%s %d/%d %s: %dx%d' % ('floor' if tiled else 'backdrop', i + 1, len(todo), h, w, rows))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('sprites')
    ap.add_argument('pack')
    ap.add_argument('--capture', action='append', default=[])
    ap.add_argument('--scale', type=int, default=4)
    ap.add_argument('--upscaler')
    ap.add_argument('--model', default='realesrgan-x4plus-anime')
    ap.add_argument('--backdrop-model', default='realesrgan-x4plus', help='for the backdrops (photographic)')
    ap.add_argument('--text-model', help='for sprites at most --text-height pixels tall (the scoreboard)')
    ap.add_argument('--text-height', type=int, default=24)
    ap.add_argument('--blend-model', help='run this one too on what --model does, and mix the two')
    ap.add_argument('--blend', type=float, default=0.5, help="--model's share of the mix")
    ap.add_argument('--only-captured', action='store_true', help='only sprites in the banks of sprites seen drawn')
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--batch', type=int, default=200)
    ap.add_argument('--backgrounds-only', action='store_true', help='only the backdrops and video frames (quick, after playing)')
    ap.add_argument('--fix-edges', action='store_true', help="mend the sprites' edges in a pack made before 2026-12-17 (quick)")
    a = ap.parse_args()

    os.makedirs(a.pack, exist_ok=True)
    if a.fix_edges:
        fix_edges(a.sprites, a.pack)
        return
    backdrops([a.sprites] + a.capture + [os.path.join(a.pack, d) for d in ('todo', 'src')], a.pack, a.upscaler, a.backdrop_model)
    if a.backgrounds_only:
        return
    order, pals_on_disk = read_index(a.sprites)
    use, pal_files = captured_palettes(a.capture)
    for _, h in pals_on_disk:
        pal_files.setdefault(h, os.path.join(a.sprites, 'pal_%s.bin' % h))
    choice = choose_palettes(order, pals_on_disk, use, a.sprites, pal_files)
    todo, seen = [], set()
    for off, h, glow in order:
        if glow:
            choice[h] = GLOW
        if h in seen or h not in choice:
            continue
        seen.add(h)
        todo.append(h)
    if a.only_captured:
        # whole banks of the sprites seen drawn: their characters' animations
        keep = set()
        for b in banks_of(order, a.sprites, 64):
            if any(use.get(h) for _, h in b):
                keep.update(h for _, h in b)
        todo = [h for h in todo if h in keep]
    if a.limit:
        todo = todo[:a.limit]
    todo = [h for h in todo if not os.path.exists(os.path.join(a.pack, h + '.png'))]
    ai = a.upscaler or is_model_file(a.model)

    def model_of(h):
        small = a.text_model and choice[h] != GLOW and sizes[h][1] <= a.text_height * a.scale
        return a.text_model if small else a.model
    print('%d sprites to upscale %dx with %s' % (len(todo), a.scale, a.model if ai else 'Lanczos (no AI)')
          + (' mixed %d%% with %s' % (round(a.blend * 100), a.blend_model) if ai and a.blend_model else ''))

    pal_cache = {}
    def palette(ph):
        if ph not in pal_cache:
            raw = GLOW_PAL if ph == GLOW else open(pal_files[ph], 'rb').read()
            pal_cache[ph] = (raw, np.array([sp.rgb555(c) for c in struct.unpack('<128H', raw)], np.uint8))
        return pal_cache[ph]

    done = 0
    edges = open(os.path.join(a.pack, EDGES), 'a')
    for start in range(0, len(todo), a.batch):
        batch = todo[start:start + a.batch]
        rgb_in, alpha_in, opacity_in, sizes = {}, {}, {}, {}
        for h in batch:
            data = open(os.path.join(a.sprites, 'sprite_%s.bin' % h), 'rb').read()
            img, opacity = render_glow(data) if choice[h] == GLOW else render(data, palette(choice[h])[1])
            rgb_in[h], alpha_in[h], opacity_in[h] = bleed(img), img[..., 3], opacity
            sizes[h] = (img.shape[1] * a.scale, img.shape[0] * a.scale)
        if ai:
            # the outline goes through the upscaler too: edges that follow the art
            done_ai = {}
            for model in {model_of(h) for h in batch}:
                hs = [h for h in batch if model_of(h) == model]
                jobs = {h: rgb_in[h] for h in hs}
                jobs.update({h + '_a': np.dstack([alpha_in[h]] * 3) for h in hs})
                with tempfile.TemporaryDirectory() as tmp:
                    res = ai_upscale(a.upscaler, model, jobs, tmp)
                if model == a.model and a.blend_model:
                    with tempfile.TemporaryDirectory() as tmp:
                        other = ai_upscale(a.upscaler, a.blend_model, jobs, tmp)
                    res = {k: (v * a.blend + other[k] * (1 - a.blend) + 0.5).astype(np.uint8) for k, v in res.items()}
                done_ai.update(res)
            up = {h: done_ai[h] if a.scale == 4 else resize(done_ai[h], sizes[h]) for h in batch}
            cover = {h: done_ai[h + '_a'][..., 1] if a.scale == 4 else resize(done_ai[h + '_a'][..., 1], sizes[h]) for h in batch}
        else:
            up = {h: resize(v, sizes[h]) for h, v in rgb_in.items()}
            cover = {h: resize(alpha_in[h], sizes[h]) for h in batch}
        for h in batch:
            # crisp edges from where it draws; the blended pixels see-through
            opacity = np.array(Image.fromarray(opacity_in[h]).resize(sizes[h], Image.BILINEAR), np.uint32)
            alpha = (finish_alpha(cover[h]).astype(np.uint32) * opacity // 255).astype(np.uint8)
            out = np.dstack([up[h], alpha])
            Image.fromarray(out, 'RGBA').save(os.path.join(a.pack, h + '.png'), optimize=False, compress_level=6)
            with open(os.path.join(a.pack, h + '.pal'), 'wb') as f:
                f.write(palette(choice[h])[0])
            edges.write(h + '\n')
        edges.flush()
        done += len(batch)
        print('\r%d / %d' % (done, len(todo)), end='', flush=True)
    edges.close()
    print()


if __name__ == '__main__':
    main()
