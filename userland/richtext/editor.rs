use alloc::{string::String, vec, vec::Vec};
use core::{ffi::CStr, fmt::Write, ops::Range};
use gemos::{debug_write, read_file, window::Key, write_file};

use crate::{
    font::Face,
    layout::{Line, reflow},
    rtf::{self, BOLD, Cell, ITALIC, STRIKE, Style, UNDERLINE},
};

pub const PAGE_X: i32 = 31;
pub const PAGE_Y: i32 = 103;
pub const PAGE_W: i32 = 628;
pub const PAGE_H: i32 = 321;
const CTRL: u32 = 1;
const SHIFT: u32 = 2;

#[derive(Clone, Copy, Eq, PartialEq)]
pub enum Action { New, Open, Close }

#[derive(Clone, Copy, Eq, PartialEq)]
pub enum PromptKind { Open, Save, Size }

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

pub struct Prompt {
    pub kind: PromptKind,
    pub text: String,
    pub cursor: usize,
    pub select_all: bool,
    pub replace: bool,
}

impl Prompt {
    fn new(kind: PromptKind, text: String, select_all: bool) -> Self {
        let cursor = text.len();
        Self { kind, text, cursor, select_all, replace: false }
    }

    fn key(&mut self, key: Key, control: bool) {
        self.replace = false;
        if control {
            if matches!(key, Key::Byte(b'a' | b'A')) { self.select_all = true; }
            return;
        }
        let before = self.text[..self.cursor].char_indices().next_back().map_or(0, |(i, _)| i);
        let after = self.cursor + self.text[self.cursor..].chars().next().map_or(0, char::len_utf8);
        match key {
            Key::Left => self.cursor = if self.select_all { 0 } else { before },
            Key::Right => self.cursor = if self.select_all { self.text.len() } else { after },
            Key::Home => self.cursor = 0,
            Key::End => self.cursor = self.text.len(),
            Key::Backspace | Key::Delete if self.select_all => {
                self.text.clear();
                self.cursor = 0;
            }
            Key::Backspace => {
                self.text.drain(before..self.cursor);
                self.cursor = before;
            }
            Key::Delete => { self.text.drain(self.cursor..after); }
            _ => {
                let Some(ch) = printable(key) else { return; };
                if self.kind == PromptKind::Size && !ch.is_ascii_digit() { return; }
                if self.select_all {
                    self.text.clear();
                    self.cursor = 0;
                }
                let limit = if self.kind == PromptKind::Size { 3 } else { 127 };
                if self.text.len() + ch.len_utf8() <= limit {
                    self.text.insert(self.cursor, ch);
                    self.cursor += ch.len_utf8();
                }
            }
        }
        self.select_all = false;
    }
}

pub struct Editor {
    pub cells: Vec<Cell>,
    pub lines: Vec<Line>,
    pub cursor: usize,
    pub anchor: usize,
    pub style: Style,
    pub scroll: i32,
    pub path: Option<PathName>,
    pub status: &'static str,
    pub modified: bool,
    pub font_menu: bool,
    pub size_menu: bool,
    pub prompt: Option<Prompt>,
    pub confirmation: Option<Action>,
    dragging: bool,
    relayout: bool,
}

impl Editor {
    pub fn new() -> Self {
        Self {
            cells: Vec::new(), lines: Vec::new(), cursor: 0, anchor: 0,
            style: Style::default(), scroll: 0, path: None, status: "",
            modified: false, font_menu: false, size_menu: false, prompt: None, confirmation: None,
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
            self.lines = reflow(&self.cells, faces, PAGE_W, self.style);
            self.relayout = false;
        }
        let line = &self.lines[self.line_index()];
        if line.top < self.scroll { self.scroll = line.top; }
        if line.top + line.height > self.scroll + PAGE_H {
            self.scroll = line.top + line.height - PAGE_H;
        }
    }

    fn changed(&mut self) {
        self.modified = true;
        self.relayout = true;
        self.status = "";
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
            self.status = "Document is full (16,384 characters).";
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
                self.status = "Could not read the file. The document is unchanged.";
                return;
            }
        };
        match result {
            Ok(cells) => {
                *self = Self { cells, path: Some(path), status: "Opened RTF", ..Self::new() };
                debug_write("[RICHTEXT] Opened RTF\n");
            }
            Err(error) => {
                self.status = error.message();
                debug_write("[RICHTEXT] Rejected RTF\n");
            }
        }
    }

    fn save(&mut self, path: PathName) {
        let serialized = rtf::encode(&self.cells);
        let version = serialized.as_bytes();
        if matches!(write_file(path.cstr(), version), Ok(n) if n == version.len()) {
            self.modified = false;
            self.path = Some(path);
            self.status = "Saved RTF";
            debug_write("[RICHTEXT] Saved RTF\n");
        } else {
            self.status = "Save failed. Check free disk space and the path.";
        }
    }

    pub fn save_as(&mut self, force_prompt: bool) {
        if !force_prompt && let Some(path) = self.path {
            self.save(path);
            return;
        }
        self.path_prompt(PromptKind::Save);
    }

    fn path_prompt(&mut self, kind: PromptKind) {
        let path = self.path.as_ref().and_then(|name| name.cstr().to_str().ok()).unwrap_or("/Home/");
        self.prompt = Some(Prompt::new(kind, String::from(path), false));
    }

    pub fn size_prompt(&mut self) {
        let mut value = String::new();
        let _ = write!(value, "{}", self.style.size);
        self.prompt = Some(Prompt::new(PromptKind::Size, value, true));
    }

    pub fn submit_prompt(&mut self) {
        let Some(mut prompt) = self.prompt.take() else { return; };
        if prompt.kind == PromptKind::Size {
            if let Ok(size @ 5..=100) = prompt.text.parse::<u8>() {
                self.apply(|style| style.size = size);
            } else {
                self.status = "Enter a whole size from 5 to 100 pt.";
                self.prompt = Some(prompt);
            }
            return;
        }
        let mut path = String::new();
        if !prompt.text.starts_with('/') { path.push_str("/Home/"); }
        path.push_str(&prompt.text);
        if !path.ends_with('/') && !path.as_bytes().get(path.len().saturating_sub(4)..)
            .is_some_and(|suffix| suffix.eq_ignore_ascii_case(b".rtf")) {
            path.push_str(".rtf");
        }
        if path.ends_with('/') || path.len() > 127 {
            self.status = "Enter a file name (path limit 127 bytes).";
            self.prompt = Some(prompt);
            return;
        }
        let Some(path) = PathName::new(path.as_bytes()) else { return; };
        match prompt.kind {
            PromptKind::Open => self.open(path),
            PromptKind::Save => {
                if !prompt.replace {
                    match read_file(path.cstr(), &mut [0; 2]) {
                        Err(gemos::Error(-6)) => {}
                        Ok(_) | Err(gemos::Error(-4)) => {
                            prompt.replace = true;
                            self.prompt = Some(prompt);
                            self.status = "The file exists. Confirm to replace it.";
                            return;
                        }
                        Err(_) => {
                            self.prompt = Some(prompt);
                            self.status = "Cannot check the destination path.";
                            return;
                        }
                    }
                }
                self.save(path);
            }
            PromptKind::Size => {}
        }
    }

    /// Return false only when the caller may safely leave the application.
    pub fn request(&mut self, action: Action) -> bool {
        self.font_menu = false;
        self.size_menu = false;
        if self.modified {
            self.confirmation = Some(action);
            true
        } else {
            self.perform(action)
        }
    }

    pub fn perform(&mut self, action: Action) -> bool {
        self.confirmation = None;
        match action {
            Action::New => *self = Self::new(),
            Action::Open => self.path_prompt(PromptKind::Open),
            Action::Close => return false,
        }
        true
    }

    pub fn hit(&mut self, x: i32, y: i32, faces: &[Face], extend: bool) -> bool {
        if extend && !self.dragging { return false; }
        let virtual_y = (y - PAGE_Y + self.scroll).max(0);
        let row = self.lines.partition_point(|line| line.top + line.height <= virtual_y)
            .min(self.lines.len() - 1);
        let index = self.lines[row].nearest(faces, &self.cells, x - PAGE_X);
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
        let y = self.lines[index].top + direction * PAGE_H;
        let next = self.lines.partition_point(|line| line.top <= y).saturating_sub(1);
        self.vertical(faces, next as i32 - index as i32, select);
    }

    pub fn key(&mut self, faces: &[Face], key: Key, modifiers: u32) -> bool {
        let control = modifiers & CTRL != 0;
        let shift = modifiers & SHIFT != 0;
        if let Some(action) = self.confirmation {
            return match key {
                Key::Enter => self.perform(action),
                Key::Escape => { self.confirmation = None; true }
                _ => true,
            };
        }
        if let Some(prompt) = &mut self.prompt {
            match key {
                Key::Escape => { self.prompt = None; self.status = ""; }
                Key::Enter => self.submit_prompt(),
                _ => prompt.key(key, control),
            }
            return true;
        }
        if self.font_menu || self.size_menu {
            if key == Key::Escape { self.font_menu = false; self.size_menu = false; }
            return true;
        }
        if control {
            match key {
                Key::Byte(b'a' | b'A') => { self.anchor = 0; self.cursor = self.cells.len(); }
                Key::Byte(b'n' | b'N') => return self.request(Action::New),
                Key::Byte(b'o' | b'O') => return self.request(Action::Open),
                Key::Byte(b's' | b'S') => self.save_as(shift),
                Key::Byte(b'b' | b'B') => self.toggle(BOLD),
                Key::Byte(b'i' | b'I') => self.toggle(ITALIC),
                Key::Byte(b'u' | b'U') => self.toggle(UNDERLINE),
                Key::Byte(b't' | b'T') => self.toggle(STRIKE),
                Key::Home => self.move_to(0, shift),
                Key::End => self.move_to(self.cells.len(), shift),
                _ => {}
            }
            return true;
        }
        match key {
            Key::Escape => return self.request(Action::Close),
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

pub fn filename(path: Option<&CStr>) -> &str {
    path.and_then(|path| path.to_str().ok())
        .and_then(|path| path.rsplit('/').next()).unwrap_or("Untitled.rtf")
}
