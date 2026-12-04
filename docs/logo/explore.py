#!/usr/bin/env python3
# explore.py - other directions for the ぴょこシステム mark, after Japanese product and marketing graphics of the 70s, 80s
# and 90s: the same kana paths as make_logo.py drawn monoline (rounded, even), dressed as each era would have.
#   python3 docs/logo/explore.py  ->  docs/logo/explore/*.svg
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_logo as M
from PIL import Image, ImageDraw

M.MODE = 'mono'

def kana(spec, mono=1.0):
    """[(kana function, x, y, scale)] -> path data (each glyph's strokes, placed)"""
    M.MONO = mono
    out = []
    for fn, x, y, s in spec:
        for d, mid, end in fn():
            out.append('<path transform="translate(%.1f %.1f) scale(%.3f)" d="%s"/>' % (x, y, s, d))
    return ''.join(out)

def ring(cx, cy, r, w, colour):
    return '<circle cx="%.1f" cy="%.1f" r="%.1f" fill="none" stroke="%s" stroke-width="%.1f"/>' % (cx, cy, r, colour, w)

def word(text, x, y, h, colour, width, track=0.34):
    w, end = M.word(text, x, y, h, track)
    return '<g fill="none" stroke="%s" stroke-width="%.1f" stroke-linecap="square">%s</g>' % (colour, width, ''.join(w)), end

PYOKO = lambda x, y, s: [(M.hi, x, y, s), (M.yo_small, x + 78 * s, y, s * 0.86), (M.ko, x + 140 * s, y, s)]
SYSTEMU = lambda x, y, s: [(M.shi, x, y, s), (M.su, x + 92 * s, y, s), (M.te, x + 184 * s, y, s), (M.mu, x + 276 * s, y, s)]
def svg(w, h, body, label='ぴょこシステム'):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" role="img" aria-label="%s"><title>%s</title>%s</svg>'
            % (w, h, label, label, body))

# ---- 70s: a product box's stripes - brown rounded kana, three warm stripes sweeping up at the right
def seventies_stripes():
    brown, cols = '#4A2C1D', ['#C8402C', '#E8742A', '#E8B23A']
    body = '<rect width="560" height="260" rx="18" fill="#F3E6CC"/>'
    for k, c in enumerate(cols):
        y = 176 + k * 16
        body += ('<path d="M-10 %d L420 %d C465 %d 485 %d 505 %d L580 %d" fill="none" stroke="%s" stroke-width="12"/>'
                 % (y, y, y, y - 40 - k * 6, y - 92 - k * 10, y - 150 - k * 12, c))
    body += '<g fill="%s">%s</g>' % (brown, kana(PYOKO(40, 20, 1.25), 1.25))
    body += ring(147, 40, 9, 5, brown)
    body += '<g fill="%s">%s</g>' % (brown, kana(SYSTEMU(46, 128, 0.36), 1.1))
    return svg(560, 260, body)

# ---- 70s: a sunburst badge - rays round a cream disc, the kana in brown
def seventies_sunburst():
    c, r0 = (160, 160), 150
    body = ''
    for k in range(32):
        a0, a1 = k * math.pi / 16, (k + 1) * math.pi / 16
        body += '<path d="M160 160 L%.1f %.1f L%.1f %.1f Z" fill="%s"/>' % (160 + r0 * math.cos(a0), 160 + r0 * math.sin(a0),
                                                                          160 + r0 * math.cos(a1), 160 + r0 * math.sin(a1), '#E0412E' if k % 2 else '#F08A2C')
    body = '<clipPath id="sb"><circle cx="160" cy="160" r="150"/></clipPath><g clip-path="url(#sb)">' + body + '</g>'
    body += '<circle cx="160" cy="160" r="104" fill="#F6ECD6" stroke="#4A2C1D" stroke-width="6"/>'
    body += '<circle cx="160" cy="160" r="94" fill="none" stroke="#E0412E" stroke-width="2"/>'
    body += '<g fill="#4A2C1D">%s</g>' % kana(PYOKO(76, 92, 0.72), 1.3)
    body += ring(140, 104, 5.5, 3.2, '#4A2C1D')
    body += '<g fill="#E0412E">%s</g>' % kana(SYSTEMU(98, 172, 0.34), 1.15)
    return svg(320, 320, body)

# ---- 80s: hi-tech - slanted kana in a sunset gradient, cut by widening horizontal stripes, on navy
def eighties_chrome():
    navy = '#121A33'
    body = ('<defs><linearGradient id="g80" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#FFE45C"/>'
            '<stop offset=".5" stop-color="#FF8A1F"/><stop offset="1" stop-color="#E8306A"/></linearGradient></defs>')
    body += '<rect width="600" height="240" fill="%s"/>' % navy
    body += '<g transform="skewX(-12) translate(36 0)"><g fill="url(#g80)">%s</g>%s' % (kana(PYOKO(40, 22, 1.2), 1.35), ring(148, 42, 8.5, 5, '#FFD54A'))
    for k in range(5):                                   # the cuts, wider towards the bottom
        y = 92 + k * 15
        body += '<rect x="0" y="%d" width="640" height="%.1f" fill="%s"/>' % (y, 1.5 + k * 1.3, navy)
    body += '</g>'
    w, end = word('SYSTEM', 360, 96, 30, '#55E0F0', 4.2, 0.5)
    body += w + '<path d="M360 140 L%.1f 140" stroke="#55E0F0" stroke-width="2"/>' % end
    body += '<g fill="#F2F2F2">%s</g>' % kana(SYSTEMU(362, 156, 0.27), 1.1)
    return svg(600, 240, body)

# ---- 80s: city pop - a pastel sky, a sliced sun, the kana in white over the sea
def eighties_citypop():
    body = ('<defs><linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#7FD6E0"/>'
            '<stop offset="1" stop-color="#F9B3CF"/></linearGradient><linearGradient id="sun" x1="0" y1="0" x2="0" y2="1">'
            '<stop offset="0" stop-color="#FFE27A"/><stop offset="1" stop-color="#FF7A59"/></linearGradient>'
            '<clipPath id="cp"><rect width="360" height="360" rx="36"/></clipPath></defs><g clip-path="url(#cp)">')
    body += '<rect width="360" height="360" fill="url(#sky)"/>'
    body += '<mask id="slices"><circle cx="180" cy="190" r="96" fill="#fff"/>'
    for k in range(6):                                   # the sun sliced, wider towards the horizon
        y = 200 + k * 14
        body += '<rect x="60" y="%d" width="240" height="%.1f" fill="#000"/>' % (y, 2 + k * 1.6)
    body += '</mask><circle cx="180" cy="190" r="96" fill="url(#sun)" mask="url(#slices)"/>'
    body += '<rect y="262" width="360" height="98" fill="#2E9DB8"/>'
    for k in range(4):
        body += '<path d="M%d %d L%d %d" stroke="#FFE27A" stroke-opacity=".6" stroke-width="2.5"/>' % (120 + k * 14, 316 + k * 10, 240 - k * 14, 316 + k * 10)
    body += '</g><g fill="#FFFFFF">%s</g>' % kana(PYOKO(60, 104, 0.95), 1.3)
    body += ring(144, 120, 7, 4.2, '#FFFFFF')
    body += '<g fill="#FFFFFF">%s</g>' % kana(SYSTEMU(116, 272, 0.3), 1.15)
    return svg(360, 360, body)

# ---- 90s: a risograph sticker - pink and blue printed a little out of register on cream, small tech marks
def nineties_riso():
    body = '<rect x="4" y="4" width="552" height="232" rx="28" fill="#FBF6EA" stroke="#1D1D1B" stroke-width="3"/>'
    for colour, dx, dy in (('#0078BF', 6, 5), ('#FF48B0', 0, 0)):
        body += ('<g fill="%s" transform="translate(%d %d)">%s%s</g>'
                 % (colour, dx, dy, kana(PYOKO(36, 24, 1.15), 1.5), '<circle cx="138" cy="42" r="8.5" fill="none" stroke="%s" stroke-width="5"/>' % colour))
    body += '<g fill="#1D1D1B">%s</g>' % kana(SYSTEMU(372, 46, 0.38), 1.2)
    w, end = word('SYSTEM', 374, 150, 16, '#1D1D1B', 2.6, 0.45)
    body += w
    for k in range(12):                                  # a dot rule
        body += '<circle cx="%d" cy="196" r="3" fill="%s"/>' % (378 + k * 13, '#FF48B0' if k % 3 == 0 else '#1D1D1B')
    body += '<rect x="34" y="196" width="40" height="14" fill="#0078BF"/><rect x="78" y="196" width="14" height="14" fill="#FF48B0"/>'
    return svg(560, 240, body)

# ---- 90s: an LCD - the kana as a dot matrix on a green liquid-crystal panel
def raster(spec, mono, w, h, cell):
    """the monoline kana drawn at a coarse grid; which cells they cover"""
    M.MONO = mono
    im = Image.new('L', (w, h), 0)
    dr = ImageDraw.Draw(im)
    for fn, x, y, s in spec:
        for d, mid, end in fn():
            pts = [tuple(map(float, q.split())) for q in d[1:-1].split(' L')]
            dr.polygon([((x + px * s) / cell, (y + py * s) / cell) for px, py in pts], fill=255)
    return im
def nineties_lcd():
    cell, W, H = 5, 560, 220
    spec = PYOKO(26, 24, 1.05) + SYSTEMU(290, 70, 0.58)
    im = raster(spec, 1.55, W // cell, H // cell, cell)
    ImageDraw.Draw(im).ellipse([(126 - 8) / cell, (40 - 8) / cell, (126 + 8) / cell, (40 + 8) / cell], outline=255, width=1)
    dots = []
    for j in range(H // cell):
        for i in range(W // cell):
            on = im.getpixel((i, j)) > 100
            dots.append('<rect x="%d" y="%d" width="%d" height="%d" rx="1.2" fill="%s"/>' % (i * cell + 1, j * cell + 1, cell - 2, cell - 2, '#203A16' if on else '#A7BE7A'))
    body = '<rect width="%d" height="%d" rx="16" fill="#3A3F44"/>' % (W + 40, H + 40)
    body += '<g transform="translate(20 20)"><rect width="%d" height="%d" fill="#B4C98A"/>%s</g>' % (W, H, ''.join(dots))

    return svg(W + 40, H + 40, body)

if __name__ == '__main__':
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'explore')
    os.makedirs(out, exist_ok=True)
    for name, fn in (('70s-stripes', seventies_stripes), ('70s-sunburst', seventies_sunburst), ('80s-chrome', eighties_chrome),
                     ('80s-citypop', eighties_citypop), ('90s-riso', nineties_riso), ('90s-lcd', nineties_lcd)):
        with open(os.path.join(out, 'pyoko-%s.svg' % name), 'w') as f:
            f.write(fn())
    print('written to', out)
