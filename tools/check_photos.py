#!/usr/bin/env python3
# evs.py FKCLI [--off] [--v] photo.jpg ...  : found cards against the maker's truth; one line per photo + totals
import json, subprocess, sys, math, os, time
fk = sys.argv[1]; off = '--off' in sys.argv; verbose = '--v' in sys.argv
jout = None
args = sys.argv[2:]
if '--json' in args:
    i = args.index('--json'); jout = args[i+1]; del args[i:i+2]
files = [a for a in args if not a.startswith('--')]
allrows = {}
def pts_of(shape):
    if not shape: return None
    if shape['kind'] == 'quad': return [tuple(p) for p in shape['points']]
    return None
def centre(p): return (sum(x for x, _ in p)/len(p), sum(y for _, y in p)/len(p))
def inside(q, p):
    s = 0
    for i in range(4):
        a, b = q[i], q[(i+1) % 4]; c = (b[0]-a[0])*(p[1]-a[1]) - (b[1]-a[1])*(p[0]-a[0])
        if c == 0: continue
        if s == 0: s = 1 if c > 0 else -1
        elif (c > 0) != (s > 0): return False
    return True
tot = dict(cards=0, found=0, typed=0, good=0, extra=0, extra_hi=0, decoy_hit=0, fail=0)
rows = []
for f in files:
    tr = json.load(open(os.path.splitext(f)[0] + '.json'))
    t0 = time.perf_counter()
    p = subprocess.run([fk, 'detect', f, '--expected', '0'] + ([] if off else ['--perspective']), capture_output=True, text=True)
    dt = time.perf_counter() - t0
    if p.returncode != 0:
        tot['fail'] += 1; print(f'{os.path.basename(f)}: EXIT {p.returncode} {p.stderr.strip()[:160]}'); continue
    d = json.loads(p.stdout); items = d['items']; used = set()
    found = typed = good = 0; worst = 0; notes = []; jr = []
    for c in tr['cards']:
        tc = c['corners']; diag = math.dist(tc[0], tc[2]); hit = None
        for i, it in enumerate(items):
            op = pts_of(it.get('outer'))
            if i in used or not op: continue
            if inside(tc, centre(op)) and inside(op, centre(tc)): hit = i; break
        if hit is None: notes.append(f"miss {c['type']}/{c['frame']}"); jr.append({'t': c['type'], 'frame': c['frame'], 'found': False, 'share': abs(sum(tc[i][0]*tc[(i+1)%4][1]-tc[(i+1)%4][0]*tc[i][1] for i in range(4)))/2/(tr['size'][0]*tr['size'][1])}); continue
        used.add(hit); it = items[hit]; found += 1
        e = max(min(math.dist(pt, q) for q in pts_of(it['outer'])) for pt in tc) / diag * 100
        worst = max(worst, e)
        ok_type = it['filmType'] == c['type']; typed += ok_type
        jr.append({'t': c['type'], 'frame': c['frame'], 'found': True, 'type': it['filmType'], 'err': e, 'conf': it['confidence'], 'reasons': it.get('reasons', []), 'share': abs(sum(tc[i][0]*tc[(i+1)%4][1]-tc[(i+1)%4][0]*tc[i][1] for i in range(4)))/2/(tr['size'][0]*tr['size'][1])})
        if ok_type and e <= 2.0: good += 1
        else: notes.append(f"{c['type']}/{c['frame']}->{it['filmType']} {it['confidence']:.2f} err {e:.1f}% {it.get('reasons')}")
    extra = [it for i, it in enumerate(items) if i not in used]
    dh = 0
    for it in extra:
        op = pts_of(it.get('outer')); on_decoy = op and any(inside(dc['corners'], centre(op)) for dc in tr.get('decoys', []))
        dh += bool(on_decoy)
        notes.append(f"EXTRA{'(decoy)' if on_decoy else ''} {it['filmType']} {it['confidence']:.2f} {it.get('reasons')}")
    allrows[os.path.basename(f)] = {'rows': jr, 'extra': [{'type': it['filmType'], 'conf': it['confidence'], 'reasons': it.get('reasons', [])} for it in extra], 'sec': d['secondsDetect'], 'peak': (d.get('memory') or {}).get('peakResidentMB', 0), 'tilt': tr['tilt'], 'bg': tr['bg']}
    n = len(tr['cards'])
    tot['cards'] += n; tot['found'] += found; tot['typed'] += typed; tot['good'] += good; tot['extra'] += len(extra)
    tot['extra_hi'] += sum(1 for it in extra if it['confidence'] >= 0.6); tot['decoy_hit'] += dh
    mem = (d.get('memory') or {}).get('peakResidentMB', 0)
    print(f"{os.path.basename(f)}: {found}/{n} found, {good} right (type + corners within 2 %), worst {worst:.1f}%, extra {len(extra)}, detect {d['secondsDetect']:.2f}s wall {dt:.2f}s peak {mem:.0f} MB" + ((' | ' + '; '.join(notes)) if (verbose or True) and notes else ''))
print('TOTAL', tot)
if jout: json.dump(allrows, open(jout, 'w'))
