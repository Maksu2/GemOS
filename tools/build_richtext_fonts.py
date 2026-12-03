#!/usr/bin/env python3
# SPDX-License-Identifier: OFL-1.1
"""Rebuild the Gem faces from the licensed Debian font sources."""
import argparse
import struct
from pathlib import Path

from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont


FONTS = (
    ("noto/NotoSans-Regular.ttf", "SANS.GFN"),
    ("noto/NotoSerif-Regular.ttf", "SERIF.GFN"),
    ("noto/NotoSansMono-Regular.ttf", "MONO.GFN"),
    ("noto/NotoSansDisplay-Regular.ttf", "DISPLAY.GFN"),
    ("noto/NotoSerifDisplay-Regular.ttf", "BOOK.GFN"),
    ("noto/NotoMono-Regular.ttf", "TYPE.GFN"),
    ("liberation/LiberationSerif-Regular.ttf", "CLASSIC.GFN"),
    ("liberation/LiberationSans-Regular.ttf", "OFFICE.GFN"),
)
CHARACTERS = "".join(map(chr, range(32, 127))) + "ĄĆĘŁŃÓŚŹŻąćęłńóśźż"


def mid(a, b):
    return ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)


class Edges(BasePen):
    def __init__(self, glyphs, units):
        super().__init__(glyphs)
        self.factor = 1024 / units
        self.edges = []
        self.start = self.last = None

    def _moveTo(self, point):
        self.start = self.last = point

    def _lineTo(self, point):
        a, b = [tuple(round(x * self.factor) for x in v) for v in (self.last, point)]
        if a[1] != b[1]:
            self.edges.append((*a, *b))
        self.last = point

    def _qCurveToOne(self, control, point):
        def flatten(a, b, c, depth):
            ab, bc = mid(a, b), mid(b, c)
            center = mid(ab, bc)
            approx = mid(a, c)
            if not depth or max(abs(x - y) for x, y in zip(center, approx)) * self.factor <= 2:
                self._lineTo(c)
                return
            flatten(a, ab, center, depth - 1)
            flatten(center, bc, c, depth - 1)
        flatten(self.last, control, point, 10)

    def _closePath(self):
        self._lineTo(self.start)

    _endPath = _closePath


def build(path):
    font = TTFont(path)
    glyphs, cmap = font.getGlyphSet(), font.getBestCmap()
    units = font["head"].unitsPerEm
    out = bytearray(b"GFN1")
    for char in CHARACTERS:
        name = cmap[ord(char)]
        pen = Edges(glyphs, units)
        glyphs[name].draw(pen)
        advance = round(font["hmtx"].metrics[name][0] * pen.factor)
        edges = pen.edges
        assert 1 <= advance <= 2048 and len(edges) <= 512
        out.extend(struct.pack("<HH", advance, len(edges)))
        for edge in edges:
            assert all(-2048 <= value <= 2048 for value in edge)
            out.extend(struct.pack("<4h", *edge))
    font.close()
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sources", type=Path, default=Path("/usr/share/fonts/truetype"))
    parser.add_argument("--out", type=Path, default=Path("assets/richtext"))
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for source, name in FONTS:
        (args.out / name).write_bytes(build(args.sources / source))


if __name__ == "__main__":
    main()
