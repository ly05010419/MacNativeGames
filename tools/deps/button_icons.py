"""Button icons for the open-source shared fonts (open_fonts.py): the characters U+E000-U+E1FF of the sixth shared font,
where a console keeps its controller pictures. Text of the games names them by number ("press <U+E0E0>").

Noto has no such characters, so until 2026-12-16 a game whose player gave no firmware fonts showed no button icons, and
Mario Kart 8 Deluxe ended a second after its start: it looks U+E06B up (its stand-in for a missing character) and uses the
answer without a check (the website's reports 434-439).

Every picture here is drawn by this file: rings, discs, rounded boxes, crosses and triangles, with Noto Sans letters in
them. Nothing is taken from a console's font. A number without a drawing gets an empty box, so that every lookup in the
range finds a character. Needs fontTools (its own environment: open_fonts.py _fonttools_python).
"""
import math

FIRST, LAST = 0xE000, 0xE1FF
ADVANCE = 1000                     # units of a 1000-unit em; other fonts are scaled
CENTRE = (500, 370)                # the middle of a capital letter's height, where the icons sit in a line of text
RADIUS = 440
LINE = 66
UP, DOWN, LEFT, RIGHT = 'udlr'


def _codes(table):
    return {code: drawing for codes, drawing in table for code in codes}


def _letters(start, names, filled=False):
    return [((start + i,), ('round', name, filled)) for i, name in enumerate(names)]


def _boxes(start, names, filled=False):
    return [((start + i,), ('box', name, filled)) for i, name in enumerate(names)]


# what each number means; ('round' | 'box', letters, filled), ('cross', arms marked, filled), ('dots', dots filled),
# ('stick', letter, pressed, filled), ('triangle', direction, filled), ('arrow', directions), ('sign', '+' | '-')
DRAWINGS = _codes([
    *_letters(0xE000, 'ABXY'), *_boxes(0xE004, ('L', 'R')), ((0xE006, 0xE041, 0xE0D0), ('cross', '', False)),
    ((0xE010, 0xE141), ('box', '!', False)), ((0xE011, 0xE06B), ('box', '?', True)),
    ((0xE019, 0xE090, 0xE146), ('arrow', RIGHT)), ((0xE01A, 0xE091, 0xE145), ('arrow', LEFT)),
    ((0xE01B, 0xE092, 0xE143), ('arrow', UP)), ((0xE01C, 0xE093, 0xE144), ('arrow', DOWN)),
    *_boxes(0xE029, 'ABCD'),
    ((0xE042,), ('round', 'A', False)), ((0xE043,), ('box', 'B', False)), ((0xE045, 0xE0B3), ('round', '+', False)),
    ((0xE046, 0xE0B4), ('round', '-', False)), *_letters(0xE047, '12'), ((0xE04A,), ('round', 'C', False)),
    ((0xE04B,), ('box', 'Z', False)), *_letters(0xE04C, 'abxy'),
    ((0xE049, 0xE077, 0xE080, 0xE0C0), ('stick', '', False, False)), ((0xE050, 0xE081, 0xE0C1), ('stick', 'L', False, False)),
    ((0xE051, 0xE082, 0xE0C2), ('stick', 'R', False, False)),
    *_boxes(0xE052, ('L', 'R', 'ZL', 'ZR')), *_boxes(0xE083, ('L', 'R', 'ZL', 'ZR')), ((0xE089,), ('box', 'TV', False)),
    *[((0xE079 + i,), ('cross', arms, False)) for i, arms in enumerate((UP, DOWN, LEFT, RIGHT, UP + DOWN, LEFT + RIGHT))],
    ((0xE08A, 0xE0C4), ('stick', 'L', True, False)), ((0xE08B, 0xE0C5), ('stick', 'R', True, False)),
    ((0xE0C3,), ('stick', '', True, False)), ((0xE08C,), ('arrow', LEFT + RIGHT)), ((0xE08D,), ('arrow', UP + DOWN)),
    *_letters(0xE0A0, 'ABXY'), *_boxes(0xE0A4, ('L', 'R', 'ZL', 'ZR', 'SL', 'SR')),
    *[((0xE0AA + i,), ('dots', dots)) for i, dots in enumerate(('', RIGHT, DOWN, UP, LEFT))],
    *[((0xE0AF + i,), ('triangle', way, False)) for i, way in enumerate((UP, DOWN, LEFT, RIGHT))],
    ((0xE0B5, 0xE0F1), ('sign', '+')), ((0xE0B6, 0xE0F2), ('sign', '-')),
    ((0xE0BA,), ('capture', False)), ((0xE0F5,), ('capture', True)),
    ((0xE044, 0xE073, 0xE0B9), ('home', False)), ((0xE0F4,), ('home', True)),
    *[((0xE0CA + i,), ('dots', dots)) for i, dots in enumerate((RIGHT + DOWN, LEFT + RIGHT, UP + RIGHT, LEFT + DOWN, UP + DOWN, UP + LEFT))],
    *[((0xE0D1 + i,), ('cross', arms, False)) for i, arms in enumerate((UP, DOWN, LEFT, RIGHT, UP + DOWN, LEFT + RIGHT))],
    *_letters(0xE0E0, 'ABXY', True), *_boxes(0xE0E4, ('L', 'R', 'ZL', 'ZR', 'SL', 'SR'), True),
    ((0xE0EA,), ('dots', UP + DOWN + LEFT + RIGHT)),
    *[((0xE0EB + i,), ('triangle', way, True)) for i, way in enumerate((UP, DOWN, LEFT, RIGHT))],
    ((0xE0EF,), ('round', '+', True)), ((0xE0F0,), ('round', '-', True)),
    ((0xE100,), ('stick', '', False, True)), ((0xE101,), ('stick', 'L', False, True)), ((0xE102,), ('stick', 'R', False, True)),
    ((0xE103,), ('stick', '', True, True)), ((0xE104,), ('stick', 'L', True, True)), ((0xE105,), ('stick', 'R', True, True)),
    ((0xE110,), ('cross', '', True)),
    *[((0xE111 + i,), ('cross', arms, True)) for i, arms in enumerate((UP, DOWN, LEFT, RIGHT, UP + DOWN, LEFT + RIGHT))],
    ((0xE140,), ('round', '!', False)), ((0xE142,), ('round', '?', False)), ((0xE14D,), ('round', 'i', False)),
    ((0xE150,), ('round', '!', True)), ((0xE151,), ('box', '!', True)), ((0xE152,), ('round', '?', True)),
    ((0xE153,), ('round', 'i', True)),
])
TURN = {UP: 0, RIGHT: 1, DOWN: 2, LEFT: 3}       # quarter turns clockwise from up


class Canvas:
    """Contours of one character. ink adds an area, cut takes one out of the area around it (the other direction: TrueType
    fills what its contours go round a number of times other than 0)."""

    def __init__(self, letters, scale):
        from fontTools.pens.ttGlyphPen import TTGlyphPen
        self.pen, self.letters, self.scale = TTGlyphPen(None), letters, scale

    def polygon(self, points, cut=False):
        area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
        if (area > 0) != cut:                      # ink runs clockwise (a negative area), a cut the other way
            points = points[::-1]
        points = [(round(x * self.scale), round(y * self.scale)) for x, y in points]
        self.pen.moveTo(points[0])
        for point in points[1:]:
            self.pen.lineTo(point)
        self.pen.closePath()

    def circle(self, x, y, radius, cut=False, steps=8):
        outer, way = radius / math.cos(math.pi / steps), 1 if cut else -1
        at = lambda r, i: (round((x + r * math.cos(way * i * math.pi / steps)) * self.scale),
                           round((y + r * math.sin(way * i * math.pi / steps)) * self.scale))
        self.pen.moveTo(at(radius, 0))
        for i in range(steps):
            self.pen.qCurveTo(at(outer, 2 * i + 1), at(radius, 2 * i + 2))
        self.pen.closePath()

    def rectangle(self, left, bottom, right, top, cut=False):
        self.polygon([(left, bottom), (left, top), (right, top), (right, bottom)], cut)

    def rounded(self, left, bottom, right, top, corner, cut=False):
        points = []
        for x, y, start in ((right - corner, top - corner, 0), (left + corner, top - corner, 1),
                            (left + corner, bottom + corner, 2), (right - corner, bottom + corner, 3)):
            points += [(x + corner * math.cos((start + i / 5) * math.pi / 2),
                        y + corner * math.sin((start + i / 5) * math.pi / 2)) for i in range(6)]
        self.polygon(points, cut)

    def turned(self, points, way, cut=False):
        """points drawn for up, turned about the icon's middle to point `way`."""
        for _ in range(TURN[way]):
            points = [(CENTRE[0] + y - CENTRE[1], CENTRE[1] - (x - CENTRE[0])) for x, y in points]
        self.polygon(points, cut)

    def sign(self, sign, x, y, reach, thick, cut=False):
        half = thick / 2
        if sign == '-':
            self.rectangle(x - reach, y - half, x + reach, y + half, cut)
        else:
            self.polygon([(x - half, y - reach), (x - half, y - half), (x - reach, y - half), (x - reach, y + half),
                          (x - half, y + half), (x - half, y + reach), (x + half, y + reach), (x + half, y + half),
                          (x + reach, y + half), (x + reach, y - half), (x + half, y - half), (x + half, y - reach)], cut)

    def text(self, text, x, y, height, width, cut=False):
        """Noto Sans letters in a box of height and width around (x, y)."""
        from fontTools.pens.reverseContourPen import ReverseContourPen
        from fontTools.pens.transformPen import TransformPen
        if text in '+-' and text:
            return self.sign(text, x, y, height / 2, LINE * 1.2, cut)
        glyphs, bounds, at = [], [], 0
        for char in text:
            name, box, advance = self.letters.glyph(char)
            glyphs.append((name, at))
            bounds.append((at + box[0], box[1], at + box[2], box[3]))
            at += advance
        left, right = min(b[0] for b in bounds), max(b[2] for b in bounds)
        bottom, top = min(b[1] for b in bounds), max(b[3] for b in bounds)
        size = min(height / (top - bottom), width / (right - left))
        pen = ReverseContourPen(self.pen) if cut else self.pen
        for name, offset in glyphs:
            move = (size * self.scale, 0, 0, size * self.scale, (x + size * (offset - (left + right) / 2)) * self.scale,
                    (y - size * (bottom + top) / 2) * self.scale)
            self.letters.glyphs[name].draw(TransformPen(pen, move))


class Letters:
    """The outlines the icons' letters come from (the Noto Sans of the first shared font)."""

    def __init__(self, font):
        self.font, self.glyphs, self.names = font, font.getGlyphSet(), font.getBestCmap()

    def glyph(self, char):
        from fontTools.pens.boundsPen import BoundsPen
        name = self.names[ord(char)]
        pen = BoundsPen(self.glyphs)
        self.glyphs[name].draw(pen)
        return name, pen.bounds, self.glyphs[name].width


def _round(c, text, filled):
    x, y = CENTRE
    c.circle(x, y, RADIUS)
    if not filled:
        c.circle(x, y, RADIUS - LINE, cut=True)
    c.text(text, x, y, 460, 460, cut=filled)


def _box(c, text, filled):
    x, y = CENTRE
    c.rounded(x - RADIUS, y - 340, x + RADIUS, y + 340, 130)
    if not filled:
        c.rounded(x - RADIUS + LINE, y - 340 + LINE, x + RADIUS - LINE, y + 340 - LINE, 130 - LINE, cut=True)
    c.text(text, x, y, 420, 640, cut=filled)


def _cross(c, arms, filled):
    x, y = CENTRE
    c.sign('+', x, y, RADIUS, 300)
    if not filled:
        c.sign('+', x, y, RADIUS - LINE, 300 - 2 * LINE, cut=True)
    for way in arms:
        c.turned([(x - 70, y + 210), (x, y + 330), (x + 70, y + 210)], way, cut=filled)


def _dots(c, filled):
    x, y = CENTRE
    for way, (dx, dy) in {UP: (0, 270), DOWN: (0, -270), LEFT: (-270, 0), RIGHT: (270, 0)}.items():
        c.circle(x + dx, y + dy, 150)
        if way not in filled:
            c.circle(x + dx, y + dy, 150 - LINE * .8, cut=True)


def _stick(c, text, pressed, filled):
    x, y = CENTRE
    low = 90 if pressed else 0
    c.circle(x, y - low, RADIUS - low)
    if not filled:
        c.circle(x, y - low, RADIUS - low - LINE * .7, cut=True)
        c.circle(x, y - low, RADIUS - low - LINE * 1.5)
    c.circle(x, y - low, RADIUS - low - LINE * 2.1, cut=True)
    if text:
        c.text(text, x, y - low, 330 - low, 330)
    if pressed:
        c.polygon([(x - 130, y + RADIUS + 10), (x + 130, y + RADIUS + 10), (x, y + RADIUS - 120)])


def _triangle(c, way, filled):
    x, y = CENTRE
    c.circle(x, y, RADIUS)
    if not filled:
        c.circle(x, y, RADIUS - LINE, cut=True)
    c.turned([(x - 190, y - 120), (x, y + 210), (x + 190, y - 120)], way, cut=filled)


def _arrow(c, ways):
    x, y = CENTRE
    if len(ways) == 1:
        c.turned([(x - 60, y - 380), (x - 60, y + 60), (x - 220, y + 60), (x, y + 380), (x + 220, y + 60), (x + 60, y + 60),
                  (x + 60, y - 380)], ways)
    else:
        c.turned([(x - 60, y - 160), (x - 60, y + 160), (x - 200, y + 160), (x, y + 420), (x + 200, y + 160), (x + 60, y + 160),
                  (x + 60, y - 160), (x + 200, y - 160), (x, y - 420), (x - 200, y - 160)], ways[0])


def _capture(c, filled):
    x, y = CENTRE
    c.rectangle(x - 370, y - 370, x + 370, y + 370)
    if filled:
        c.circle(x, y, 220, cut=True)
        c.circle(x, y, 160)
    else:
        c.rectangle(x - 370 + LINE, y - 370 + LINE, x + 370 - LINE, y + 370 - LINE, cut=True)
        c.circle(x, y, 220)
        c.circle(x, y, 220 - LINE, cut=True)


def _home(c, filled):
    x, y = CENTRE
    c.circle(x, y, RADIUS)
    if not filled:
        c.circle(x, y, RADIUS - LINE, cut=True)
    c.polygon([(x - 170, y - 200), (x - 170, y + 10), (x - 260, y + 10), (x, y + 240), (x + 260, y + 10), (x + 170, y + 10),
               (x + 170, y - 200), (x + 55, y - 200), (x + 55, y - 40), (x - 55, y - 40), (x - 55, y - 200)], cut=filled)


def _empty(c):
    x, y = CENTRE
    c.rectangle(x - 360, y - 360, x + 360, y + 360)
    c.rectangle(x - 360 + 50, y - 360 + 50, x + 360 - 50, y + 360 - 50, cut=True)


DRAW = {'round': _round, 'box': _box, 'cross': _cross, 'dots': _dots, 'stick': _stick, 'triangle': _triangle,
        'arrow': _arrow, 'capture': _capture, 'home': _home,
        'sign': lambda c, sign: c.sign(sign, *CENTRE, RADIUS - 60, 150)}


def add(font, letters):
    """Put the icons into font (a static TrueType TTFont) at U+E000-U+E1FF, with the letters of another TTFont. Every
    number of the range is there afterwards; one the font already has keeps its own picture."""
    source, scale = Letters(letters), font['head'].unitsPerEm / 1000
    em = letters['head'].unitsPerEm
    if em != 1000:
        raise ValueError(f'the letters font has {em} units per em, expected 1000')
    have, order = font.getBestCmap(), list(font.getGlyphOrder())
    added = {}

    def glyph(name, draw, *how):
        canvas = Canvas(source, scale)
        draw(canvas, *how)
        order.append(name)
        font['glyf'].glyphs[name] = canvas.pen.glyph()
        font['hmtx'].metrics[name] = (round(ADVANCE * scale), 0)
        if 'vmtx' in font:
            font['vmtx'].metrics[name] = (font['head'].unitsPerEm, 0)
    for code in range(FIRST, LAST + 1):
        if code in have:
            continue
        drawing = DRAWINGS.get(code)
        name = 'icon.empty' if drawing is None else 'icon.' + '.'.join(str(part) for part in drawing)
        if name not in added.values():
            glyph(name, *((_empty,) if drawing is None else (DRAW[drawing[0]], *drawing[1:])))
        added[code] = name
    font.setGlyphOrder(order)
    font['glyf'].glyphOrder = order
    for name in set(added.values()):
        box = font['glyf'][name]
        box.recalcBounds(font['glyf'])
        font['hmtx'].metrics[name] = (round(ADVANCE * scale), box.xMin)
    for table in font['cmap'].tables:
        if table.isUnicode() and table.format != 14:
            table.cmap.update(added)
    return added
