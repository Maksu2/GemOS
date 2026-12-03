use alloc::vec::Vec;
use crate::{font::Face, rtf::{Cell, Style}};

pub struct Line {
    pub start: usize,
    pub end: usize,
    pub top: i32,
    pub height: i32,
    pub baseline: i32,
}

pub fn advance(faces: &[Face], cell: Cell, x: i32) -> i32 {
    let face = &faces[cell.style.face as usize];
    if cell.ch == '\t' {
        let stop = 4 * face.advance(' ', cell.style);
        stop - x % stop
    } else {
        face.advance(cell.ch, cell.style)
    }
}

pub fn reflow(cells: &[Cell], faces: &[Face], width: i32, typing: Style) -> Vec<Line> {
    let mut lines = Vec::new();
    let mut start = 0;
    let mut top = 0;
    loop {
        let mut end = start;
        let mut x = 0;
        let mut gap = None;
        while let Some(&cell) = cells.get(end) {
            if cell.ch == '\n' { break; }
            let a = advance(faces, cell, x);
            if end > start && x + a > width {
                end = gap.unwrap_or(end);
                break;
            }
            x += a;
            end += 1;
            if matches!(cell.ch, ' ' | '\t') { gap = Some(end); }
        }
        let next = cells.get(end);
        let hard_break = next.is_some_and(|cell| cell.ch == '\n');
        let size = cells[start..(end + usize::from(hard_break))].iter()
            .map(|cell| cell.style.size).max().unwrap_or(typing.size);
        let size = i32::from(size);
        let height = size + size / 3 + 5;
        lines.push(Line { start, end, top, height, baseline: top + size + 2 });
        top += height;
        if next.is_none() { return lines; }
        start = end + usize::from(hard_break);
    }
}

impl Line {
    pub fn x_at(&self, faces: &[Face], cells: &[Cell], index: usize) -> i32 {
        let mut x = 0;
        for &cell in &cells[self.start..index.clamp(self.start, self.end)] {
            x += advance(faces, cell, x);
        }
        x
    }

    pub fn nearest(&self, faces: &[Face], cells: &[Cell], goal: i32) -> usize {
        let mut x = 0;
        for (offset, &cell) in cells[self.start..self.end].iter().enumerate() {
            let a = advance(faces, cell, x);
            if goal < x + (a + 1) / 2 { return self.start + offset; }
            x += a;
        }
        self.end
    }
}
