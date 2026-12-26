#!/usr/bin/env python3
# Crops made-up photos so that the border runs through cards; then checks Scott's rule:
# picture complete + card cut -> returned with frame_cut_off; picture cut -> not returned.
import json, subprocess, sys, math, os
from PIL import Image
fk = sys.argv[1]; srcs = sys.argv[2:]
def run(f):
    p = subprocess.run([fk, 'detect', f, '--expected', '0', '--perspective'], capture_output=True, text=True)
    return json.loads(p.stdout)['items'] if p.returncode == 0 else None
def centre(p): return (sum(x for x, _ in p)/len(p), sum(y for _, y in p)/len(p))
def inside(q, p):
    s = 0
    for i in range(4):
        a, b = q[i], q[(i+1) % 4]; c = (b[0]-a[0])*(p[1]-a[1]) - (b[1]-a[1])*(p[0]-a[0])
        if c == 0: continue
        if s == 0: s = 1 if c > 0 else -1
        elif (c > 0) != (s > 0): return False
    return True
def clip_area(q, W, H):   # area of a convex quad inside the photo (Sutherland-Hodgman)
    poly = list(q)
    for axis, lim, keep_less in ((0, 0, False), (0, W, True), (1, 0, False), (1, H, True)):
        out = []
        for i in range(len(poly)):
            a, b = poly[i], poly[(i+1) % len(poly)]
            ina = a[axis] <= lim if keep_less else a[axis] >= lim; inb = b[axis] <= lim if keep_less else b[axis] >= lim
            if ina: out.append(a)
            if ina != inb:
                t = (lim - a[axis]) / (b[axis] - a[axis]); out.append((a[0] + t*(b[0]-a[0]), a[1] + t*(b[1]-a[1])))
        poly = out
        if not poly: return 0
    return abs(sum(poly[i][0]*poly[(i+1) % len(poly)][1] - poly[(i+1) % len(poly)][0]*poly[i][1] for i in range(len(poly)))) / 2
def area(q): return abs(sum(q[i][0]*q[(i+1) % 4][1] - q[(i+1) % 4][0]*q[i][1] for i in range(4))) / 2
stat = {'whole': [0, 0, 0], 'card_cut': [0, 0, 0, 0], 'picture_cut_little': [0, 0, 0], 'picture_cut_much': [0, 0, 0]}
bad = []
allr = []
k = 0
for src in srcs:
    tr = json.load(open(os.path.splitext(src)[0] + '.json')); items = run(src); im = Image.open(src); W, H = im.size
    cards = []
    for c in tr['cards']:
        tc = [tuple(p) for p in c['corners']]
        it = next((i for i in items if i['outer']['kind'] == 'quad' and inside(tc, centre([tuple(p) for p in i['outer']['points']]))), None)
        if it is None or it['filmType'] != c['type'] or it['inner'].get('kind') != 'quad': continue
        cards.append((tc, [tuple(p) for p in it['inner']['points']]))
    for ci, (tc, ti) in enumerate(cards):
        for side in ('left', 'top', 'right', 'bottom'):
            ax = 0 if side in ('left', 'right') else 1; lo = side in ('left', 'top')
            ce = min(p[ax] for p in tc) if lo else max(p[ax] for p in tc); ie = min(p[ax] for p in ti) if lo else max(p[ax] for p in ti)
            far = max(p[ax] for p in ti) if lo else min(p[ax] for p in ti)
            for name, pos in (('m', (ce + ie) / 2), ('p15', ie + 0.15*(far - ie)), ('p50', ie + 0.5*(far - ie))):
                pos = int(round(pos))
                box = {'left': (pos, 0, W, H), 'top': (0, pos, W, H), 'right': (0, 0, pos, H), 'bottom': (0, 0, W, pos)}[side]
                k += 1; out = f'/tmp/p1/F/{os.path.basename(src)[:-4]}_c{ci}_{side}_{name}.jpg'
                im.crop(box).save(out, quality=90)
                ox, oy = box[0], box[1]; w, h = box[2]-box[0], box[3]-box[1]
                got = run(out)
                if got is None: bad.append((out, 'EXIT')); continue
                for tc2, ti2 in cards:
                    c2 = [(x-ox, y-oy) for x, y in tc2]; i2 = [(x-ox, y-oy) for x, y in ti2]
                    fc = clip_area(c2, w, h) / area(c2); fi = clip_area(i2, w, h) / area(i2)
                    cls = 'whole' if fc > 0.999 else 'card_cut' if fi > 0.995 else 'picture_cut_little' if fi > 0.7 else 'picture_cut_much'
                    if cls == 'picture_cut_much' and fi < 0.05: continue
                    hit = next((g for g in got if g['inner'].get('kind') == 'quad' and inside(i2, centre([tuple(p) for p in g['inner']['points']]))), None) or \
                          next((g for g in got if g['outer'].get('kind') == 'quad' and inside(c2, centre([tuple(p) for p in g['outer']['points']]))), None)
                    stat[cls][0] += 1
                    allr.append({'file': os.path.basename(out), 'cls': cls, 'fi': fi, 'fc': fc, 'hit': bool(hit), 'type': hit['filmType'] if hit else None, 'conf': hit['confidence'] if hit else None, 'reasons': hit.get('reasons', []) if hit else None})
                    if hit:
                        stat[cls][1] += 1
                        e = max(min(math.dist(a, b) for b in [tuple(p) for p in hit['inner']['points']]) for a in i2) if hit['inner'].get('kind') == 'quad' else 999
                        okbox = e <= 0.02 * math.dist(i2[0], i2[2]); stat[cls][2] += okbox
                        if cls == 'card_cut': stat[cls][3] += 'frame_cut_off' in hit.get('reasons', [])
                        if cls.startswith('picture_cut') or (cls == 'card_cut' and ('frame_cut_off' not in hit.get('reasons', []) or not okbox)) or (cls == 'whole' and not okbox):
                            bad.append((os.path.basename(out), cls, round(fi, 3), hit['filmType'], round(hit['confidence'], 2), hit.get('reasons'), 'inner err px', round(e, 1)))
                    elif cls in ('whole', 'card_cut'):
                        bad.append((os.path.basename(out), cls, 'MISSED', round(fc, 3)))
json.dump(allr, open('/tmp/p1/F_rows.json', 'w'))
print(k, 'crops')
print('whole cards: n, returned, picture box right:', stat['whole'])
print('card cut, picture complete: n, returned, picture box right, with frame_cut_off:', stat['card_cut'])
print('picture cut by < 30 %: n, returned (should be 0), box "right":', stat['picture_cut_little'])
print('picture cut by >= 30 %: n, returned (should be 0), box "right":', stat['picture_cut_much'])
for b in bad: print('  ', b)
