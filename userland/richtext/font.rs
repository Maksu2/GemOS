//! Gem outlines are validated and rasterized in the editor process. The
//! system font stays in charge of the toolbar and all other windows.
use alloc::{collections::VecDeque, vec, vec::Vec};
use gemos::canvas::Rect;

use crate::rtf::{BOLD, ITALIC, Style};

const POLISH: &str = "ĄĆĘŁŃÓŚŹŻąćęłńóśźż";
const GLYPHS: usize = 95 + 18;
const MAX_MASK: usize = 128 * 1024;
const MAX_ENTRIES: usize = 96;

#[derive(Clone, Copy)]
struct Glyph {
    advance: u16,
    start: usize,
    end: usize,
}

pub struct Face {
    bytes: Vec<u8>,
    glyphs: [Glyph; GLYPHS],
}

fn u16_at(data: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes([data[offset], data[offset + 1]])
}

fn glyph_number(ch: char) -> usize {
    if (' '..='~').contains(&ch) { return ch as usize - 32; }
    POLISH.chars().position(|c| c == ch).map_or(usize::from(b'?' - 32), |i| 95 + i)
}

impl Face {
    pub fn load(bytes: Vec<u8>) -> Option<Self> {
        if !bytes.starts_with(b"GFN1") { return None; }
        let mut glyphs = [Glyph { advance: 0, start: 0, end: 0 }; GLYPHS];
        let mut pos = 4;
        for glyph in &mut glyphs {
            let header = bytes.get(pos..pos + 4)?;
            let advance = u16_at(header, 0);
            let count = usize::from(u16_at(header, 2));
            if !(1..=2048).contains(&advance) || count > 512 { return None; }
            let start = pos + 4;
            pos = start + count * 8;
            for edge in bytes.get(start..pos)?.chunks_exact(8) {
                for k in [0, 2, 4, 6] {
                    if !(-2048..=2048).contains(&(u16_at(edge, k) as i16)) { return None; }
                }
                if u16_at(edge, 2) == u16_at(edge, 6) { return None; }
            }
            *glyph = Glyph { advance, start, end: pos };
        }
        if pos != bytes.len() { return None; }
        Some(Self { bytes, glyphs })
    }

    pub fn advance(&self, ch: char, style: Style) -> i32 {
        let advance = i32::from(self.glyphs[glyph_number(ch)].advance);
        ((advance * i32::from(style.size) + 512) / 1024).max(1) + bold_width(style)
    }

    fn mask(&self, key: MaskKey) -> Mask {
        let glyph = self.glyphs[glyph_number(key.ch)];
        let size = i32::from(key.style.size);
        let coordinate = |edge: &[u8], i| i32::from(u16_at(edge, i) as i16);
        // One screen pixel is 32 units. Two samples on each axis give four
        // levels of coverage. Arithmetic stays in signed 32 bits.
        let mut edges = Vec::new();
        let (mut left, mut right, mut top, mut bottom) = (i32::MAX, i32::MIN, i32::MAX, i32::MIN);
        for raw in self.bytes[glyph.start..glyph.end].chunks_exact(8) {
            let point = |i| {
                let up = coordinate(raw, i + 2);
                let lean = if key.style.flags & ITALIC != 0 { up / 4 } else { 0 };
                ((coordinate(raw, i) + lean) * size / 32, -up * size / 32)
            };
            let (ax, ay) = point(0);
            let (bx, by) = point(4);
            if ay == by { continue; }
            left = left.min(ax.min(bx));
            right = right.max(ax.max(bx));
            top = top.min(ay.min(by));
            bottom = bottom.max(ay.max(by));
            if ay < by {
                edges.push((ax, ay, bx, by, 1));
            } else {
                edges.push((bx, by, ax, ay, -1));
            }
        }
        if edges.is_empty() { return Mask::empty(); }
        let x = left.div_euclid(32);
        let y = top.div_euclid(32);
        let bold = bold_width(key.style);
        let w = ceil_div(right, 32) - x + bold;
        let h = ceil_div(bottom, 32) - y;
        if !(1..=224).contains(&w) || !(1..=224).contains(&h) { return Mask::empty(); }
        let mut alpha = vec![0; (w * h) as usize];
        let mut crossings = Vec::with_capacity(edges.len());
        for sub_y in 0..h * 2 {
            let sample = y * 32 + sub_y * 16 + 8;
            crossings.clear();
            for &(ax, ay, bx, by, winding) in &edges {
                if ay <= sample && sample < by {
                    crossings.push((ax + (sample - ay) * (bx - ax) / (by - ay), winding));
                }
            }
            crossings.sort_unstable_by_key(|&(cx, _)| cx);
            let mut ink = 0;
            let mut previous = 0;
            for &(cx, winding) in &crossings {
                if ink != 0 {
                    let begin = ceil_div(previous - x * 32 - 8, 16).max(0);
                    let end = ceil_div(cx - x * 32 - 8, 16).min(w * 2);
                    for sub_x in begin..end {
                        alpha[((sub_y / 2) * w + sub_x / 2) as usize] += 1;
                    }
                }
                previous = cx;
                ink += winding;
            }
        }
        if bold != 0 {
            for row in alpha.chunks_exact_mut(w as usize) {
                for column in (1..row.len()).rev() {
                    let from = column.saturating_sub(bold as usize);
                    row[column] = *row[from..=column].iter().max().unwrap_or(&0);
                }
            }
        }
        Mask { x, y, w, h, alpha }
    }
}

fn bold_width(style: Style) -> i32 {
    if style.flags & BOLD == 0 { 0 } else { (i32::from(style.size) / 24).max(1) }
}

fn ceil_div(value: i32, divisor: i32) -> i32 { -(-value).div_euclid(divisor) }

#[derive(Clone, Copy, Eq, PartialEq)]
struct MaskKey { ch: char, style: Style }

pub struct Mask {
    x: i32,
    y: i32,
    w: i32,
    h: i32,
    alpha: Vec<u8>,
}

impl Mask {
    fn empty() -> Self { Self { x: 0, y: 0, w: 0, h: 0, alpha: Vec::new() } }

    /// Paint inside the canvas and document viewport. Coordinates are baselines.
    pub fn paint(&self, pixels: &mut [u32], stride: i32, clip: Rect,
                 pen: i32, baseline: i32, ink: u32) {
        let x = pen + self.x;
        let y = baseline + self.y;
        let top = y.max(clip.y);
        let bottom = (y + self.h).min(clip.y + clip.h);
        let left = x.max(clip.x);
        let right = (x + self.w).min(clip.x + clip.w);
        for py in top..bottom {
            for px in left..right {
                let a = u32::from(self.alpha[((py - y) * self.w + px - x) as usize]);
                if a == 0 { continue; }
                let at = (py * stride + px) as usize;
                if a == 4 {
                    pixels[at] = ink;
                } else {
                    let bg = pixels[at];
                    let rb = (((ink & 0xff00ff) * a + (bg & 0xff00ff) * (4 - a)) >> 2) & 0xff00ff;
                    let g = (((ink & 0xff00) * a + (bg & 0xff00) * (4 - a)) >> 2) & 0xff00;
                    pixels[at] = rb | g;
                }
            }
        }
    }
}

pub struct Cache {
    masks: VecDeque<(MaskKey, Mask)>,
    bytes: usize,
}

impl Cache {
    pub fn new() -> Self { Self { masks: VecDeque::new(), bytes: 0 } }

    pub fn get(&mut self, face: &Face, ch: char, mut style: Style) -> &Mask {
        style.flags &= BOLD | ITALIC;
        let key = MaskKey { ch, style };
        if let Some(index) = self.masks.iter().position(|(saved, _)| *saved == key) {
            let item = self.masks.remove(index).unwrap();
            self.masks.push_back(item);
        } else {
            let mask = face.mask(key);
            while self.masks.len() >= MAX_ENTRIES || self.bytes + mask.alpha.len() > MAX_MASK {
                self.bytes -= self.masks.pop_front().unwrap().1.alpha.len();
            }
            self.bytes += mask.alpha.len();
            self.masks.push_back((key, mask));
        }
        &self.masks.back().unwrap().1
    }
}
