# Traces the four reference silhouettes (iso-contour of the ink) into smooth cubic Bezier paths.
import json, math
W = H = 350; ISO = 25.5
ink = open('ink.bin', 'rb').read()
def area(l): return sum(l[i][0]*l[(i+1)%len(l)][1]-l[(i+1)%len(l)][0]*l[i][1] for i in range(len(l)))/2
def inside(p, poly):
    x, y = p; c = False; j = len(poly)-1
    for i in range(len(poly)):
        (xa, ya), (xb, yb) = poly[i], poly[j]
        if (ya > y) != (yb > y) and x < (xb-xa)*(y-ya)/(yb-ya)+xa: c = not c
        j = i
    return c
def rdp(pts, eps):
    if len(pts) < 3: return pts
    a, b = pts[0], pts[-1]; dx, dy = b[0]-a[0], b[1]-a[1]; L = math.hypot(dx, dy) or 1e-9
    dm, im = 0, 0
    for i in range(1, len(pts)-1):
        d = abs(dy*pts[i][0]-dx*pts[i][1]+b[0]*a[1]-b[1]*a[0])/L
        if d > dm: dm, im = d, i
    return rdp(pts[:im+1], eps)[:-1]+rdp(pts[im:], eps) if dm > eps else [a, b]
def trace(qx, qy):
    def v(X, Y): return 0 if X < qx or Y < qy or X >= qx+175 or Y >= qy+175 else ink[Y*W+X]
    lerp = lambda a, b: (ISO-a)/(b-a) if b != a else 0.5
    segs = []
    tab = {1:[('L','B')],2:[('B','R')],3:[('L','R')],4:[('T','R')],5:[('L','T'),('B','R')],6:[('T','B')],7:[('L','T')],8:[('T','L')],9:[('T','B')],10:[('T','R'),('B','L')],11:[('T','R')],12:[('R','L')],13:[('R','B')],14:[('B','L')]}
    for Y in range(qy-1, qy+175):
        for X in range(qx-1, qx+175):
            a, b, c, d = v(X,Y), v(X+1,Y), v(X+1,Y+1), v(X,Y+1)
            k = (8 if a > ISO else 0)|(4 if b > ISO else 0)|(2 if c > ISO else 0)|(1 if d > ISO else 0)
            if k in (0, 15): continue
            P = {'T': (X+lerp(a,b), Y), 'R': (X+1, Y+lerp(b,c)), 'B': (X+lerp(d,c), Y+1), 'L': (X, Y+lerp(a,d))}
            for s in tab[k]: segs.append((P[s[0]], P[s[1]]))
    key = lambda p: (round(p[0],3), round(p[1],3))
    adj = {}
    for i, s in enumerate(segs):
        for e in s: adj.setdefault(key(e), []).append(i)
    used = [False]*len(segs); loops = []
    for i in range(len(segs)):
        if used[i]: continue
        used[i] = True; loop = [segs[i][0], segs[i][1]]; cur = segs[i][1]
        while True:
            nxt = next((j for j in adj.get(key(cur), []) if not used[j]), None)
            if nxt is None: break
            used[nxt] = True; s = segs[nxt]; cur = s[1] if key(s[0]) == key(cur) else s[0]; loop.append(cur)
        if loop and key(loop[-1]) == key(loop[0]): loop.pop()
        if abs(area(loop)) > 8: loops.append(loop)
    big = max(loops, key=lambda l: abs(area(l)))
    keep = [l for l in loops if l is big or inside(l[0], big)]   # plant + its holes; dots and sparkles dropped
    out = []
    for l in keep:   # split at the farthest point so RDP works on a closed loop
        far = max(range(len(l)), key=lambda i: math.hypot(l[i][0]-l[0][0], l[i][1]-l[0][1]))
        out.append(rdp(l[:far+1], 0.35)[:-1]+rdp(l[far:]+[l[0]], 0.35)[:-1])
    xs = [p[0] for l in out for p in l]; ys = [p[1] for l in out for p in l]
    cx, cy, sc = (min(xs)+max(xs))/2, (min(ys)+max(ys))/2, max(max(xs)-min(xs), max(ys)-min(ys))
    return [[((x-cx)/sc, (y-cy)/sc) for x, y in l] for l in out]
def svg(loops):   # closed Catmull-Rom through the traced points, as cubic Beziers
    f = lambda v: f'{v:.4f}'.rstrip('0').rstrip('.')
    parts = []
    for l in loops:
        n = len(l); d = [f'M{f(l[0][0])} {f(l[0][1])}']
        for i in range(n):
            p0, p1, p2, p3 = l[i-1], l[i], l[(i+1)%n], l[(i+2)%n]
            c1 = (p1[0]+(p2[0]-p0[0])/6, p1[1]+(p2[1]-p0[1])/6); c2 = (p2[0]-(p3[0]-p1[0])/6, p2[1]-(p3[1]-p1[1])/6)
            d.append(f'C{f(c1[0])} {f(c1[1])} {f(c2[0])} {f(c2[1])} {f(p2[0])} {f(p2[1])}')
        parts.append(''.join(d)+'Z')
    return ''.join(parts)
names = {(0,0): 'summer', (175,0): 'autumn', (0,175): 'spring', (175,175): 'winter'}
res = {n: svg(trace(*q)) for q, n in names.items()}
open('siluetas.json', 'w').write(json.dumps(res, indent=1))
for n, d in res.items(): print(n, len(d), d.count('M'), 'loops')
