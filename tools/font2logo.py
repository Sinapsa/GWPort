"""Writes the launcher's wordmark as an SVG of M/L/Z polygons (the input of
tools/svg2h.py) from a TrueType font: the text's glyph outlines with their
curves flattened into short straight edges.

    py -3.11 tools/font2logo.py res/Audiowide-Regular.ttf "GENEWARS" res/gwlogo.svg [BOLD]

BOLD (em, default 0.03) grows every outline outward with mitred corners, so
the strokes are thicker than the font's. Needs fontTools and shapely
(py -3.11 -m pip install fonttools shapely). The wordmark is the
Audiowide font (SIL Open Font License, res/OFL-Audiowide.txt), not game art.
"""
import sys
from fontTools.ttLib import TTFont
from fontTools.pens.basePen import BasePen

FONT, TEXT, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
BOLD = float(sys.argv[4]) if len(sys.argv) > 4 else 0.03
UNITS = 100.0       # cap height in the SVG's units
STEPS = 8           # straight edges per curve segment
TRACK = 0.04        # extra letter spacing, in em


class Flatten(BasePen):
    """collects closed polylines; quadratic and cubic segments are flattened"""
    def __init__(self, glyphset, dx):
        super().__init__(glyphset)
        self.dx, self.loops, self.cur = dx, [], []

    def _moveTo(self, p):
        self.cur = [self._pt(p)]

    def _lineTo(self, p):
        self.cur.append(self._pt(p))

    def _qCurveToOne(self, p1, p2):
        p0 = self._getCurrentPoint()
        for i in range(1, STEPS + 1):
            t = i / STEPS
            x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
            y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
            self.cur.append(self._pt((x, y)))

    def _curveToOne(self, p1, p2, p3):
        p0 = self._getCurrentPoint()
        for i in range(1, STEPS + 1):
            t = i / STEPS
            u = 1 - t
            x = u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0]
            y = u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]
            self.cur.append(self._pt((x, y)))

    def _closePath(self):
        if len(self.cur) > 2:
            if self.cur[0] == self.cur[-1]:
                self.cur.pop()
            self.loops.append(self.cur)
        self.cur = []

    _endPath = _closePath

    def _pt(self, p):
        return (p[0] + self.dx, p[1])


font = TTFont(FONT)
gs = font.getGlyphSet()
cmap = font.getBestCmap()
upm = font["head"].unitsPerEm
cap = getattr(font["OS/2"], "sCapHeight", 0) or upm * 0.7
hmtx = font["hmtx"]
loops, x = [], 0.0
for ch in TEXT:
    name = cmap[ord(ch)]
    pen = Flatten(gs, x)
    gs[name].draw(pen)
    loops += pen.loops
    x += hmtx[name][0] + TRACK * upm

# thicker strokes: the even-odd region of the outlines, grown by BOLD em
if BOLD > 0:
    from shapely.geometry import Polygon
    from shapely.ops import unary_union
    region = None
    for l in loops:
        p = Polygon(l).buffer(0)
        region = p if region is None else region.symmetric_difference(p)
    region = region.buffer(BOLD * upm, join_style="mitre", mitre_limit=4.0)
    region = unary_union(region)
    loops = []
    for poly in getattr(region, "geoms", [region]):
        loops.append(list(poly.exterior.coords)[:-1])
        for hole in poly.interiors:
            loops.append(list(hole.coords)[:-1])

# fit: scale to UNITS cap height, flip y, move to a 1-unit margin
xs = [p[0] for l in loops for p in l]
ys = [p[1] for l in loops for p in l]
k = UNITS / cap
x0, y1 = min(xs), max(ys)
w = (max(xs) - x0) * k + 2
h = (y1 - min(ys)) * k + 2
d = []
for l in loops:
    pts = [((px - x0) * k + 1, (y1 - py) * k + 1) for px, py in l]
    d.append("M" + " L".join("%.1f,%.1f" % p for p in pts) + " Z")
svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %.1f %.1f">\n'
       '  <!-- "%s" in Audiowide (SIL OFL 1.1), by tools/font2logo.py. -->\n'
       '  <path fill="#1430B2" stroke="#9EE3FF" stroke-width="1.5" fill-rule="evenodd"\n'
       '     d="%s"/>\n</svg>\n') % (w, h, TEXT, " ".join(d))
open(OUT, "w", encoding="utf-8", newline="\n").write(svg)
print("%d loops, %d points, %.1f x %.1f" % (len(loops), sum(len(l) for l in loops), w, h))
