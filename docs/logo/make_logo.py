#!/usr/bin/env python3
# make_logo.py - draws the ぴょこ System logo: the kana ぴょこ brushed (each stroke a centre line with a brush's
# pressure: a pressed entry, then a flick (harai), a stop (tome) or a hook (hane)), carved out of a vermilion seal;
# the handakuten is a knob, its pointer and LED ticks as on the plate's encoders. Writes the vertical seal (ぴょこ and
# システム in two columns), the round and horizontal versions, each stamped (an inked edge, dry-brush streaks) and flat (clean vector, for print and the front plate).
#   python3 docs/logo/make_logo.py  ->  docs/logo/pyoko-system-{vertical,round,horizontal}{,-flat}.svg
import math, os

VERMILION, SUMI, PAPER = '#E0412E', '#1F1D1B', '#F6F1E7'

def catmull(pts, n=60):
    """a smooth curve through the points, sampled evenly-ish"""
    P = [pts[0]] + pts + [pts[-1]]
    out = []
    for i in range(1, len(P) - 2):
        p0, p1, p2, p3 = P[i - 1], P[i], P[i + 1], P[i + 2]
        seg = math.dist(p1, p2)
        k = max(4, int(n * seg / 40))
        for j in range(k):
            t = j / k
            t2, t3 = t * t, t * t * t
            out.append(tuple(0.5 * ((2 * p1[c]) + (-p0[c] + p2[c]) * t + (2 * p0[c] - 5 * p1[c] + 4 * p2[c] - p3[c]) * t2
                                    + (-p0[c] + 3 * p1[c] - 3 * p2[c] + p3[c]) * t3) for c in (0, 1)))
    out.append(tuple(pts[-1]))
    return out

def profile(u, end, wob, taper=0.74):
    """the brush's width along the stroke, 0..1 of its length"""
    w = 0.62 + 0.53 * min(1.0, u / 0.07) if u < 0.07 else 1.15 - 0.15 * min(1.0, (u - 0.07) / 0.18)   # pressed in
    w *= 1.0 + 0.06 * math.sin(u * 9.0 + wob)                                                       # the hand
    if end == 'harai' and u > taper: w *= max(0.06, 1.0 - ((u - taper) / (1.0 - taper)) ** 1.5)
    if end == 'hane' and u > 0.84: w *= max(0.1, 1.0 - (u - 0.84) / 0.16)
    if end == 'tome' and u > 0.9: w *= 1.0 + 0.12 * (u - 0.9) / 0.1                                  # pressed down
    return w

def stroke(pts, width, end='harai', wob=0.0, taper=0.74):
    """the outline of a brushed stroke, and its centre line with widths (for the dry-brush streaks)"""
    c = catmull(pts)
    L = [0.0]
    for a, b in zip(c, c[1:]): L.append(L[-1] + math.dist(a, b))
    tot = L[-1]
    left, right, mid = [], [], []
    for i, p in enumerate(c):
        a, b = c[max(0, i - 1)], c[min(len(c) - 1, i + 1)]
        dx, dy = b[0] - a[0], b[1] - a[1]; d = math.hypot(dx, dy) or 1.0
        nx, ny = -dy / d, dx / d
        u = L[i] / tot
        w = width * profile(u, end, wob, taper) / 2
        left.append((p[0] + nx * w, p[1] + ny * w)); right.append((p[0] - nx * w, p[1] - ny * w))
        mid.append((p, (nx, ny), w, u))
    def cap(i, forward):                    # a round end: from one side to the other, out past the end
        p, n, w, u = mid[i]
        tx, ty = n[1], -n[0]                # the stroke's direction (the normal turned back)
        if not forward: tx, ty, n = -tx, -ty, (-n[0], -n[1])
        return [(p[0] + w * (math.cos(t) * n[0] + math.sin(t) * tx), p[1] + w * (math.cos(t) * n[1] + math.sin(t) * ty))
                for t in [k * math.pi / 10 for k in range(1, 10)]]
    pts_ = left + cap(len(mid) - 1, True) + right[::-1] + cap(0, False)
    d = 'M' + ' L'.join('%.1f %.1f' % p for p in pts_) + 'Z'
    return d, mid, end

def streaks(mid, end):
    """kasure: thin gaps where a flicked stroke's brush runs dry"""
    if end != 'harai': return []
    out = []
    for off, start in ((0.3, 0.9), (-0.15, 0.93)):
        seg = [(p[0] + n[0] * w * off * 2, p[1] + n[1] * w * off * 2) for p, n, w, u in mid if u >= start and u <= 0.97]
        if len(seg) > 2: out.append('M' + ' L'.join('%.1f %.1f' % q for q in seg))
    return out

# ---- the kana, each in a 100 x 100 box
def hi():           # ひ: down from the top left, round the bowl, up to the right, then a flick down-right
    return [stroke([(19, 25), (26, 26.5), (25, 33), (20, 46), (18, 61), (23, 74), (34, 82), (47, 80), (56, 70), (62, 54),
                    (66, 38), (69, 27), (73, 37), (80, 49), (90, 58)], 11.0, 'harai', 0.3, 0.9)]
def yo_small():     # ょ: a short bar, then the stem down into its loop and a tail to the right
    return [stroke([(49, 61), (59, 59.5), (67, 58.5)], 7.6, 'tome', 1.1),
            stroke([(46, 44), (47, 59), (47, 76), (45, 86), (38, 90), (32, 87), (34, 81), (44, 79), (57, 82), (68, 88), (78, 93)],
                   8.0, 'harai', 2.0)]
def ko():           # こ: the upper stroke with its hook back down-left, the lower one sweeping right
    return [stroke([(27, 31), (45, 28.5), (61, 27.5), (70, 29.5), (66, 36)], 10.0, 'hane', 0.7),
            stroke([(25, 57), (25, 68), (32, 77), (48, 80), (66, 78), (83, 72)], 10.5, 'harai', 1.6)]

# ---- システム, brushed as the kana
def shi():          # シ: two dots, then the long stroke rising from the lower left
    return [stroke([(21, 21), (27, 25), (33, 31)], 9.5, 'tome', 0.2),
            stroke([(16, 43), (23, 47), (30, 53)], 9.5, 'tome', 1.0),
            stroke([(22, 84), (36, 76), (52, 62), (66, 46), (82, 26)], 10.5, 'harai', 1.7, 0.7)]
def su():           # ス: across, then down to the left; the short stroke out to the right
    return [stroke([(22, 24), (45, 22), (68, 21), (66, 30), (56, 47), (42, 64), (24, 82)], 10.5, 'harai', 0.5, 0.78),
            stroke([(52, 56), (63, 64), (74, 73), (82, 80)], 10.0, 'tome', 1.3)]
def te():           # テ: two bars, then the stroke down to the left
    return [stroke([(30, 19), (48, 17.5), (67, 17)], 9.5, 'tome', 0.4),
            stroke([(18, 41), (48, 39), (82, 38)], 10.0, 'tome', 1.2),
            stroke([(50, 41), (50, 55), (45, 68), (36, 78), (25, 86)], 10.5, 'harai', 2.1, 0.7)]
def mu():           # ム: down to the left and along the bottom; the short stroke at the right
    return [stroke([(48, 17), (42, 34), (34, 52), (25, 70), (21, 79), (38, 78), (58, 76), (77, 73)], 10.5, 'tome', 0.9),
            stroke([(63, 55), (71, 64), (78, 73), (83, 81)], 10.0, 'tome', 1.8)]

def knob(cx, cy, r):
    """the handakuten: a knob - its body and skirt carved out, its pointer left in ink, seven LED ticks round it"""
    cut = ['<circle cx="%.1f" cy="%.1f" r="%.1f"/>' % (cx, cy, r)]
    keep = []
    a = math.radians(-50)                                   # the pointer, at about ten o'clock-to-two
    keep.append('<path d="M%.1f %.1f L%.1f %.1f" stroke-width="%.1f" stroke-linecap="round"/>' %
                (cx + math.sin(a) * r * 0.15, cy - math.cos(a) * r * 0.15, cx + math.sin(a) * r * 0.78, cy - math.cos(a) * r * 0.78, r * 0.28))
    keep.append('<circle cx="%.1f" cy="%.1f" r="%.1f" fill="none" stroke-width="%.1f"/>' % (cx, cy, r * 0.82, r * 0.12))
    for k in range(7):                                      # the ticks, 270 degrees round
        t = math.radians(-135 + k * 45)
        cut.append('<circle cx="%.1f" cy="%.1f" r="%.1f"/>' % (cx + math.sin(t) * r * 1.42, cy - math.cos(t) * r * 1.42, r * 0.13))
    return cut, keep

def glyphs(spec):
    """spec: [(kana function, x, y, scale)] -> carved shapes, dry-brush streaks (as svg)"""
    cut, keep = [], []
    for fn, x, y, s in spec:
        g = '<g transform="translate(%.1f %.1f) scale(%.3f)">' % (x, y, s)
        cut.append(g + ''.join('<path d="%s"/>' % d for d, m, e in fn()) + '</g>')
        st = sum((streaks(m, e) for d, m, e in fn()), [])
        if st: keep.append(g + ''.join('<path d="%s" fill="none" stroke-width="0.9" stroke-linecap="round"/>' % q for q in st) + '</g>')
    return cut, keep

# ---- SYSTEM: monoline capitals drawn here (cap height 1)
LET = {
 'S': (0.78, 'M0.74 0.15 C0.66 0.05 0.53 0 0.4 0 C0.2 0 0.07 0.11 0.07 0.26 C0.07 0.43 0.23 0.47 0.41 0.51 C0.61 0.55 0.76 0.61 0.76 0.76 C0.76 0.91 0.62 1 0.41 1 C0.26 1 0.13 0.94 0.04 0.83'),
 'Y': (0.84, 'M0 0 L0.42 0.54 L0.84 0 M0.42 0.54 L0.42 1'),
 'T': (0.78, 'M0 0 L0.78 0 M0.39 0 L0.39 1'),
 'E': (0.64, 'M0.64 0 L0.04 0 L0.04 1 L0.64 1 M0.04 0.5 L0.54 0.5'),
 'M': (0.92, 'M0.04 1 L0.04 0 L0.46 0.66 L0.88 0 L0.88 1'),
}
def word(text, x, y, h, track=0.34):
    """the letters' paths at cap height h, from (x, y) (the coordinates scaled, so the line keeps its width)"""
    out, cx = [], x
    for ch in text:
        w, d = LET[ch]
        toks, k, res = d.replace('M', ' M ').replace('L', ' L ').replace('C', ' C ').split(), 0, []
        for t in toks:
            if t in 'MLC': res.append(t); continue
            v = float(t); res.append('%.2f' % (cx + v * h if k % 2 == 0 else y + v * h)); k += 1
        out.append('<path d="%s"/>' % ' '.join(res))
        cx += (w + track) * h
    return out, cx - track * h

def defs(stamped, uid):
    if not stamped: return ''
    return ('<defs><filter id="ink%s" x="-5%%" y="-5%%" width="110%%" height="110%%">'
            '<feTurbulence type="fractalNoise" baseFrequency="0.7" numOctaves="2" seed="7" result="n"/>'
            '<feDisplacementMap in="SourceGraphic" in2="n" scale="2.6" xChannelSelector="R" yChannelSelector="G" result="d"/>'
            '<feTurbulence type="fractalNoise" baseFrequency="1.1" numOctaves="1" seed="3" result="s"/>'
            '<feColorMatrix in="s" type="matrix" values="0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  0 0 0 -16 12.2" result="holes"/>'
            '<feComposite in="d" in2="holes" operator="in"/></filter></defs>') % uid

def seal(shape, cuts, keeps, uid, stamped):
    """the vermilion seal with the kana carved out (a mask), the dry-brush streaks and the pointer left in ink"""
    m = ('<mask id="carve%s" maskUnits="userSpaceOnUse"><g fill="#fff">%s</g><g fill="#000">%s</g>'
         '<g fill="#fff" stroke="#fff">%s</g></mask>') % (uid, shape, ''.join(cuts), ''.join(keeps))
    f = ' filter="url(#ink%s)"' % uid if stamped else ''
    return m + '<g%s><g mask="url(#carve%s)" fill="%s">%s</g></g>' % (f, uid, VERMILION, shape)

def vertical_logo(stamped):
    """the seal standing: ぴょこ down the right column, システム down the left, read right to left"""
    big, small = 0.95, 0.6
    cut, keep = glyphs([(hi, 112, 10, big), (yo_small, 122, 70, 0.9), (ko, 112, 162, big),
                        (shi, 20, 22, small), (su, 20, 84, small), (te, 20, 146, small), (mu, 20, 208, small)])
    kc, kk = knob(195, 22, 8.2)
    shape = ('<path d="M14 3 C70 1 150 4 206 2 C214 2 219 7 219 15 C221 100 218 190 219 262 C219 270 214 275 206 275 '
             'C150 277 70 274 14 276 C6 276 2 271 2 263 C1 190 3 90 2 15 C2 7 6 3 14 3Z"/>')
    rule = '<path d="M98 26 C97 110 99 190 98 250" fill="none" stroke="#000" stroke-width="1.6"/>'   # between the columns
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 222 279" role="img" aria-label="ぴょこシステム">'
            '<title>ぴょこシステム</title>' + defs(stamped, 'V') + seal(shape, cut + kc + [rule], keep + kk, 'V', stamped) + '</svg>')

def round_logo(stamped):
    cut, keep = glyphs([(hi, 20, 50, 0.6), (yo_small, 70, 50, 0.6), (ko, 112, 50, 0.6)])
    kc, kk = knob(68, 58, 6.2)
    w, end = word('SYSTEM', 0, 0, 13)
    sx = 100 - end / 2
    sys_ = ['<g transform="translate(%.1f 128)" fill="none" stroke="#000" stroke-width="2.6" stroke-linejoin="miter" stroke-linecap="butt">%s</g>' % (sx, ''.join(w))]
    shape = '<path d="M100 6 C152 5 194 46 194 99 C195 152 153 194 100 194 C47 195 6 153 6 100 C5 48 47 6 100 6Z"/>'
    ring = '<circle cx="100" cy="100" r="86" fill="none" stroke-width="2.2"/>'
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 200" role="img" aria-label="ぴょこ System">'
            '<title>ぴょこ System</title>' + defs(stamped, 'R') +
            seal(shape, cut + kc + [ring.replace('fill="none"', 'fill="none" stroke="#000"')] + sys_, keep + kk, 'R', stamped) + '</svg>')

def horizontal_logo(stamped, ink=SUMI):
    cut, keep = glyphs([(hi, 8, 6, 1.0), (yo_small, 96, 6, 0.86), (ko, 160, 6, 1.0)])
    kc, kk = knob(92, 18, 8.5)
    shape = '<path d="M14 3 C90 1 190 4 258 2 C266 2 271 7 271 15 C272 50 270 85 271 98 C271 106 266 110 258 110 C180 112 90 109 14 111 C6 111 2 106 2 98 C1 70 3 40 2 15 C2 7 6 3 14 3Z"/>'
    w, end = word('SYSTEM', 300, 37, 38)
    word_svg = '<g fill="none" stroke="%s" stroke-width="5.4" stroke-linejoin="miter" stroke-linecap="butt">%s</g>' % (ink, ''.join(w))
    rule = '<path d="M300 92 L%.1f 92" stroke="%s" stroke-width="2.2"/>' % (end, VERMILION)
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d 114" role="img" aria-label="ぴょこ System">' % (int(end) + 8) +
            '<title>ぴょこ System</title>' + defs(stamped, 'H') + seal(shape, cut + kc, keep + kk, 'H', stamped) + word_svg + rule + '</svg>')

here = os.path.dirname(os.path.abspath(__file__))
for name, fn in (('round', round_logo), ('horizontal', horizontal_logo), ('vertical', vertical_logo)):
    for stamped, suffix in ((True, ''), (False, '-flat')):
        with open(os.path.join(here, 'pyoko-system-%s%s.svg' % (name, suffix)), 'w') as f:
            f.write(fn(stamped))
for stamped, suffix in ((True, ''), (False, '-flat')):        # on dark grounds: SYSTEM in paper
    with open(os.path.join(here, 'pyoko-system-horizontal-dark%s.svg' % suffix), 'w') as f:
        f.write(horizontal_logo(stamped, PAPER))
print('written to', here)
