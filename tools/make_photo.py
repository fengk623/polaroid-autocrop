#!/usr/bin/env python3
"""Made-up phone photos of prints on a table, with the true corners.
mk.py OUT.jpg --n 6 --bg wood --tilt 0.25 --rot 20 --seed 1 [--size 3072x4096] [--types polaroid_600,instax_mini] [--frames white,black,colour] [--gap 0.08] [--spin 3]
Writes OUT.jpg and OUT.json (cards: type, frame, corners TL TR BR BL of the card in photo px)."""
import argparse, json, math, os, random, sys
import numpy as np
from PIL import Image, ImageFilter, ImageDraw
CROPS = '/home/claude/qa/r4/crops'
NREAL = len([x for x in os.listdir('/tmp/p1/cards') if x.startswith('real_')])
SIZE = {'polaroid_600': (88, 107), 'polaroid_round': (88, 107), 'instax_mini': (54, 86), 'instax_square': (72, 86), 'instax_wide': (108, 86)}
def homography(src, dst):
    A = []; b = []
    for (x, y), (u, v) in zip(src, dst):
        A.append([x, y, 1, 0, 0, 0, -u*x, -u*y]); b.append(u)
        A.append([0, 0, 0, x, y, 1, -v*x, -v*y]); b.append(v)
    h = np.linalg.solve(np.array(A, float), np.array(b, float))
    return np.append(h, 1.0).reshape(3, 3)
def apply(Hm, p):
    x, y = p; d = Hm[2, 0]*x + Hm[2, 1]*y + Hm[2, 2]
    return ((Hm[0, 0]*x + Hm[0, 1]*y + Hm[0, 2])/d, (Hm[1, 0]*x + Hm[1, 1]*y + Hm[1, 2])/d)
def background(kind, w, h, rng, s):
    yy, xx = np.mgrid[0:h, 0:w]
    def lowfreq(sw, sh, amp):
        small = rng.normal(0, 1, (max(2, h//sh), max(2, w//sw))).astype(np.float32)
        im = Image.fromarray(small).resize((w, h), Image.BICUBIC)
        return np.asarray(im)*amp
    if kind == 'wood':
        g = lowfreq(400, 6, 14) + lowfreq(900, 60, 8)
        base = np.stack([150+g, 110+g*0.9, 70+g*0.7], -1)
    elif kind == 'grey':
        g = lowfreq(300, 300, 3); base = np.stack([120+g]*3, -1)
    elif kind == 'white':
        g = lowfreq(200, 200, 2); base = np.stack([236+g, 235+g, 232+g], -1)
    elif kind == 'black':
        g = lowfreq(200, 200, 2); base = np.stack([24+g]*3, -1)
    elif kind == 'checker':
        c = int(25*s); m = ((xx//c + yy//c) % 2).astype(np.float32)
        base = np.stack([200 - 150*m, 60 + 20*m, 60 + 30*m], -1)
    elif kind == 'stripes':
        c = int(12*s); m = ((xx//c) % 2).astype(np.float32)
        base = np.stack([230 - 130*m, 230 - 110*m, 235 - 40*m], -1)
    elif kind == 'tiles':   # tiles the size of a card with dark joints
        cw, ch = int(95*s), int(115*s); j = max(2, int(3*s))
        m = (((xx % cw) < j) | ((yy % ch) < j)).astype(np.float32)
        g = lowfreq(cw, ch, 6)
        base = np.stack([215+g - 130*m, 205+g - 125*m, 190+g - 115*m], -1)
    elif kind == 'floral':
        im = Image.new('RGB', (w, h), (225, 215, 200)); d = ImageDraw.Draw(im)
        for _ in range(int(w*h/(40*s)**2)):
            x, y, r = rng.integers(0, w), rng.integers(0, h), rng.integers(int(4*s), int(14*s))
            col = tuple(int(v) for v in rng.integers(40, 230, 3))
            d.ellipse([x-r, y-r, x+r, y+r], fill=col)
        base = np.asarray(im).astype(np.float32)
    elif kind == 'quilt':   # white bedding with seams
        c = int(60*s); m = np.minimum(np.abs((xx % c) - c/2), np.abs((yy % c) - c/2)) / (c/2)
        base = np.stack([215 + 25*m]*3, -1)
    else: raise SystemExit('bg?')
    return np.clip(base, 0, 255).astype(np.uint8)
def main():
    a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--n', type=int, default=3)
    a.add_argument('--bg', default='wood'); a.add_argument('--tilt', type=float, default=0.2)
    a.add_argument('--rot', type=float, default=15); a.add_argument('--seed', type=int, default=1)
    a.add_argument('--size', default='3072x4096'); a.add_argument('--types', default='polaroid_600')
    a.add_argument('--frames', default='white'); a.add_argument('--gap', type=float, default=0.10)
    a.add_argument('--spin', type=float, default=2); a.add_argument('--quality', type=int, default=90)
    a.add_argument('--noise', type=float, default=1.5); a.add_argument('--quarter', action='store_true')
    a.add_argument('--decoys', type=int, default=0); a.add_argument('--shadow', type=float, default=0.25)
    o = a.parse_args()
    random.seed(o.seed); rng = np.random.default_rng(o.seed)
    W, H = map(int, o.size.split('x')); pad = int(0.35*max(W, H))
    types = o.types.split(','); frames = o.frames.split(',')
    cols = max(1, round(math.sqrt((o.n + o.decoys) * W / H))); rows = max(1, math.ceil((o.n + o.decoys) / cols))
    cellw, cellh = W*0.84/cols, H*0.84/rows
    kinds = [(random.choice(types), random.choice(frames)) for _ in range(o.n)]
    # px per mm so that the largest card, turned, fits its cell with the gap
    need = max(math.hypot(*SIZE[t]) if o.rot > 20 or o.quarter else max(SIZE[t]) for t, _ in kinds) if kinds else 107
    s = min(cellw, cellh) * (1 - o.gap) / need
    if kinds and o.rot <= 20 and not o.quarter:
        s = min(cellw*(1-o.gap)/max(SIZE[t][0] for t, _ in kinds), cellh*(1-o.gap)/max(SIZE[t][1] for t, _ in kinds)) / (1 + 0.6*math.sin(math.radians(o.rot)))
    tw, th = W + 2*pad, H + 2*pad
    table = Image.fromarray(background(o.bg, tw, th, rng, s))
    cells = [(c, r) for r in range(rows) for c in range(cols)]; random.shuffle(cells)
    truth = []
    def place(img, cell, ang):
        cx = pad + W*0.08 + (cell[0] + 0.5)*cellw; cy = pad + H*0.08 + (cell[1] + 0.5)*cellh
        w, h = img.size
        rot = img.convert('RGBA').rotate(-ang, Image.BICUBIC, expand=True)
        if o.shadow > 0:
            sh = Image.new('L', rot.size, 0); sh.paste(rot.split()[3].point(lambda v: int(v*o.shadow)))
            sh = sh.filter(ImageFilter.GaussianBlur(max(1, s*1.2)))
            off = int(s*0.8)
            table.paste(Image.new('RGB', rot.size, (0, 0, 0)), (int(cx - rot.size[0]/2) + off, int(cy - rot.size[1]/2) + off), sh)
        ox, oy = int(round(cx - rot.size[0]/2)), int(round(cy - rot.size[1]/2))
        table.paste(rot, (ox, oy), rot)
        c, sn = math.cos(math.radians(ang)), math.sin(math.radians(ang))
        ctr = (ox + rot.size[0]/2, oy + rot.size[1]/2)
        return [(ctr[0] + c*dx - sn*dy, ctr[1] + sn*dx + c*dy) for dx, dy in ((-w/2, -h/2), (w/2, -h/2), (w/2, h/2), (-w/2, h/2))]
    for i, (t, f) in enumerate(kinds):
        if f == 'real':
            img = Image.open(f'/tmp/p1/cards/real_{random.randrange(NREAL):02d}.jpg').convert('RGB')
        else:
            img = Image.open(f'{CROPS}/{t}_{f}_q0_m0_1800.jpg').convert('RGB')
        wmm, hmm = SIZE[t]; img = img.resize((max(8, round(wmm*s)), max(8, round(hmm*s))), Image.LANCZOS)
        ang = random.uniform(-o.rot, o.rot) + (random.choice([0, 90, 180, 270]) if o.quarter else 0)
        truth.append({'type': t, 'frame': f, 'table': place(img, cells[i], ang)})
    decoys = []
    for i in range(o.decoys):
        kind = random.choice(['paper', 'phone', 'card', 'photo'])
        if kind == 'paper': wmm, hmm, col = 105, 148, (245, 245, 242)
        elif kind == 'phone': wmm, hmm, col = 72, 150, (18, 18, 20)
        elif kind == 'card': wmm, hmm, col = 86, 54, (30, 80, 170)
        else: wmm, hmm, col = 89, 127, None
        k = min(1.0, min(cellw, cellh)*(1-o.gap)/(max(wmm, hmm)*s))
        size = (max(8, round(wmm*s*k)), max(8, round(hmm*s*k)))
        if col: img = Image.new('RGB', size, col)
        else:   # a borderless photo print: the picture area of a crop
            src = Image.open(f'{CROPS}/polaroid_600_white_q0_m0_1800.jpg').convert('RGB'); sw, sh_ = src.size
            img = src.crop((int(sw*0.1), int(sh_*0.08), int(sw*0.9), int(sh_*0.7))).resize(size, Image.LANCZOS)
        decoys.append({'kind': kind, 'table': place(img, cells[o.n + i], random.uniform(-o.rot, o.rot))})
    # the camera: the far (top) side of the table is seen smaller
    e = o.tilt * W / 2; lift = o.tilt * H * 0.5
    spin = math.radians(random.uniform(-o.spin, o.spin)); c, sn = math.cos(spin), math.sin(spin)
    quad = [(pad - e, pad - lift), (pad + W + e, pad - lift), (pad + W, pad + H), (pad, pad + H)]
    mid = (pad + W/2, pad + H/2)
    quad = [(mid[0] + c*(x-mid[0]) - sn*(y-mid[1]), mid[1] + sn*(x-mid[0]) + c*(y-mid[1])) for x, y in quad]
    P2T = homography([(0, 0), (W, 0), (W, H), (0, H)], quad); T2P = np.linalg.inv(P2T)
    photo = table.transform((W, H), Image.PERSPECTIVE, tuple(P2T.flatten()[:8] / P2T[2, 2]), Image.BICUBIC)
    arr = np.asarray(photo).astype(np.int16)
    if o.noise > 0:
        arr = arr + rng.normal(0, o.noise, arr.shape).astype(np.int16)
    Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8)).save(o.out, quality=o.quality, subsampling=0)
    for t in truth: t['corners'] = [apply(T2P, p) for p in t.pop('table')]
    for d in decoys: d['corners'] = [apply(T2P, p) for p in d.pop('table')]
    json.dump({'size': [W, H], 'bg': o.bg, 'tilt': o.tilt, 'cards': truth, 'decoys': decoys, 'pxPerMm': s}, open(os.path.splitext(o.out)[0] + '.json', 'w'))
main()
