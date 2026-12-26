#!/usr/bin/env python3
# paper_edge.py FILE CARD FKCLI[,FKCLI..] [FOLDER] : where the paper's edge is in the photo, measured along each side of the marked card
# (brightness step, 11 places per side), and how far each build's outline is from it.
# + = outline outside the paper (background inside the outline), - = outline inside the paper (paper cut off). Pixels.
import csv, json, subprocess, sys, math, collections
import numpy as np
from PIL import Image
f, card, bins = sys.argv[1], sys.argv[2], sys.argv[3].split(',')
D = sys.argv[4] if len(sys.argv) > 4 else '.'  # folder with the photos and corners.csv (branch testdata/phone-2026-12)
t=None; pic=None
for r in csv.DictReader(open(f'{D}/corners.csv')):
    if r['file']==f and r['card']==card:
        q=[(float(r[f'x{i}']),float(r[f'y{i}'])) for i in range(1,5)]
        if r['area']=='card': t=q
        else: pic=q
g=np.asarray(Image.open(f'{D}/{f}').convert('L'))
H,W=g.shape
cen=(sum(x for x,_ in pic)/4,sum(y for _,y in pic)/4)
def quad(fk):
    items=json.loads(subprocess.run([fk,'detect',f'{D}/{f}','--expected','0','--perspective'],capture_output=True,text=True).stdout)['items']
    best=None
    for it in items:
        s=it.get('inner') or it.get('outer')
        if not s or s['kind']!='quad' or not it.get('outer') or it['outer']['kind']!='quad': continue
        c=(sum(p[0] for p in s['points'])/4,sum(p[1] for p in s['points'])/4); d=math.dist(c,cen)
        if best is None or d<best[0]: best=(d,[tuple(p) for p in it['outer']['points']])
    return best[1]
def nearest_side(q,M,n):
    # offset along n from M to the side of q that the ray crosses nearest to M
    best=None
    for i in range(4):
        P,Q=q[i],q[(i+1)%4]; ex,ey=Q[0]-P[0],Q[1]-P[1]; den=n[0]*ey-n[1]*ex
        if abs(den)<1e-9: continue
        s=((P[0]-M[0])*ey-(P[1]-M[1])*ex)/den; u=((P[0]-M[0])*n[1]-(P[1]-M[1])*n[0])/den
        if -0.2<=u<=1.2 and (best is None or abs(s)<abs(best)): best=s
    return best
quads={b:quad(b) for b in bins}
names=['top','right','bottom','left']
R=75
for i in range(4):
    P,Q=t[i],t[(i+1)%4]; L=math.dist(P,Q); e=((Q[0]-P[0])/L,(Q[1]-P[1])/L); n=(e[1],-e[0])
    mid=((P[0]+Q[0])/2,(P[1]+Q[1])/2)
    if (mid[0]-cen[0])*n[0]+(mid[1]-cen[1])*n[1]<0: n=(-n[0],-n[1])
    rows={b:[] for b in bins}; edges=[]
    for k in range(11):
        tt=0.05+0.09*k; M=(P[0]+e[0]*L*tt,P[1]+e[1]*L*tt); prof=[]
        for s in range(-R,R+1):
            v=[]
            for a in range(-4,5):
                x=int(round(M[0]+n[0]*s+e[0]*a)); y=int(round(M[1]+n[1]*s+e[1]*a))
                if 0<=x<W and 0<=y<H: v.append(int(g[y,x]))
            prof.append(sum(v)/len(v) if v else None)
        ok=[p for p in prof if p is not None]
        if len(ok)<len(prof): edges.append(None); [rows[b].append(None) for b in bins]; continue
        sm=[sum(prof[max(0,j-1):j+2])/len(prof[max(0,j-1):j+2]) for j in range(len(prof))]
        lin=float(np.median(sm[:20])); thr=lin-35; edge=None
        for j in range(20,len(sm)):
            if sm[j]<thr: edge=j-R; break
        edges.append(edge)
        for b in bins:
            s=nearest_side(quads[b],M,n); rows[b].append(None if s is None or edge is None else round(s-edge))
    print(f'{names[i]:6s} paper edge vs marked line: '+' '.join('  . ' if x is None else f'{x:4d}' for x in edges))
    for b in bins: print(f'       {b.split("-")[-1]:5s} outline - paper edge: '+' '.join('  . ' if x is None else f'{x:4d}' for x in rows[b]))
