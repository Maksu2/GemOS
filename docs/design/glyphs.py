"""Letters the way GemOS will get them: rasterised once on the host. Height is
fitted to whole pixels, width is left alone, and every letter exists in a few
sideways positions, so the spacing stays the designer's."""
import freetype as ft, uharfbuzz as hb, os
from ctypes import byref
from freetype.raw import FT_Outline_Translate
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
HERE = os.path.dirname(os.path.abspath(__file__))
CH = ''.join(map(chr, range(32, 127))) + 'ĄĆĘŁŃÓŚŹŻąćęłńóśźż' + '…–„”·•×'
_c = {}
def files(fam, wght):
    """latin and latin-ext as plain ttf at one weight"""
    if fam.startswith('/'): return [fam]
    out = []; fam, _, style = fam.partition(':'); style = style or 'normal'
    for part in ('latin', 'latin-ext'):
        t = f'{HERE}/ttf/{fam}-{part}-{wght}-{style}.ttf'
        if not os.path.exists(t):
            os.makedirs(f'{HERE}/ttf', exist_ok=True)
            f = TTFont(f'{HERE}/npm/node_modules/@fontsource-variable/{fam}/files/{fam}-{part}-wght-{style}.woff2'); f.flavor = None
            axes = {a.axisTag: a for a in f['fvar'].axes}; loc = {k: a.defaultValue for k, a in axes.items()}; loc['wght'] = max(axes['wght'].minValue, min(axes['wght'].maxValue, wght))
            instancer.instantiateVariableFont(f, loc, inplace=True); f.save(t)
        out.append(t)
    return out
class Face:
    def __init__(self, fam, wght, size, phases):
        self.key = (fam, wght); self.size = size; self.phases = phases; self.f = [ft.Face(p) for p in files(fam, wght)]
        for f in self.f: f.set_char_size(int(size * 64))
        if self.key not in _c: _c[self.key] = [hb.Font(hb.Face(hb.Blob.from_file_path(p))) for p in files(fam, wght)]
    def pick(self, c): return next((i for i, f in enumerate(self.f) if f.get_char_index(c)), None)
    def glyph(self, c, phase=0):
        i = self.pick(c)
        if i is None: return None
        f = self.f[i]; f.load_char(c, ft.FT_LOAD_NO_BITMAP | ft.FT_LOAD_TARGET_LIGHT | ft.FT_LOAD_FORCE_AUTOHINT); g = f.glyph; adv = g.linearHoriAdvance / 65536
        FT_Outline_Translate(byref(g._FT_GlyphSlot.contents.outline), int(phase * 64 / self.phases), 0); g.render(ft.FT_RENDER_MODE_NORMAL); b = g.bitmap
        return adv, g.bitmap_left, g.bitmap_top, b.width, b.rows, [b.buffer[r * b.pitch:r * b.pitch + b.width] for r in range(b.rows)]
    def kern(self, a, b):
        i, j = self.pick(a), self.pick(b)
        if i is None or i != j: return 0
        k = (self.key, a, b)
        if k not in _c:
            h = _c[self.key][i]; q = lambda s: (lambda u: (u.add_str(s), u.guess_segment_properties(), hb.shape(h, u, {'kern': True, 'liga': False, 'calt': False}), sum(p.x_advance for p in u.glyph_positions))[3])(hb.Buffer())
            _c[k] = (q(a + b) - q(a) - q(b)) / h.face.upem
        return _c[k]
    def draw(self, img, x, y, s, ink=0):
        """onto a list of rows of grey bytes; returns the new x"""
        last = None
        for c in s:
            if last: x += self.kern(last, c) * self.size
            q = int(x * self.phases + .5); g = self.glyph(c, q % self.phases); X = q // self.phases; adv, l, t, w, h, rows = g
            for j in range(h):
                for i in range(w):
                    a = rows[j][i]
                    if a and 0 <= y - t + j < len(img) and 0 <= X + l + i < len(img[0]): o = img[y - t + j][X + l + i]; img[y - t + j][X + l + i] = (o * (255 - a) + ink * a) // 255
            x += adv; last = c
        return x
