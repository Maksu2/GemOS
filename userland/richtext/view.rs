use alloc::string::String;
use core::{ffi::CStr, fmt::Write};
use gemos::canvas::{Point, Rect, Surface};
use crate::{
    editor::{Editor, PAGE_H, PAGE_W, PAGE_X, PAGE_Y, PromptKind, filename},
    font::{Cache, Face},
    layout::advance,
    rtf::{BOLD, ITALIC, NAMES, STRIKE, UNDERLINE},
};

pub const W: i32 = 698;
pub const H: i32 = 472;
const BG: u32 = 0xf1efe8;
const PANEL: u32 = 0xe7e4dc;
const RULE: u32 = 0xc8c2b6;
const INK: u32 = 0x191a1b;
const MUTED: u32 = 0x595750;
const ACCENT: u32 = 0xa65237;
const PAPER: u32 = 0xfffdf8;
const SELECT: u32 = 0xebd9ca;

const fn rect(x: i32, y: i32, w: i32, h: i32) -> Rect { Rect { x, y, w, h } }

pub const NEW: Rect = rect(14, 10, 52, 30);
pub const OPEN: Rect = rect(72, 10, 58, 30);
pub const SAVE: Rect = rect(136, 10, 56, 30);
pub const SAVE_AS: Rect = rect(198, 10, 74, 30);
pub const FONT: Rect = rect(282, 10, 148, 30);
pub const SIZE: Rect = rect(438, 10, 62, 30);
pub const STYLES: [(Rect, &str, u8); 4] = [
    (rect(514, 10, 33, 30), "B", BOLD), (rect(552, 10, 33, 30), "I", ITALIC),
    (rect(590, 10, 33, 30), "U", UNDERLINE), (rect(628, 10, 33, 30), "S", STRIKE),
];
pub const PAGE: Rect = rect(PAGE_X, PAGE_Y, PAGE_W, PAGE_H);
pub const UP: Rect = rect(667, 104, 17, 22);
pub const DOWN: Rect = rect(667, 402, 17, 22);
pub const APPLY: Rect = rect(384, 221, 89, 30);
pub const CANCEL: Rect = rect(482, 221, 81, 30);

pub fn contains(r: Rect, x: i32, y: i32) -> bool {
    r.x <= x && x < r.x + r.w && r.y <= y && y < r.y + r.h
}

pub fn font_choice(i: usize) -> Rect { rect(282, 42 + 25 * i as i32, 148, 25) }

fn text(s: &mut Surface<'_>, x: i32, y: i32, size: u32, color: u32, value: &str) {
    let mut bytes = [0u8; 128];
    let mut n = value.len().min(127);
    while !value.is_char_boundary(n) { n -= 1; }
    bytes[..n].copy_from_slice(&value.as_bytes()[..n]);
    if let Ok(value) = CStr::from_bytes_with_nul(&bytes[..=n]) {
        let _ = s.text(Point { x, y }, value, size, color);
    }
}

fn button(s: &mut Surface<'_>, r: Rect, title: &str, active: bool) {
    s.fill(r, if active { ACCENT } else { RULE });
    s.fill(rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2),
           if active { SELECT } else { BG });
    text(s, r.x + 8, r.y + 6, 14, INK, title);
}

fn bounded(s: &mut Surface<'_>, clip: Rect, area: Rect, color: u32) {
    let x = clip.x.max(area.x);
    let y = clip.y.max(area.y);
    let w = (clip.x + clip.w).min(area.x + area.w) - x;
    let h = (clip.y + clip.h).min(area.y + area.h) - y;
    if w > 0 && h > 0 { s.fill(rect(x, y, w, h), color); }
}

fn document(s: &mut Surface<'_>, editor: &Editor, faces: &[Face], cache: &mut Cache) {
    s.fill(rect(13, 83, 674, 355), RULE);
    s.fill(rect(14, 84, 672, 353), PAPER);
    let selection = editor.selection();
    for line in &editor.lines[editor.lines.partition_point(|r| r.top + r.height <= editor.scroll)..] {
        let y = PAGE_Y + line.top - editor.scroll;
        if y >= PAGE_Y + PAGE_H { break; }
        let baseline = PAGE_Y + line.baseline - editor.scroll;
        let lo = selection.start.max(line.start);
        let hi = selection.end.min(line.end);
        if lo < hi {
            let x = line.x_at(faces, &editor.cells, lo);
            let width = line.x_at(faces, &editor.cells, hi) - x;
            bounded(s, PAGE, rect(PAGE_X + x, y, width, line.height), SELECT);
        }
        let mut x = 0;
        for &cell in &editor.cells[line.start..line.end] {
            let width = advance(faces, cell, x);
            if !matches!(cell.ch, ' ' | '\t') {
                let mask = cache.get(&faces[cell.style.face as usize], cell.ch, cell.style);
                mask.paint(s.pixels_mut(), W, PAGE, PAGE_X + x, baseline, INK);
            }
            let size = i32::from(cell.style.size);
            let stroke = (size / 27).max(1);
            if cell.style.flags & UNDERLINE != 0 {
                bounded(s, PAGE, rect(PAGE_X + x, baseline + 2, width, stroke), INK);
            }
            if cell.style.flags & STRIKE != 0 {
                bounded(s, PAGE, rect(PAGE_X + x, baseline - size / 3, width, stroke), INK);
            }
            x += width;
        }
    }
    if editor.prompt.is_none() && editor.confirmation.is_none() && !editor.font_menu {
        let line = &editor.lines[editor.line_index()];
        let x = PAGE_X + line.x_at(faces, &editor.cells, editor.cursor);
        bounded(s, PAGE, rect(x, PAGE_Y + line.top - editor.scroll + 2,
                             1, line.height - 3), ACCENT);
    }
    s.fill(rect(667, 128, 17, 272), PANEL);
    let last = editor.lines.last().unwrap();
    let height = (last.top + last.height).max(PAGE_H);
    let thumb = (272 * PAGE_H / height).max(18);
    let position = if height == PAGE_H { 0 } else {
        (272 - thumb) * editor.scroll / (height - PAGE_H)
    };
    s.fill(rect(669, 128 + position, 13, thumb), RULE);
    button(s, UP, "^", false);
    button(s, DOWN, "v", false);
}

fn dialog(s: &mut Surface<'_>, editor: &Editor) {
    s.fill(rect(123, 135, 452, 128), RULE);
    s.fill(rect(124, 136, 450, 126), BG);
    if editor.confirmation.is_some() {
        text(s, 138, 148, 19, INK, "Discard unsaved changes?");
        text(s, 138, 181, 14, MUTED, "Cancel to return to the document and save it.");
        button(s, APPLY, "Discard", true);
    } else if let Some(prompt) = &editor.prompt {
        let title = match prompt.kind {
            PromptKind::Open => "Open RTF",
            PromptKind::Save if prompt.replace => "Replace existing RTF?",
            PromptKind::Save => "Save RTF as",
            PromptKind::Size => "Font size (5 to 100 pt)",
        };
        text(s, 138, 148, 19, INK, title);
        s.fill(rect(139, 179, 412, 29), if prompt.select_all { SELECT } else { PAPER });
        let mut start = prompt.cursor.saturating_sub(39);
        while !prompt.text.is_char_boundary(start) { start += 1; }
        let before = &prompt.text[start..prompt.cursor];
        let mut display = String::from(before);
        display.push('|');
        display.extend(prompt.text[prompt.cursor..].chars()
                       .take(48usize.saturating_sub(before.chars().count())));
        text(s, 145, 185, 14, INK, &display);
        button(s, APPLY, if prompt.replace { "Replace" } else { "OK" }, true);
    }
    button(s, CANCEL, "Cancel", false);
}

pub fn draw(s: &mut Surface<'_>, editor: &Editor, faces: &[Face], cache: &mut Cache) {
    s.fill(rect(0, 0, W, H), BG);
    s.fill(rect(0, 0, W, 48), PANEL);
    s.fill(rect(0, 47, W, 1), RULE);
    button(s, NEW, "New", false);
    button(s, OPEN, "Open", false);
    button(s, SAVE, "Save", false);
    button(s, SAVE_AS, "Save as", false);
    button(s, FONT, NAMES[editor.style.face as usize], editor.font_menu);
    text(s, FONT.x + FONT.w - 14, FONT.y + 7, 12, MUTED, "v");
    let mut label = String::new();
    let _ = write!(label, "{} pt", editor.style.size);
    button(s, SIZE, &label, false);
    for (r, label, flag) in STYLES {
        button(s, r, label, editor.style.flags & flag != 0);
    }
    let filename = filename(editor.path.as_ref().map(|path| path.cstr()));
    label.clear();
    label.push_str(filename);
    if editor.modified { label.push_str(" *"); }
    text(s, 15, 57, 15, INK, &label);
    label.clear();
    let _ = write!(label, "{} / 16384 chars", editor.cells.len());
    text(s, W - 132, 58, 13, MUTED, &label);
    document(s, editor, faces, cache);
    let status = if editor.status.is_empty() {
        "Ctrl+S Save    Ctrl+B Bold    Ctrl+I Italic    Ctrl+U Underline    Ctrl+T Strike"
    } else {
        editor.status
    };
    text(s, 15, 445, 14, if editor.status.is_empty() { MUTED } else { INK }, status);
    if editor.font_menu {
        for (i, &name) in NAMES.iter().enumerate() {
            button(s, font_choice(i), name, i == editor.style.face as usize);
        }
    }
    if editor.prompt.is_some() || editor.confirmation.is_some() { dialog(s, editor); }
}
