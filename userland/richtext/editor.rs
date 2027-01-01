use alloc::{string::String, vec, vec::Vec};
use core::{ffi::CStr, ops::Range};
use gemos::{debug_write, read_file, t, theme::SIGN_WARN, write_file,
            window::{Key, Rect, Sheet, Window, copy, paste, phrase}};

use crate::{
    font::Face,
    layout::{Line, reflow},
    rtf::{self, BOLD, Cell, ITALIC, STRIKE, Style, UNDERLINE},
};

const CTRL: u32 = 1;
const SHIFT: u32 = 2;

#[derive(Clone, Copy, Eq, PartialEq)]
pub enum Action { New, Open, Close }

/// The question that waits for an answer in the system's sheet
#[derive(Clone, Copy, Eq, PartialEq)]
pub enum Asked { Unsaved(Action), Open, Save(Option<Action>) }

#[derive(Clone, Copy)]
pub struct PathName([u8; 128]);

impl PathName {
    pub fn new(text: &[u8]) -> Option<Self> {
        if text.is_empty() || text.len() >= 128 || text.contains(&0) { return None; }
        let mut bytes = [0; 128];
        bytes[..text.len()].copy_from_slice(text);
        Some(Self(bytes))
    }

    pub fn cstr(&self) -> &CStr { CStr::from_bytes_until_nul(&self.0).unwrap() }
}

pub struct Editor {
    pub cells: Vec<Cell>,
    pub lines: Vec<Line>,
    pub cursor: usize,
    pub anchor: usize,
    pub style: Style,
    pub scroll: i32,
    pub path: Option<PathName>,
    /// A note for the bottom of the window, marked for translation
    pub status: &'static [u8],
    pub modified: bool,
    pub asked: Option<Asked>,
    /// Where the page lies in the window
    pub page: Rect,
    dragging: bool,
    relayout: bool,
}

impl Editor {
    pub fn new() -> Self {
        Self {
            cells: Vec::new(), lines: Vec::new(), cursor: 0, anchor: 0,
            style: Style::default(), scroll: 0, path: None, status: b"",
            modified: false, asked: None, page: Rect::new(56, 78, 520, 388),
            dragging: false, relayout: true,
        }
    }

    pub fn selection(&self) -> Range<usize> {
        self.anchor.min(self.cursor)..self.anchor.max(self.cursor)
    }

    pub fn line_index(&self) -> usize {
        self.lines.partition_point(|line| line.start <= self.cursor).saturating_sub(1)
    }

    pub fn prepare(&mut self, faces: &[Face]) {
        if self.relayout {
            self.lines = reflow(&self.cells, faces, self.page.w, self.style);
            self.relayout = false;
        }
        let line = &self.lines[self.line_index()];
        if line.top < self.scroll { self.scroll = line.top; }
        if line.top + line.height > self.scroll + self.page.h {
            self.scroll = line.top + line.height - self.page.h;
        }
    }

    fn changed(&mut self) {
        self.modified = true;
        self.relayout = true;
        self.status = b"";
    }

    fn move_to(&mut self, index: usize, select: bool) {
        self.cursor = index;
        if !select { self.anchor = index; }
        if let Some(cell) = index.checked_sub(1).and_then(|at| self.cells.get(at))
            .or_else(|| self.cells.first()) {
            self.style = cell.style;
        }
    }

    fn insert(&mut self, ch: char) {
        let range = self.selection();
        if self.cells.len() - range.len() == rtf::MAX_CHARS {
            self.status = t!("The document is full");
            return;
        }
        let at = range.start;
        self.cells.splice(range, [Cell { ch, style: self.style }]);
        self.anchor = at + 1;
        self.cursor = self.anchor;
        self.changed();
    }

    fn erase(&mut self, back: bool) {
        let mut range = self.selection();
        if range.is_empty() {
            if back { range.start = range.start.saturating_sub(1); }
            else { range.end = (range.end + 1).min(self.cells.len()); }
        }
        if range.is_empty() { return; }
        let at = range.start;
        self.cells.drain(range);
        self.move_to(at, false);
        self.changed();
    }

    fn apply(&mut self, change: impl Fn(&mut Style)) {
        change(&mut self.style);
        let range = self.selection();
        if !range.is_empty() {
            for cell in &mut self.cells[range] { change(&mut cell.style); }
            self.changed();
        } else if self.cells.is_empty() || self.cells.get(self.cursor.wrapping_sub(1))
                  .is_some_and(|cell| cell.ch == '\n') {
            self.relayout = true;
        }
    }

    pub fn size(&mut self, size: u8) { self.apply(|style| style.size = size); }

    pub fn face(&mut self, face: u8) { self.apply(|style| style.face = face); }

    pub fn toggle(&mut self, flag: u8) {
        let enable = self.style.flags & flag == 0;
        self.apply(|style| {
            if enable { style.flags |= flag; } else { style.flags &= !flag; }
        });
    }

    pub fn open(&mut self, path: PathName) {
        let mut buffer = vec![0; rtf::MAX_FILE + 2];
        let result = match read_file(path.cstr(), &mut buffer) {
            Ok(bytes) => rtf::decode(bytes),
            Err(gemos::Error(-4)) => Err(rtf::Error::TooLarge),
            Err(_) => {
                self.status = t!("This file cannot be read");
                return;
            }
        };
        match result {
            Ok(cells) => {
                *self = Self { cells, path: Some(path), page: self.page, ..Self::new() };
                debug_write("[RICHTEXT] Opened RTF\n");
            }
            Err(error) => {
                self.status = match error {
                    rtf::Error::TooLarge => t!("This document is too large"),
                    _ => t!("This is not a document GemOS can read"),
                };
                debug_write("[RICHTEXT] Rejected RTF\n");
            }
        }
    }

    fn save(&mut self, path: PathName) -> bool {
        let serialized = rtf::encode(&self.cells);
        let version = serialized.as_bytes();
        if matches!(write_file(path.cstr(), version), Ok(n) if n == version.len()) {
            self.modified = false;
            self.path = Some(path);
            self.status = b"";
            debug_write("[RICHTEXT] Saved RTF\n");
            true
        } else {
            self.status = t!("Saving did not work: is the disk full?");
            false
        }
    }

    /// Save where the document came from, or ask where to.
    pub fn save_or_ask(&mut self, window: &Window, ask: bool, then: Option<Action>) -> bool {
        if !ask && let Some(path) = self.path {
            return !self.save(path) || then.is_none_or(|action| self.perform(window, action));
        }
        let path = self.path.as_ref().map_or(&b"/Home/Dokument.rtf"[..], |path| path.cstr().to_bytes());
        if window.sheet(&Sheet::save(path, b".rtf")).is_ok() { self.asked = Some(Asked::Save(then)); }
        true
    }

    /// Return false only when the caller may safely leave the application.
    pub fn request(&mut self, window: &Window, action: Action) -> bool {
        if !self.modified { return self.perform(window, action); }
        let mut title = [0; 128];
        let name = stem(self.path.as_ref().map(|path| path.cstr()));
        let sheet = Sheet::ask(SIGN_WARN, false, phrase(t!("Save changes in %?"), name, &mut title),
                               t!("Without saving they will be lost."),
                               &[t!("Save"), t!("Don't save"), t!("Cancel")]);
        if window.sheet(&sheet).is_ok() { self.asked = Some(Asked::Unsaved(action)); }
        true
    }

    fn perform(&mut self, window: &Window, action: Action) -> bool {
        match action {
            Action::New => *self = Self { page: self.page, ..Self::new() },
            Action::Open => {
                let path = self.path.as_ref().map_or(&b"/Home"[..], |path| path.cstr().to_bytes());
                if window.sheet(&Sheet::open(path, b".rtf")).is_ok() { self.asked = Some(Asked::Open); }
            }
            Action::Close => return false,
        }
        true
    }

    pub fn answered(&mut self, window: &Window, answer: u32) -> bool {
        let Some(asked) = self.asked.take() else { return true };
        if let Asked::Unsaved(action) = asked {
            return match answer {
                1 => self.save_or_ask(window, false, Some(action)),
                2 => self.perform(window, action),
                _ => true,
            };
        }
        let mut path = [0; 128];
        if answer != 1 { return true; }
        let Ok(length) = window.answer(&mut path) else { return true };
        let Some(path) = PathName::new(&path[..length]) else { return true };
        match asked {
            Asked::Save(then) => !self.save(path) || then.is_none_or(|action| self.perform(window, action)),
            _ => { self.open(path); true }
        }
    }

    /// The window got a new size.
    pub fn resize(&mut self, width: i32, height: i32) {
        self.page = Rect::new(56, 78, width - 112, height - 90);
        self.relayout = true;
    }

    fn copy(&self) -> bool {
        let text: String = self.cells[self.selection()].iter().map(|cell| cell.ch).collect();
        if !text.is_empty() { copy(text.as_bytes()); }
        !text.is_empty()
    }

    fn paste(&mut self) {
        let mut bytes = vec![0; 64 * 1024];
        let length = paste(&mut bytes).min(bytes.len());
        let text = match core::str::from_utf8(&bytes[..length]) {
            Ok(text) => text,
            Err(error) => core::str::from_utf8(&bytes[..error.valid_up_to()]).unwrap_or(""),
        };
        for ch in text.chars().filter(|&ch| ch != '\r') { self.insert(ch); }
    }

    pub fn hit(&mut self, x: i32, y: i32, faces: &[Face], extend: bool) -> bool {
        if extend && !self.dragging { return false; }
        let virtual_y = (y - self.page.y + self.scroll).max(0);
        let row = self.lines.partition_point(|line| line.top + line.height <= virtual_y)
            .min(self.lines.len() - 1);
        let index = self.lines[row].nearest(faces, &self.cells, x - self.page.x);
        let changed = index != self.cursor || !extend;
        self.move_to(index, extend);
        self.dragging = true;
        changed
    }

    pub fn release(&mut self) { self.dragging = false; }

    fn vertical(&mut self, faces: &[Face], delta: i32, select: bool) {
        let row = self.line_index();
        let x = self.lines[row].x_at(faces, &self.cells, self.cursor);
        let index = (row as i32 + delta).clamp(0, self.lines.len() as i32 - 1) as usize;
        let target = self.lines[index].nearest(faces, &self.cells, x);
        self.move_to(target, select);
    }

    pub fn page(&mut self, faces: &[Face], direction: i32, select: bool) {
        let index = self.line_index();
        let y = self.lines[index].top + direction * self.page.h;
        let next = self.lines.partition_point(|line| line.top <= y).saturating_sub(1);
        self.vertical(faces, next as i32 - index as i32, select);
    }

    pub fn key(&mut self, window: &Window, faces: &[Face], key: Key, modifiers: u32) -> bool {
        let control = modifiers & CTRL != 0;
        let shift = modifiers & SHIFT != 0;
        if control {
            match key {
                Key::Byte(b'a' | b'A') => { self.anchor = 0; self.cursor = self.cells.len(); }
                Key::Byte(b'n' | b'N') => return self.request(window, Action::New),
                Key::Byte(b'o' | b'O') => return self.request(window, Action::Open),
                Key::Byte(b's' | b'S') => return self.save_or_ask(window, shift, None),
                Key::Byte(b'b' | b'B') => self.toggle(BOLD),
                Key::Byte(b'i' | b'I') => self.toggle(ITALIC),
                Key::Byte(b'u' | b'U') => self.toggle(UNDERLINE),
                Key::Byte(b't' | b'T') => self.toggle(STRIKE),
                Key::Byte(b'c' | b'C') => { self.copy(); }
                Key::Byte(b'x' | b'X') => if self.copy() { self.erase(false); },
                Key::Byte(b'v' | b'V') => self.paste(),
                Key::Byte(b'+' | b'=') => self.size((self.style.size + 1).min(100)),
                Key::Byte(b'-') => self.size((self.style.size - 1).max(5)),
                Key::Home => self.move_to(0, shift),
                Key::End => self.move_to(self.cells.len(), shift),
                _ => {}
            }
            return true;
        }
        match key {
            Key::Escape if !self.status.is_empty() => self.status = b"",
            Key::Escape => return self.request(window, Action::Close),
            Key::Left => {
                let range = self.selection();
                self.move_to(if shift || range.is_empty() { self.cursor.saturating_sub(1) }
                             else { range.start }, shift);
            }
            Key::Right => {
                let range = self.selection();
                self.move_to(if shift || range.is_empty() { (self.cursor + 1).min(self.cells.len()) }
                             else { range.end }, shift);
            }
            Key::Up => self.vertical(faces, -1, shift),
            Key::Down => self.vertical(faces, 1, shift),
            Key::PageUp => self.page(faces, -1, shift),
            Key::PageDown => self.page(faces, 1, shift),
            Key::Home => self.move_to(self.lines[self.line_index()].start, shift),
            Key::End => self.move_to(self.lines[self.line_index()].end, shift),
            Key::Backspace => self.erase(true),
            Key::Delete => self.erase(false),
            Key::Enter => self.insert('\n'),
            Key::Byte(b'\t') => self.insert('\t'),
            _ => { if let Some(ch) = printable(key) { self.insert(ch); } }
        }
        true
    }
}

fn printable(key: Key) -> Option<char> {
    match key {
        Key::Byte(b @ 32..=126) => Some(char::from(b)),
        Key::Unicode(ch) if !ch.is_control() => Some(ch),
        _ => None,
    }
}

/// The name without its folder and ending
pub fn stem(path: Option<&CStr>) -> &[u8] {
    let Some(path) = path else { return t!("Untitled") };
    let name = path.to_bytes().rsplit(|&byte| byte == b'/').next().unwrap_or(b"");
    match name.iter().rposition(|&byte| byte == b'.') {
        Some(dot) if dot > 0 => &name[..dot],
        _ => name,
    }
}
