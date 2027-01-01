"""The typefaces of the chosen look, baked into page/font.js: one and two
pixels a point. All under the SIL Open Font License 1.1."""
from glyphs import *; import base64, json
LIB = os.environ.get('LIBERATION_FONTS', '/usr/share/fonts/truetype/liberation/')  # Debian: fonts-liberation
F = [ # face, cut, family, weight, size, letters
  *[('hanken', c, 'hanken-grotesk', w, z, None) for c, w, z in [('12r', 480, 12), ('13r', 480, 13), ('14r', 480, 14), ('16r', 480, 16), ('13s', 640, 13), ('15t', 680, 15), ('20h', 720, 20), ('30h', 700, 30)]],
  ('mono', '12r', 'jetbrains-mono', 450, 12, None), ('mono', '13r', 'jetbrains-mono', 450, 13, None),
  ('serif', '14r', 'noto-serif', 400, 14, None), ('serif', '14b', 'noto-serif', 700, 14, None), ('serif', '14i', 'noto-serif:italic', 400, 14, None), ('book', '26b', 'noto-serif-display', 600, 26, None),
  *[('n' + str(i), '14r', f, 400, 14, n) for i, (n, f) in enumerate([('Sans', 'noto-sans'), ('Serif', 'noto-serif'), ('Mono', 'noto-sans-mono'), ('Display', 'noto-sans-display'), ('Book', 'noto-serif-display'), ('Type', 'noto-sans-mono'), ('Classic', LIB + 'LiberationSerif-Regular.ttf'), ('Office', LIB + 'LiberationSans-Regular.ttf')])],
]
out, raw = {}, 0
for face, name, fam, w, size, only in F:
    e = {}
    for k in (1, 2):
        f = Face(fam, w, size * k, 1 if only else (4 if size < 17 else 2) if k == 1 else 2 if size < 15 else 1); data, g, order = bytearray(), [], ''
        for c in (sorted(set(only)) if only else CH):
            row = []
            for ph in range(f.phases):
                q = f.glyph(c, ph)
                if q is None: break
                adv, l, t, W, h, rows = q; row += [l, t, W, h]
                for r in rows:
                    v = [min(15, round(x / 17)) for x in r] + [0]
                    for i in range(0, W, 2): data.append(v[i] << 4 | v[i + 1])
            if row: g.append([round(adv * 64)] + row); order += c
        raw += len(data); e[k] = {'cap': f.glyph('H' if not only else only[0])[2], 'x': 0, 'c': order, 'g': g, 'd': base64.b64encode(bytes(data)).decode()}
    o = out.setdefault(face, {'kern': {}, 'f': {}}); o['f'][name] = e
    if not only and not o['kern'] and face != 'mono':
        f = Face(fam, w, size, 1); L = [c for c in CH if c != ' ']
        for a in L:
            for b in L:
                v = round(f.kern(a, b) * 1000)
                if abs(v) >= 8: o['kern'][a + b] = v
open(f'{HERE}/page/font.js', 'w').write('// Hanken Grotesk, JetBrains Mono, Noto and Liberation, SIL Open Font License 1.1, baked by bake.py\nself.FONTS = ' + json.dumps(out, ensure_ascii=False, separators=(',', ':')) + ';\n'); print(raw, 'bytes of letters,', os.path.getsize(f'{HERE}/page/font.js'), 'bytes of script')
