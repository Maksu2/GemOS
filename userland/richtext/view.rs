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
use gemos::theme::{ACCENT, CHROME, COMMAND_HEIGHT, FRAME, GHOST_HEIGHT, GHOST_RADIUS,
                   HOVER, INK, MUTED, PAPER, PANEL, PILL_RADIUS, RULE, SELECTION_INK,
                   STATUS_HEIGHT};

const BG: u32 = PAPER;
const SELECT: u32 = ACCENT;

const fn rect(x: i32, y: i32, w: i32, h: i32) -> Rect { Rect { x, y, w, h } }

pub const NEW: Rect = rect(8, 3, 48, GHOST_HEIGHT as i32);
pub const OPEN: Rect = rect(56, 3, 51, GHOST_HEIGHT as i32);
pub const SAVE: Rect = rect(107, 3, 50, GHOST_HEIGHT as i32);
pub const SAVE_AS: Rect = rect(157, 3, 65, GHOST_HEIGHT as i32);
pub const FONT: Rect = rect(235, 3, 148, GHOST_HEIGHT as i32);
pub const SIZE: Rect = rect(391, 3, 76, GHOST_HEIGHT as i32);
pub const STYLES: [(Rect, &str, u8); 4] = [
    (rect(481, 5, 30, 28), "B", BOLD), (rect(513, 5, 30, 28), "I", ITALIC),
    (rect(545, 5, 30, 28), "U", UNDERLINE), (rect(577, 5, 30, 28), "S", STRIKE),
];
pub const POINT_SIZES: [u8; 8] = [8, 10, 12, 14, 16, 20, 24, 36];
pub const PAGE: Rect = rect(PAGE_X, PAGE_Y, PAGE_W, PAGE_H);
pub const UP: Rect = rect(667, 104, 17, 22);
pub const DOWN: Rect = rect(667, 402, 17, 22);
pub const APPLY: Rect = rect(384, 221, 89, 30);
pub const CANCEL: Rect = rect(482, 221, 81, 30);

pub fn contains(r: Rect, x: i32, y: i32) -> bool {
    r.x <= x && x < r.x + r.w && r.y <= y && y < r.y + r.h
}

pub fn font_choice(i: usize) -> Rect { rect(FONT.x + 4, 43 + 27 * i as i32, FONT.w - 8, 27) }
pub fn size_choice(i: usize) -> Rect { rect(SIZE.x + 4, 43 + 27 * i as i32, SIZE.w - 8, 27) }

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
    if active { s.round(r, GHOST_RADIUS as i32, ACCENT); }
    text(s, r.x + 8, r.y + 5, 14, if active { SELECTION_INK } else { INK }, title);
}

fn dropdown(s: &mut Surface<'_>, r: Rect, title: &str) {
    s.round(r, GHOST_RADIUS as i32, RULE);
    s.round(rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2), GHOST_RADIUS as i32 - 1, PAPER);
    button(s, r, title, false);
    text(s, r.x + r.w - 17, r.y + 6, 13, MUTED, "⌄");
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
        for (i, &cell) in editor.cells[line.start..line.end].iter().enumerate() {
            let ink = if selection.contains(&(line.start + i)) { SELECTION_INK } else { INK };
            let width = advance(faces, cell, x);
            if !matches!(cell.ch, ' ' | '\t') {
                let mask = cache.get(&faces[cell.style.face as usize], cell.ch, cell.style);
                mask.paint(s.pixels_mut(), W, PAGE, PAGE_X + x, baseline, ink);
            }
            let size = i32::from(cell.style.size);
            let stroke = (size / 27).max(1);
            if cell.style.flags & UNDERLINE != 0 {
                bounded(s, PAGE, rect(PAGE_X + x, baseline + 2, width, stroke), ink);
            }
            if cell.style.flags & STRIKE != 0 {
                bounded(s, PAGE, rect(PAGE_X + x, baseline - size / 3, width, stroke), ink);
            }
            x += width;
        }
    }
    if editor.prompt.is_none() && editor.confirmation.is_none() && !editor.font_menu && !editor.size_menu {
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
    s.round(rect(123, 135, 452, 128), 10, FRAME);
    s.round(rect(124, 136, 450, 126), 9, PANEL);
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
        text(s, 145, 185, 14, if prompt.select_all { SELECTION_INK } else { INK }, &display);
        button(s, APPLY, if prompt.replace { "Replace" } else { "OK" }, true);
    }
    button(s, CANCEL, "Cancel", false);
}

pub fn draw(s: &mut Surface<'_>, editor: &Editor, faces: &[Face], cache: &mut Cache) {
    s.fill(rect(0, 0, W, H), BG);
    s.fill(rect(0, 0, W, COMMAND_HEIGHT as i32), CHROME);
    s.fill(rect(0, H - STATUS_HEIGHT as i32, W, STATUS_HEIGHT as i32), CHROME);
    s.fill(rect(227, 8, 1, 22), RULE);
    s.fill(rect(472, 8, 1, 22), RULE);
    s.round(rect(479, 3, 130, 32), PILL_RADIUS as i32, HOVER);
    button(s, NEW, "New", false);
    button(s, OPEN, "Open", false);
    button(s, SAVE, "Save", false);
    button(s, SAVE_AS, "Save as", false);
    dropdown(s, FONT, NAMES[editor.style.face as usize]);
    let mut label = String::new();
    let _ = write!(label, "{} pt", editor.style.size);
    dropdown(s, SIZE, &label);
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
    if editor.font_menu || editor.size_menu {
        let (control, items) = if editor.font_menu { (FONT, NAMES.len()) }
                               else { (SIZE, POINT_SIZES.len() + 1) };
        let height = 8 + 27 * items as i32;
        s.round(rect(control.x, 39, control.w, height), 10, FRAME);
        s.round(rect(control.x + 1, 40, control.w - 2, height - 2), 9, PANEL);
        if editor.font_menu {
            for (i, &name) in NAMES.iter().enumerate() {
                button(s, font_choice(i), name, i == editor.style.face as usize);
            }
        } else {
            for (i, &size) in POINT_SIZES.iter().enumerate() {
                label.clear();
                let _ = write!(label, "{} pt", size);
                button(s, size_choice(i), &label, editor.style.size == size);
            }
            button(s, size_choice(POINT_SIZES.len()), "Custom", false);
        }
    }
    if editor.prompt.is_some() || editor.confirmation.is_some() { dialog(s, editor); }
}
