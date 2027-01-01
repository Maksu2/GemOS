"""The letters in the kernel: assets/ui.gfb (kernel/gfx/font/font.c reads it).

Rasterised once on the host with glyphs.py, at one and two pixels a point.
Files and names can hold any Latin letter, so the interface sizes get Latin-1
and Latin Extended-A; the large ones only what the interface writes. Needs
freetype-py, uharfbuzz, fontTools and the fonts of @fontsource-variable. The
typefaces are under the SIL Open Font License 1.1 (assets/OFL.txt).
"""
import os, struct
from glyphs import Face, CH, HERE

WIDE = ''.join(sorted(set(CH) | {chr(c) for c in range(0xa1, 0x180) if c != 0xad} | set('‘’‚“†‡‰‹›€™−←→')))
#   size, strong, mono, family, weight, letters, sideways positions at 1x and 2x
CUTS = [(12, 0, 0, 'hanken-grotesk', 480, CH, 4, 1), (13, 0, 0, 'hanken-grotesk', 480, WIDE, 4, 1), (14, 0, 0, 'hanken-grotesk', 480, WIDE, 4, 1),
        (16, 0, 0, 'hanken-grotesk', 480, CH, 4, 1), (13, 1, 0, 'hanken-grotesk', 640, WIDE, 4, 1), (15, 1, 0, 'hanken-grotesk', 680, CH, 4, 1),
        (20, 1, 0, 'hanken-grotesk', 720, CH, 2, 1), (13, 0, 1, 'jetbrains-mono', 450, WIDE, 1, 1)]
HEAD, FONT, CELL = struct.Struct('<4sI'), struct.Struct('<BBBBhHHHIIIIII'), struct.Struct('<IbbBB')
fonts = []
for size, strong, mono, fam, weight, letters, p1, p2 in CUTS:
    one = Face(fam, weight, size, 1); kern = {}
    have = [c for c in letters if one.pick(c) is not None]
    if not mono:
        near = [c for c in have if c in CH and c != ' ']
        for a in near:
            for b in near:
                v = one.kern(a, b)
                if abs(v) >= .008: kern[have.index(a) << 8 | have.index(b)] = v
    # a pair holds two letter numbers of a byte each: those of CH come first
    order = [c for c in have if c in CH] + [c for c in have if c not in CH]
    pos = {c: i for i, c in enumerate(sorted(order))}
    for k, phases in ((1, p1), (2, p2)):
        f = Face(fam, weight, size * k, phases); data, cells, adv = bytearray(), [], []
        for c in sorted(order):
            for ph in range(phases):
                a, l, t, w, h, rows = f.glyph(c, ph)
                cells.append((len(data), l, t, w, h))
                for r in rows:
                    v = [min(15, round(x / 17)) for x in r] + [0]
                    data += bytes(v[i] << 4 | v[i + 1] for i in range(0, w, 2))
            adv.append(round(a * 64))
        codes = sorted(map(ord, order)); pairs = []
        if not mono:
            for a in near:
                for b in near:
                    v = one.kern(a, b); n = round(v * size * k * 64)
                    if abs(v) >= .008 and n: pairs.append((pos[a] << 16 | pos[b], max(-128, min(127, n))))
        pairs.sort(); cap = f.glyph('H')[2]
        fonts.append(((size, strong, mono, k, cap, phases, len(codes), len(pairs)),
                      [struct.pack('<%dH' % len(codes), *codes), struct.pack('<%dH' % len(adv), *adv), b''.join(CELL.pack(*c) for c in cells),
                       struct.pack('<%dI' % len(pairs), *[p for p, _ in pairs]), struct.pack('<%db' % len(pairs), *[v for _, v in pairs]), bytes(data)]))
at = HEAD.size + FONT.size * len(fonts); heads, body = b'', b''
for meta, parts in fonts:
    off = []
    for p in parts:
        body += b'\0' * (-(at + len(body)) % 4); off.append(at + len(body)); body += p
    heads += FONT.pack(*meta, *off)
out = os.path.join(HERE, '..', '..', 'assets', 'ui.gfb')
open(out, 'wb').write(HEAD.pack(b'GFB2', len(fonts)) + heads + body)
print(len(fonts), 'fonts,', os.path.getsize(out), 'bytes')
