#!/usr/bin/env python3
"""The kernel's glyphs against an outline read independently of it.

Compiles kernel/font/truetype.c and scanline.c for the host, rasterizes the
characters of assets/font.ttf with them, and compares every bitmap with the
outline as this script reads it from the font. What the outline winds around
is ink (the TrueType rule), also where two strokes overlap, as in Inter's A, D
or t.

The kernel moves points of the outline up or down by at most half a pixel, to
get sharp horizontal lines. So a pixel counts as sure when the outline keeps
half a pixel above and below it clear: sure ink must be solid, sure paper must
be blank. Pixels on an edge are not compared.

Two strokes that only just overlap can come apart by the half pixel they move.
That may cost a pixel of the joint one of the four lines it is made of, which
is the TOLERANCE, and at the biggest size, where every character of the font is
checked and not only those of the interface, STRAY pixels a little more.

At the sizes of the interface every level stroke has to stay, too, also one
that is thinner than a pixel, like the bar of a t: where a column of pixels
crosses it, the bitmap has ink within a pixel of it, on this side of the next
stroke.

Only the Python standard library and a C compiler are used."""

import argparse
import os
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONT = ROOT / "assets/font.ttf"
UI_SIZES = (11, 12, 13, 14, 15, 16, 18, 20, 22, 24, 26, 28, 30, 32, 36)
BIG = 64            # every character of the font, also those the UI never draws
STRAY = 2
SOLID = 252         # 4 lines of 63 (V_OVERSAMPLE in scanline.c)
TOLERANCE = 66      # one of them, and rounding
ORIGIN = (32, 192)  # where kernel/gfx/font/font.c draws in its 256x256 buffer
BUFFER = 256
STEP = 0.125        # between the lines on which the outline is looked at
THIN = 0.5          # pixels: the thinnest stroke that has to stay
WIDE = 0.6          # of a column, which such a stroke covers
LEVEL = 0.2         # pixels: how far its edges may rise or fall there
INK = 40            # of 252: what counts as ink there, more than a trace
PIECES = 32         # straight pieces to a curve, as in decompose_quad

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include "kernel/font/scanline.h"
#include "kernel/font/truetype.h"

void *font_alloc(size_t size) { return malloc(size); }
void font_free(void *ptr) { free(ptr); }

/* argv: the font; stdin: "character size" pairs. For each one a line
 * "x y w h" with the box of its ink, then the box's bytes. */
int main(int argc, char **argv) {
  static uint8_t data[8 << 20], buffer[256 * 256];
  FILE *file = fopen(argv[argc - 1], "rb");
  size_t size = file ? fread(data, 1, sizeof(data), file) : 0;
  tt_font_t font;
  rasterizer_t raster;
  unsigned character, pixels;

  if (!tt_load(&font, data, size)) return 1;
  rasterizer_init(&raster, 256, 256, buffer);
  while (scanf("%u %u", &character, &pixels) == 2) {
    float scale = (float)pixels / font.units_per_em;
    int x0 = 256, y0 = 256, x1 = -1, y1 = -1;
    tt_glyph_t glyph;

    rasterizer_clear(&raster);
    if (tt_load_glyph(&font, tt_get_glyph_index(&font, character), &glyph)) {
      if (glyph.point_count > 0)
        rasterizer_draw_glyph(&raster, &glyph, scale, -scale, 32.0f, 192.0f);
      tt_free_glyph(&glyph);
    }
    for (int i = 0; i < 256 * 256; ++i) {
      if (!buffer[i]) continue;
      if (i % 256 < x0) x0 = i % 256;
      if (i % 256 > x1) x1 = i % 256;
      if (i / 256 < y0) y0 = i / 256;
      y1 = i / 256;
    }
    if (x1 < 0) { printf("0 0 0 0\n"); continue; }
    printf("%d %d %d %d\n", x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    for (int y = y0; y <= y1; ++y) fwrite(buffer + y * 256 + x0, 1, x1 - x0 + 1, stdout);
  }
  return 0;
}
"""


class Font:
    """Just enough TrueType: outlines as closed polygons in font units."""

    def __init__(self, path):
        self.data = data = Path(path).read_bytes()
        count = struct.unpack_from(">H", data, 4)[0]
        tables = {}
        for i in range(count):
            tag, _, offset, _ = struct.unpack_from(">4sIII", data, 12 + 16 * i)
            tables[tag] = offset
        self.units = struct.unpack_from(">H", data, tables[b"head"] + 18)[0]
        long_offsets = struct.unpack_from(">h", data, tables[b"head"] + 50)[0]
        glyphs = struct.unpack_from(">H", data, tables[b"maxp"] + 4)[0]
        if long_offsets:
            self.loca = struct.unpack_from(">%dI" % (glyphs + 1), data, tables[b"loca"])
        else:
            self.loca = [2 * v for v in struct.unpack_from(">%dH" % (glyphs + 1), data, tables[b"loca"])]
        self.glyf = tables[b"glyf"]
        self.characters = self.read_cmap(tables[b"cmap"])

    def read_cmap(self, cmap):
        data = self.data
        for i in range(struct.unpack_from(">H", data, cmap + 2)[0]):
            platform, encoding, offset = struct.unpack_from(">HHI", data, cmap + 4 + 8 * i)
            if (platform, encoding) == (3, 1):
                break
        table = cmap + offset
        kind, _, _, twice = struct.unpack_from(">HHHH", data, table)
        if kind != 4:
            raise ValueError("cmap format %d" % kind)
        n = twice // 2
        ends = struct.unpack_from(">%dH" % n, data, table + 14)
        starts = struct.unpack_from(">%dH" % n, data, table + 16 + twice)
        deltas = struct.unpack_from(">%dH" % n, data, table + 16 + 2 * twice)
        ranges_at = table + 16 + 3 * twice
        ranges = struct.unpack_from(">%dH" % n, data, ranges_at)
        found = {}
        for i in range(n):
            for c in range(starts[i], ends[i] + 1):
                glyph = c
                if ranges[i]:
                    at = ranges_at + 2 * i + ranges[i] + 2 * (c - starts[i])
                    glyph = struct.unpack_from(">H", data, at)[0]
                    if not glyph:
                        continue
                glyph = (glyph + deltas[i]) & 0xFFFF
                if glyph and c != 0xFFFF:
                    found[c] = glyph
        return found

    def contours(self, glyph):
        """Lists of (x, y, on the curve)."""
        data, at, end = self.data, self.glyf + self.loca[glyph], self.glyf + self.loca[glyph + 1]
        if at == end:
            return []
        count = struct.unpack_from(">h", data, at)[0]
        at += 10
        if count < 0:
            return self.composite(at)
        ends = struct.unpack_from(">%dH" % count, data, at)
        at += 2 * count
        at += 2 + struct.unpack_from(">H", data, at)[0]  # the instructions
        points = ends[-1] + 1 if count else 0
        flags = []
        while len(flags) < points:
            flag = data[at]
            at += 1
            repeat = 1
            if flag & 8:
                repeat += data[at]
                at += 1
            flags += [flag] * repeat
        axes = []
        for short, same in ((2, 16), (4, 32)):
            value, values = 0, []
            for flag in flags:
                if flag & short:
                    value += data[at] if flag & same else -data[at]
                    at += 1
                elif not flag & same:
                    value += struct.unpack_from(">h", data, at)[0]
                    at += 2
                values.append(value)
            axes.append(values)
        outline = [(x, y, flag & 1) for x, y, flag in zip(axes[0], axes[1], flags)]
        starts = [0] + [e + 1 for e in ends[:-1]]
        return [outline[s:e + 1] for s, e in zip(starts, ends)]

    def composite(self, at):
        data, found, more = self.data, [], True
        while more:
            flags, part = struct.unpack_from(">HH", data, at)
            at += 4
            dx, dy = struct.unpack_from(">hh" if flags & 1 else ">bb", data, at)
            at += 4 if flags & 1 else 2
            a, b, c, d = 1.0, 0.0, 0.0, 1.0
            numbers = 1 if flags & 8 else 2 if flags & 0x40 else 4 if flags & 0x80 else 0
            values = [v / 16384 for v in struct.unpack_from(">%dh" % numbers, data, at)]
            at += 2 * numbers
            if numbers == 1:
                a = d = values[0]
            elif numbers == 2:
                a, d = values
            elif numbers == 4:
                a, b, c, d = values
            if not flags & 2:
                dx = dy = 0  # by matching points: the kernel does not move it either
            for contour in self.contours(part):
                found.append([(a * x + c * y + dx, b * x + d * y + dy, on) for x, y, on in contour])
            more = flags & 0x20
        return found

    def polygons(self, glyph):
        """The contours with their curves in straight pieces."""
        for contour in self.contours(glyph):
            points = []
            for i, (x, y, on) in enumerate(contour):
                px, py, pon = contour[i - 1]
                if not on and not pon:
                    points.append(((x + px) / 2, (y + py) / 2, 1))
                points.append((x, y, on))
            while points and not points[0][2]:
                points.append(points.pop(0))
            line = []
            for i, (x, y, on) in enumerate(points):
                if on:
                    line.append((x, y))
                    continue
                (x0, y0, _), (x2, y2, _) = points[i - 1], points[(i + 1) % len(points)]
                for step in range(1, PIECES):
                    t = step / PIECES
                    u = 1 - t
                    line.append((u * u * x0 + 2 * u * t * x + t * t * x2,
                                 u * u * y0 + 2 * u * t * y + t * t * y2))
            if len(line) > 1:
                yield line


def to_pixels(polygons, scale):
    """The outline where the kernel draws it, y down."""
    return [[(ORIGIN[0] + x * scale, ORIGIN[1] - y * scale) for x, y in p] for p in polygons]


def spans(polygons):
    """{line number: the stretches of it that are ink}; line n is at
    n * STEP + STEP / 2 pixels from the top of the buffer."""
    crossings = {}
    for polygon in polygons:
        for (ax, ay), (bx, by) in zip(polygon, polygon[1:] + polygon[:1]):
            turn = 1
            if ay > by:
                ax, ay, bx, by, turn = bx, by, ax, ay, -1
            line = int(ay / STEP - 0.5)
            while (at := (line + 0.5) * STEP) < by:
                if at >= ay:
                    crossings.setdefault(line, []).append((ax + (at - ay) * (bx - ax) / (by - ay), turn))
                line += 1
    result = {}
    for line, found in crossings.items():
        winding, ink = 0, []
        for x, turn in sorted(found):
            if winding == 0:
                start = x
            winding += turn
            if winding == 0 and x > start:
                ink.append((start, x))
        result[line] = ink
    return result


def wrong_pixels(polygons, box, bitmap):
    """[(x, y, expected, found)], and how many pixels were sure."""
    ink = spans(polygons)
    x0, y0, w, h = box
    lines = range(int(-0.5 / STEP), int(1.5 / STEP))  # half a pixel around a row
    if not ink:
        return ([(0, 0, 0, max(bitmap))] if bitmap else []), 0
    # the box of both, inside the buffer: some symbols are wider at BIG
    left = max(1, min([x0] + [int(a) for s in ink.values() for a, _ in s]))
    right = min(BUFFER - 1, max([x0 + w] + [int(b) + 1 for s in ink.values() for _, b in s]))
    top = max(1, min(y0, int(min(ink) * STEP)))
    bottom = min(BUFFER - 1, max(y0 + h, int(max(ink) * STEP) + 1))
    wrong, sure = [], 0
    for y in range(top, bottom):
        rows = [ink.get(int(y / STEP) + i, []) for i in lines]
        for x in range(left, right):
            touched = [[s for s in row if s[0] < x + 1 and s[1] > x] for row in rows]
            if not any(touched):
                expected = 0
            elif all(len(s) == 1 and s[0][0] <= x and s[0][1] >= x + 1 for s in touched):
                expected = SOLID
            else:
                continue
            sure += 1
            inside = x0 <= x < x0 + w and y0 <= y < y0 + h
            found = bitmap[(y - y0) * w + x - x0] if inside else 0
            if abs(found - expected) > TOLERANCE:
                wrong.append((x, y, expected, found))
    return wrong, sure


def lost_strokes(polygons, box, bitmap):
    """[(x, y)] of strokes that left no ink, and how many were looked for."""
    columns = spans([[(y, x) for x, y in p] for p in polygons])
    x0, y0, w, h = box
    lost, looked = [], 0
    # the outline's columns: a letter that lost its bar is narrower
    for x in range(int(min(columns, default=0) * STEP), int(max(columns, default=-1) * STEP) + 1):
        lines = [columns.get(int(x / STEP) + i, []) for i in range(int(1 / STEP))]
        middle = lines[len(lines) // 2]
        for i, (top, bottom) in enumerate(middle):
            here = [[s for s in line if s[0] < bottom and s[1] > top] for line in lines]
            if bottom - top < THIN or sum(map(bool, here)) < WIDE * len(lines) or \
                    any(abs(a - top) > LEVEL or abs(b - bottom) > LEVEL for runs in here for a, b in runs):
                continue  # too thin, too narrow, not level, or it meets another stroke here
            above = max(top - 1, (middle[i - 1][1] + top) / 2 if i else 0)
            below = min(bottom + 1, (middle[i + 1][0] + bottom) / 2 if i + 1 < len(middle) else BUFFER)
            looked += 1
            if not x0 <= x < x0 + w or not any(
                    above <= y0 + row + 0.5 <= below and bitmap[row * w + x - x0] >= INK for row in range(h)):
                lost.append((x, round(top)))
    return lost, looked


def compare(job):
    polygons, scale, box, bitmap, interface = job
    pixels = to_pixels(polygons, scale)
    wrong, sure = wrong_pixels(pixels, box, bitmap)
    lost, looked = lost_strokes(pixels, box, bitmap) if interface else ([], 0)
    return wrong, sure, lost, looked


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--font", default=str(FONT))
    parser.add_argument("--root", default=str(ROOT), help="the checkout whose kernel/font is tested")
    args = parser.parse_args()
    font = Font(args.font)
    interface = [c for c in font.characters if 0x20 < c < 0x180]  # Latin, with the Polish letters
    pairs = [(c, size) for size in UI_SIZES for c in interface] + [(c, BIG) for c in font.characters]

    with tempfile.TemporaryDirectory(prefix="gemos-glyphs-") as directory:
        source, program = Path(directory, "harness.c"), Path(directory, "harness")
        source.write_text(HARNESS)
        # -idirafter: the host's own string.h, but gemos/ from include/
        subprocess.run([os.environ.get("HOSTCC", "cc"), "-O2", "-w", "-I", args.root,
                        "-idirafter", os.path.join(args.root, "include"), str(source),
                        os.path.join(args.root, "kernel/font/truetype.c"),
                        os.path.join(args.root, "kernel/font/scanline.c"), "-o", str(program)], check=True)
        output = subprocess.run([str(program), args.font], input="".join("%d %d\n" % p for p in pairs).encode(),
                                stdout=subprocess.PIPE, check=True).stdout

    outlines = {c: list(font.polygons(glyph)) for c, glyph in font.characters.items()}
    jobs, at = [], 0
    for character, size in pairs:
        end = output.index(b"\n", at)
        box = tuple(int(v) for v in output[at:end].split())
        at = end + 1 + box[2] * box[3]
        jobs.append((outlines[character], size / font.units, box, output[end + 1:at], size != BIG))

    failed, sure, strokes = {}, 0, 0
    with ProcessPoolExecutor() as pool:
        for (character, size), (wrong, count, lost, looked) in zip(
                pairs, pool.map(compare, jobs, chunksize=64)):
            sure += count
            strokes += looked
            if len(wrong) > (STRAY if size == BIG else 0):
                x, y, expected, found = wrong[0]
                failed.setdefault(character, []).append(
                    "%d px: %d wrong pixels, the first (%d, %d) is %d, not %d"
                    % (size, len(wrong), x - ORIGIN[0], y - ORIGIN[1], found, expected))
            if lost:
                x, y = lost[0]
                failed.setdefault(character, []).append(
                    "%d px: no ink from the stroke at (%d, %d)" % (size, x - ORIGIN[0], y - ORIGIN[1]))
    for character, cases in sorted(failed.items()):
        print("FAIL  U+%04X %s: %s%s" % (character, chr(character), "; ".join(cases[:2]),
                                         "; and %d more" % (len(cases) - 2) if len(cases) > 2 else ""))
    print("GLYPHS: %s (%d characters, %d bitmaps, %d pixels and %d strokes compared%s)" % (
        "FAIL" if failed else "PASS", len(font.characters), len(pairs), sure, strokes,
        ", %d characters wrong" % len(failed) if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
