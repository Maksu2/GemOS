#![no_std]

mod view;

use core::ffi::{CStr, c_char};
use gemos::fs::{self, DirectoryEntry, DirectoryPage, NAME_BYTES, PAGE_ENTRIES, PATH_BYTES};
use gemos::t;
use gemos::theme::SIGN_TRASH;
use gemos::window::{Event, Frame, Icon, Key, MenuItem, Pointer, Sheet, Window, phrase};
use gemos::{Error, Result, debug_write};
use view::Layout;

const FIRST_WIDTH: i32 = 498;
const FIRST_HEIGHT: i32 = 346;
const PAGE_STEP: u32 = 16;
const OPEN: u32 = 1;
const RENAME: u32 = 2;
const NEW_FOLDER: u32 = 3;
const COPY: u32 = 4;
const PASTE: u32 = 5;
const DELETE: u32 = 6;
const NEW_TEXT: u32 = 7;
const OPEN_PAINT: u32 = 8;
const SET_WALLPAPER: u32 = 9;
const BACK_LIMIT: usize = 12;
const COPY_TRIES: u32 = 10;

#[derive(Clone, Copy)]
struct Path {
    bytes: [u8; PATH_BYTES],
    len: usize,
}

impl Path {
    const ROOT: Self = {
        let mut bytes = [0; PATH_BYTES];
        bytes[0] = b'/';
        Self { bytes, len: 1 }
    };

    fn home() -> Self {
        let mut path = Self::ROOT;
        let home = fs::home().to_bytes_with_nul();
        path.bytes[..home.len()].copy_from_slice(home);
        path.len = home.len() - 1;
        path
    }

    fn cstr(&self) -> &CStr {
        CStr::from_bytes_with_nul(&self.bytes[..=self.len]).expect("terminated GemFS path")
    }

    fn child(self, name: &[u8]) -> Option<Self> {
        let mut child = self;
        let start = self.len + usize::from(self.len > 1);
        let end = start + name.len();
        if end >= PATH_BYTES {
            return None;
        }
        if self.len > 1 {
            child.bytes[self.len] = b'/';
        }
        child.bytes[start..end].copy_from_slice(name);
        child.bytes[end] = 0;
        child.len = end;
        Some(child)
    }

    fn parent(mut self) -> Self {
        let slash = self.bytes[..self.len].iter().rposition(|&byte| byte == b'/').unwrap_or(0);
        self.len = slash.max(1);
        self.bytes[self.len] = 0;
        self
    }

    /// The last part of the path.
    fn name(&self) -> &[u8] {
        let bytes = &self.bytes[..self.len];
        let start = bytes.iter().rposition(|&byte| byte == b'/').map_or(0, |slash| slash + 1);
        &bytes[start..]
    }

    /// This path or one inside it.
    fn within(&self, other: &Path) -> bool {
        let (mine, theirs) = (&self.bytes[..self.len], &other.bytes[..other.len]);
        mine.starts_with(theirs) && (mine.len() == theirs.len() || mine[theirs.len()] == b'/')
    }

    fn log_opened(&self) {
        self.log(b"[EXPLORER] Opened ");
    }

    /// "[EXPLORER] <what><path>": tools/smoke.py waits for these lines.
    fn log(&self, prefix: &[u8]) {
        let mut line = [0; PATH_BYTES + 24];
        line[..prefix.len()].copy_from_slice(prefix);
        let end = prefix.len() + self.len;
        line[prefix.len()..end].copy_from_slice(&self.bytes[..self.len]);
        line[end] = b'\n';
        if let Ok(text) = core::str::from_utf8(&line[..=end]) {
            debug_write(text);
        }
    }
}

#[derive(Clone, Copy)]
enum NameAction {
    Create,
    CreateText,
    Rename(Path),
}

/// A delete waiting for the answer to its question.
#[derive(Clone, Copy)]
struct Confirm {
    path: Path,
}

/// What Copy took, for Paste.
#[derive(Clone, Copy)]
struct Clipboard {
    path: Path,
    directory: bool,
    usb: Option<fs::UsbRef>,
}

struct CopyProgress {
    clip: Clipboard,
    target: Path,
    attempt: u32,
}

const USB_DEPTH: usize = 32;

#[derive(Clone, Copy)]
struct UsbLevel {
    directory: u32,
    name: [u8; NAME_BYTES],
}

impl UsbLevel {
    const ROOT: Self = Self { directory: 0, name: [0; NAME_BYTES] };

    fn label(&self) -> &[u8] {
        &self.name[..self.name.iter().position(|byte| *byte == 0).unwrap_or(NAME_BYTES)]
    }
}

struct UsbView {
    levels: [UsbLevel; USB_DEPTH],
    depth: usize,
    media: u32,
}

impl UsbView {
    fn new() -> Self {
        Self { levels: [UsbLevel::ROOT; USB_DEPTH], depth: 0, media: 0 }
    }

    fn reference(&self, entry: u32) -> fs::UsbRef {
        fs::UsbRef { media: self.media, directory: self.levels[self.depth].directory, entry }
    }
}

struct NamePrompt {
    action: NameAction,
    name: [u8; NAME_BYTES + 4],
    len: usize,
    caret: usize,
    selected: bool,
    /// The sign of the entry that gets a new name
    sign: u32,
}

fn next_name_byte(bytes: &[u8], index: usize) -> usize {
    if index == bytes.len() { return index; }
    let len = match bytes[index] {
        0xc2..=0xdf => 2,
        0xe0..=0xef => 3,
        0xf0..=0xf4 => 4,
        _ => 1,
    };
    let end = index + len;
    if end <= bytes.len() && core::str::from_utf8(&bytes[index..end]).is_ok() { end }
    else { index + 1 }
}

fn previous_name_byte(bytes: &[u8], end: usize) -> usize {
    if end == 0 { return 0; }
    let mut candidate = end - 1;
    while candidate > 0 && end - candidate < 4 && bytes[candidate] & 0xc0 == 0x80 {
        candidate -= 1;
    }
    if next_name_byte(&bytes[..end], candidate) == end { candidate } else { end - 1 }
}

impl NamePrompt {
    fn new(action: NameAction, initial: &[u8]) -> Self {
        let mut name = [0; NAME_BYTES + 4];
        name[..initial.len()].copy_from_slice(initial);
        Self {
            action, name, len: initial.len(), caret: 0,
            selected: !initial.is_empty(), sign: 0,
        }
    }

    fn bytes(&self) -> &[u8] {
        &self.name[..self.len]
    }

    fn valid(&self) -> bool {
        let bytes = self.bytes();
        !bytes.is_empty() && bytes.len() < NAME_BYTES && bytes != b"." &&
            bytes != b".." && !bytes.contains(&b'/') && core::str::from_utf8(bytes).is_ok()
    }

    fn replace(&mut self, start: usize, end: usize, text: &[u8]) {
        let new_len = self.len - (end - start) + text.len();
        // Keep the first overflowing UTF-8 character visible so Enter can reject
        // the name rather than acting on a different, silently shortened one.
        if new_len >= self.name.len() { return; }
        self.name.copy_within(end..self.len, start + text.len());
        self.name[start..start + text.len()].copy_from_slice(text);
        self.len = new_len;
        self.caret = start + text.len();
    }

    fn edit(&mut self, key: Key) -> bool {
        let start = if self.selected { 0 } else { self.caret };
        let end = if self.selected { self.len } else { self.caret };
        match key {
            Key::Home => self.caret = 0,
            Key::End => self.caret = self.len,
            Key::Left => self.caret = previous_name_byte(self.bytes(), start),
            Key::Right if self.selected => self.caret = self.len,
            Key::Right => self.caret = next_name_byte(self.bytes(), end),
            Key::Byte(byte @ 0x20..=0x7e) => self.replace(start, end, &[byte]),
            Key::Unicode(ch) if ch >= '\u{a0}' => {
                let mut utf8 = [0; 4];
                self.replace(start, end, ch.encode_utf8(&mut utf8).as_bytes());
            }
            Key::Backspace => {
                let from = if self.selected { start } else { previous_name_byte(self.bytes(), start) };
                self.replace(from, end, b"");
            }
            Key::Delete => {
                let to = if self.selected { end } else { next_name_byte(self.bytes(), end) };
                self.replace(start, to, b"");
            }
            _ => return false,
        }
        self.name[self.len] = 0;
        self.selected = false;
        true
    }

}

#[derive(Clone, Copy)]
enum Kind {
    Directory,
    Text,
    RichText,
    Bitmap,
    Photo,
    Program,
    File,
}

impl Kind {
    fn of(entry: &DirectoryEntry) -> Self {
        let name = entry.name();
        if entry.is_directory() {
            Self::Directory
        } else if suffix(name, b".txt") || suffix(name, b".gemtext") {
            Self::Text
        } else if suffix(name, b".rtf") {
            Self::RichText
        } else if suffix(name, b".bmp") {
            Self::Bitmap
        } else if suffix(name, b".png") || suffix(name, b".jpg") || suffix(name, b".jpeg") {
            Self::Photo
        } else if suffix(name, b".elf") {
            Self::Program
        } else {
            Self::File
        }
    }
}

fn suffix(name: &[u8], extension: &[u8]) -> bool {
    name.len() >= extension.len()
        && name[name.len() - extension.len()..].eq_ignore_ascii_case(extension)
}

/// What is typed to find names in the open folder.
#[derive(Clone, Copy)]
struct Query {
    text: [u8; 24],
    len: usize,
}

impl Query {
    const EMPTY: Self = Self { text: [0; 24], len: 0 };

    fn bytes(&self) -> &[u8] { &self.text[..self.len] }

    fn push(&mut self, bytes: &[u8]) {
        if self.len + bytes.len() < self.text.len() {
            self.text[self.len..self.len + bytes.len()].copy_from_slice(bytes);
            self.len += bytes.len();
        }
    }

    fn pop(&mut self) { self.len = previous_name_byte(self.bytes(), self.len); }

    fn finds(&self, name: &[u8]) -> bool {
        self.len == 0 || name.windows(self.len).any(|part| part.eq_ignore_ascii_case(self.bytes()))
    }
}

struct Explorer {
    path: Path,
    back: [Path; BACK_LIMIT],
    back_len: usize,
    media: u32,
    usb: Option<UsbView>,
    page: DirectoryPage,
    base: u32,
    first: u32,
    selected: Option<u32>,
    last_click: Option<Pointer>,
    drag: Option<i32>,
    loaded: bool,
    generation: u32,
    width: i32,
    height: i32,
    query: Option<Query>,
    prompt: Option<NamePrompt>,
    confirm: Option<Confirm>,
    clipboard: Option<Clipboard>,
    copying: Option<CopyProgress>,
    status: [u8; 128],
    status_len: usize,
    error: bool,
    dirty: bool,
    frame: Frame,
}

impl Explorer {
    const fn new() -> Self {
        Self {
            path: Path::ROOT,
            back: [Path::ROOT; BACK_LIMIT],
            back_len: 0,
            media: 0,
            usb: None,
            page: DirectoryPage::new(),
            base: 0,
            first: 0,
            selected: None,
            last_click: None,
            drag: None,
            loaded: false,
            generation: 0,
            width: FIRST_WIDTH,
            height: FIRST_HEIGHT,
            query: None,
            prompt: None,
            confirm: None,
            clipboard: None,
            copying: None,
            status: [0; 128],
            status_len: 0,
            error: false,
            dirty: true,
            frame: Frame::new(),
        }
    }

    fn layout(&self) -> Layout {
        Layout::new(self.width, self.height, self.total(), self.can_go_back())
    }

    fn can_go_back(&self) -> bool {
        let home = fs::home().to_bytes();
        self.usb.is_some() || self.back_len > 0 ||
            (self.path.len > 1 && &self.path.bytes[..self.path.len] != home)
    }

    /// Whether names can be made here
    fn writable(&self) -> bool { self.usb.is_none() && self.media & fs::MEDIA_GEMFS != 0 }

    /// A note made of one of the interface's sentences and a name in it
    fn say(&mut self, pattern: &[u8], name: &[u8], error: bool) {
        let mut text = [0; 128];
        let text = phrase(pattern, name, &mut text);
        let len = text.len().min(self.status.len());
        self.status[..len].copy_from_slice(&text[..len]);
        self.status_len = len;
        self.error = error;
        self.dirty = true;
    }

    fn note(&mut self, text: &[u8], error: bool) {
        self.status[..text.len()].copy_from_slice(text);
        self.status_len = text.len();
        self.error = error;
        self.dirty = true;
    }

    /// Every name of the folder that holds what was typed, on one page.
    fn search(&mut self, query: Query) -> Result<()> {
        let mut found = [(0u32, 0usize); PAGE_ENTRIES];
        let mut count = 0;
        let mut first = 0;
        loop {
            self.read_page(first)?;
            let here = self.page.entries().len();
            for slot in 0..here {
                if count < PAGE_ENTRIES && query.finds(self.page.entries()[slot].name()) {
                    found[count] = (first, slot);
                    count += 1;
                }
            }
            first += here as u32;
            if here == 0 || first >= self.page.total || count == PAGE_ENTRIES { break; }
        }
        // Their pages again, in order, into one page of the matches.
        let mut kept = DirectoryPage::new();
        let mut at = u32::MAX;
        for &(page, slot) in &found[..count] {
            if at != page { self.read_page(page)?; at = page; }
            if let (Some(entry), Some(info)) = (self.page.entries().get(slot).copied(), self.page.info(slot)) {
                kept.add(entry, info);
            }
        }
        kept.generation = self.page.generation;
        self.page = kept;
        self.base = 0;
        Ok(())
    }

    fn find(&mut self, query: Option<Query>, window: &Window) {
        self.query = query;
        self.first = 0;
        self.selected = None;
        self.status_len = 0;
        self.loaded = false;
        self.refresh(window);
        if query.is_some_and(|query| query.len > 0) && self.total() > 0 { self.selected = Some(0); }
        self.dirty = true;
    }

    fn total(&self) -> u32 {
        if self.loaded { self.page.total } else { 0 }
    }

    fn entry(&self, index: u32) -> Option<&DirectoryEntry> {
        if !self.loaded {
            return None;
        }
        let slot = index.checked_sub(self.base)? as usize;
        self.page.entries().get(slot)
    }

    fn page_start(&self) -> u32 {
        let chunk = self.first - self.first % PAGE_STEP;
        if self.first - chunk + self.layout().rows > PAGE_ENTRIES as u32 {
            self.first
        } else {
            chunk
        }
    }

    fn read_page(&mut self, first: u32) -> Result<()> {
        if let Some(usb) = &mut self.usb {
            fs::usb_directory(usb.reference(0), first, &mut self.page)?;
            usb.media = self.page.generation;
            Ok(())
        } else {
            fs::read_directory(self.path.cstr(), first, &mut self.page)
        }
    }

    fn load(&mut self, window: &Window) -> Result<()> {
        let selected_inode = self.selected.and_then(|index| self.entry(index)).map(|entry| entry.inode);
        if let Some(query) = self.query {
            self.search(query)?;
        } else {
            let base = self.page_start();
            self.read_page(base)?;
            self.base = base;
        }
        if self.loaded && self.generation != self.page.generation {
            self.last_click = None;
            let _ = window.menu(0, 0, &[]);
            if self.selected.and_then(|index| self.entry(index)).map(|entry| entry.inode)
                != selected_inode
            {
                self.selected = None;
            }
        }
        self.loaded = true;
        self.generation = self.page.generation;
        self.first = self.first.min(self.layout().last_top);
        if self.query.is_none() && self.first < self.base {
            self.base = self.page_start();
            self.read_page(self.base)?;
            self.generation = self.page.generation;
        }
        self.dirty = true;
        Ok(())
    }

    fn visit(&mut self, path: Path, window: &Window) {
        if self.usb.is_none() && self.path.cstr() != path.cstr() {
            if self.back_len == BACK_LIMIT {
                self.back.copy_within(1.., 0);
                self.back_len -= 1;
            }
            self.back[self.back_len] = self.path;
            self.back_len += 1;
        }
        self.navigate(path, window);
    }

    fn go_back(&mut self, window: &Window) {
        if self.usb.is_some() {
            self.go_up(window);
        } else if self.back_len > 0 {
            self.back_len -= 1;
            self.navigate(self.back[self.back_len], window);
        } else {
            self.go_up(window);
        }
    }

    fn refresh_media(&mut self) {
        let media = fs::media();
        if self.media != media {
            self.media = media;
            self.dirty = true;
        }
    }

    fn navigate(&mut self, path: Path, window: &Window) {
        self.usb = None;
        self.query = None;
        self.path = path;
        self.first = 0;
        self.selected = None;
        self.last_click = None;
        self.drag = None;
        self.prompt = None;
        self.confirm = None;
        self.status_len = 0;
        self.loaded = false;
        let _ = window.menu(0, 0, &[]);
        match self.load(window) {
            Ok(()) => self.path.log_opened(),
            Err(err) if self.path.len > 1 && err.0 != fs::NO_DISK => {
                self.path = Path::ROOT;
                if self.load(window).is_ok() {
                    self.path.log_opened();
                }
                self.note(t!("That folder is gone"), true);
            }
            Err(err) => {
                self.generation = fs::generation();
                self.note(error_text(err), true);
            }
        }
    }

    fn refresh(&mut self, window: &Window) {
        if let Err(err) = self.load(window) {
            if self.usb.is_some() {
                self.loaded = false;
                self.note(usb_error(err), true);
            } else {
                self.navigate(self.path, window);
            }
        }
    }

    fn reset_view(&mut self, window: &Window) {
        self.query = None;
        self.base = 0;
        self.first = 0;
        self.selected = None;
        self.last_click = None;
        self.drag = None;
        self.status_len = 0;
        self.loaded = false;
        self.dirty = true;
        let _ = window.menu(0, 0, &[]);
    }

    fn switch_medium(&mut self, window: &Window) {
        if self.usb.is_some() {
            self.navigate(self.path, window);
        } else {
            self.usb = Some(UsbView::new());
            self.reset_view(window);
            self.refresh(window);
            if self.loaded {
                debug_write("[EXPLORER] USB root opened\n");
            }
        }
    }

    fn go_up(&mut self, window: &Window) {
        if let Some(usb) = &mut self.usb {
            if usb.depth == 0 {
                self.switch_medium(window);
            } else {
                usb.depth -= 1;
                self.reset_view(window);
                self.refresh(window);
            }
        } else if self.path.len > 1 {
            self.visit(self.path.parent(), window);
        }
    }

    fn open_usb(&mut self, entry: DirectoryEntry, window: &Window) {
        if !entry.is_directory() {
            self.note(t!("Copy this file to the disk to open it"), false);
            return;
        }
        let usb = self.usb.as_mut().unwrap();
        if usb.depth + 1 == USB_DEPTH {
            self.note(t!("That folder lies too deep"), true);
            return;
        }
        match fs::usb_directory(usb.reference(entry.inode), 0, &mut self.page) {
            Ok(directory) => {
                usb.depth += 1;
                let mut label = UsbLevel::ROOT;
                label.directory = directory;
                label.name[..entry.name().len()].copy_from_slice(entry.name());
                usb.levels[usb.depth] = label;
                self.reset_view(window);
                self.loaded = true;
                debug_write("[EXPLORER] USB folder opened\n");
            }
            Err(err) => self.note(usb_error(err), true),
        }
    }

    fn scroll(&mut self, top: i32, window: &Window) {
        let layout = self.layout();
        let first = top.clamp(0, layout.last_top as i32) as u32;
        if first == self.first {
            return;
        }
        self.first = first;
        self.last_click = None;
        let end = (first + layout.rows).min(self.total());
        if first < self.base || end > self.base + self.page.entries().len() as u32 {
            self.refresh(window);
        }
        self.dirty = true;
    }

    fn home_entry(&self, entry: &DirectoryEntry) -> bool {
        self.path.len == 1 && entry.is_directory() && entry.name() == &fs::home().to_bytes()[1..]
    }

    fn begin_new(&mut self, action: NameAction, window: &Window) {
        if self.usb.is_some() {
            self.note(t!("A USB stick can only be read"), true);
            return;
        }
        if self.query.is_some() { self.find(None, window); }
        if self.loaded {
            let initial: &[u8] = match action {
                NameAction::CreateText if gemos::window::polish() => "Nowy tekst.txt".as_bytes(),
                NameAction::CreateText => b"New text.txt",
                _ => b"",
            };
            // Room for one more row after the last
            let rows = self.layout().rows;
            if self.total() >= rows { self.scroll((self.total() + 1 - rows) as i32, window); }
            self.selected = None;
            self.prompt = Some(NamePrompt::new(action, initial));
            self.confirm = None;
            self.status_len = 0;
            self.dirty = true;
        }
    }

    fn selected_entry(&self) -> Option<(DirectoryEntry, Path)> {
        let entry = self.selected.and_then(|index| self.entry(index)).copied()?;
        let path = self.path.child(entry.name())?;
        Some((entry, path))
    }

    fn begin_delete(&mut self, window: &Window) {
        if self.usb.is_some() {
            self.note(t!("A USB stick can only be read"), true);
            return;
        }
        let Some((entry, path)) = self.selected_entry() else { return; };
        if self.home_entry(&entry) {
            self.note(t!("Home stays"), true);
        } else if matches!(Kind::of(&entry), Kind::Program) {
            self.say(t!("% is a program and stays"), entry.name(), true);
        } else {
            self.prompt = None;
            let mut title = [0; 128];
            let text = if entry.is_directory() { t!("Everything in it goes too, for good.") }
                       else { t!("It will be gone for good.") };
            let sheet = Sheet::ask(SIGN_TRASH, true, phrase(t!("Delete %?"), entry.name(), &mut title),
                                   text, &[t!("Delete"), t!("Cancel")]);
            if window.sheet(&sheet).is_ok() {
                self.confirm = Some(Confirm { path });
            }
            self.status_len = 0;
            self.dirty = true;
        }
    }

    fn submit_delete(&mut self, window: &Window) {
        let Some(confirm) = self.confirm.take() else { return; };
        match fs::delete(confirm.path.cstr()) {
            Ok(()) => {
                self.selected = None;
                confirm.path.log(b"[EXPLORER] Deleted ");
                self.say(t!("Deleted %"), confirm.path.name(), false);
                self.refresh(window);
            }
            Err(err) => self.note(error_text(err), true),
        }
        self.dirty = true;
    }

    fn cancel_confirm(&mut self) {
        self.confirm = None;
        self.status_len = 0;
        self.dirty = true;
    }

    fn copy_selected(&mut self) {
        if let Some(usb) = &self.usb {
            let Some(entry) = self.selected.and_then(|index| self.entry(index)).copied() else {
                return;
            };
            if matches!(Kind::of(&entry), Kind::Program) {
                self.note(t!("Programs come in packages: open Versions"), true);
                return;
            }
            let Some(path) = Path::ROOT.child(entry.name()) else { return; };
            self.clipboard = Some(Clipboard {
                path, directory: entry.is_directory(), usb: Some(usb.reference(entry.inode)),
            });
            self.say(t!("% copied"), entry.name(), false);
            return;
        }
        let Some((entry, path)) = self.selected_entry() else { return; };
        if matches!(Kind::of(&entry), Kind::Program) {
            self.say(t!("% is a program and stays"), entry.name(), true);
            return;
        }
        self.clipboard = Some(Clipboard { path, directory: entry.is_directory(), usb: None });
        self.say(t!("% copied"), entry.name(), false);
    }

    /// The name of attempt `n`: the name itself, then "a copy.txt",
    /// "a copy 2.txt" and so on, shortened to fit.
    fn copy_name(name: &[u8], directory: bool, n: u32, out: &mut [u8; NAME_BYTES]) -> usize {
        if n == 0 {
            out[..name.len()].copy_from_slice(name);
            return name.len();
        }
        let dot = if directory { None } else { name.iter().rposition(|&byte| byte == b'.') };
        let (stem, extension) = match dot {
            Some(dot) if dot > 0 => name.split_at(dot),
            _ => (name, &b""[..]),
        };
        let mut tail = [0u8; 12];
        let word: &[u8] = if gemos::window::polish() { b" kopia" } else { b" copy" };
        let mut tail_len = word.len();
        tail[..tail_len].copy_from_slice(word);
        if n > 1 {
            tail[tail_len] = b' ';
            tail[tail_len + 1] = b'0' + (n % 10) as u8;
            tail_len += 2;
        }
        let room = NAME_BYTES - 1 - tail_len - extension.len();
        let stem = &stem[..stem.len().min(room)];
        let mut len = 0;
        for part in [stem, &tail[..tail_len], extension] {
            out[len..len + part.len()].copy_from_slice(part);
            len += part.len();
        }
        len
    }

    fn paste(&mut self) {
        if self.usb.is_some() {
            self.note(t!("A USB stick can only be read"), true);
            return;
        }
        let Some(clip) = self.clipboard else {
            self.note(t!("Copy something first"), true);
            return;
        };
        if !self.loaded {
            return;
        }
        if clip.usb.is_none() && clip.directory && self.path.within(&clip.path) {
            self.note(t!("A folder cannot go into itself"), true);
            return;
        }
        self.start_copy(clip, 0);
    }

    fn start_copy(&mut self, clip: Clipboard, attempt: u32) {
        if attempt == COPY_TRIES {
            self.note(t!("There are too many copies of it"), true);
            return;
        }
        let mut name = [0u8; NAME_BYTES];
        let len = Self::copy_name(clip.path.name(), clip.directory, attempt, &mut name);
        let Some(target) = self.path.child(&name[..len]) else {
            self.note(t!("The name is too long"), true);
            return;
        };
        if fs::copy_start(clip.path.cstr(), clip.usb, target.cstr()).is_err() {
            self.note(t!("Something is being copied already"), true);
            return;
        }
        self.copying = Some(CopyProgress { clip, target, attempt });
        let detail = t!("Copying… Esc stops it");
        self.note(detail, false);
        debug_write("[EXPLORER] Copy started\n");
    }

    fn finish_copy(&mut self, window: &Window) {
        let result = fs::copy_pending();
        if matches!(result, Ok(true)) {
            return;
        }
        let Some(copy) = self.copying.take() else { return };
        match result {
            Ok(false) => {
                copy.target.log(b"[EXPLORER] Pasted ");
                self.say(t!("% is here"), copy.target.name(), false);
                self.refresh(window);
            }
            Err(err) if err.0 == fs::NAME_IN_USE => self.start_copy(copy.clip, copy.attempt + 1),
            Err(err) if err.0 == fs::COPY_CANCELLED => {
                debug_write("[EXPLORER] Copy cancelled\n");
                self.note(t!("Copying cancelled"), false);
                self.refresh(window);
            }
            Err(err) => {
                let message = if copy.clip.usb.is_some() {
                    debug_write("[EXPLORER] USB copy failed\n");
                    usb_error(err)
                } else {
                    error_text(err)
                };
                self.note(message, true);
            }
            Ok(true) => {}
        }
    }

    fn copying_event(&mut self, event: Event) {
        match event {
            Event::Key { key: Key::Escape, .. } => {
                if fs::copy_cancel().is_ok() {
                    self.note(t!("Cancelling…"), false);
                }
            }
            Event::Resize { width, height } => {
                self.width = width;
                self.height = height;
                self.dirty = true;
            }
            _ => {}
        }
    }

    fn begin_rename(&mut self) {
        if self.usb.is_some() {
            self.note(t!("A USB stick can only be read"), true);
            return;
        }
        let Some(entry) = self.selected.and_then(|index| self.entry(index)).copied() else {
            return;
        };
        if self.home_entry(&entry) {
            self.note(t!("Home keeps its name"), true);
        } else if let Some(path) = self.path.child(entry.name()) {
            let mut prompt = NamePrompt::new(NameAction::Rename(path), entry.name());
            prompt.sign = view::sign_of(&entry);
            self.prompt = Some(prompt);
            self.confirm = None;
            self.status_len = 0;
            self.dirty = true;
        } else {
            self.say(t!("The name % is too long"), entry.name(), true);
        }
    }

    fn submit_name(&mut self, window: &Window) {
        let Some(prompt) = &self.prompt else { return; };
        if !prompt.valid() {
            let message: &[u8] = if prompt.len >= NAME_BYTES {
                t!("The name is too long")
            } else {
                t!("That name will not do")
            };
            self.note(message, true);
            return;
        }
        let mut text_name = [0u8; NAME_BYTES + 4];
        let result = match prompt.action {
            NameAction::Create => match self.path.child(prompt.bytes()) {
                Some(path) => fs::create_directory(path.cstr()),
                None => {
                    self.note(t!("The name is too long"), true);
                    return;
                }
            },
            NameAction::CreateText => {
                // A name without an extension gets .txt, as in the editor.
                let bytes = prompt.bytes();
                let mut len = bytes.len();
                text_name[..len].copy_from_slice(bytes);
                if !bytes.contains(&b'.') {
                    text_name[len..len + 4].copy_from_slice(b".txt");
                    len += 4;
                }
                if len >= NAME_BYTES {
                    self.note(t!("The name is too long"), true);
                    return;
                }
                let Some(path) = self.path.child(&text_name[..len]) else {
                    self.note(t!("The name is too long"), true);
                    return;
                };
                let mut probe = [0u8; 1];
                if gemos::read_file(path.cstr(), &mut probe).is_ok() {
                    Err(Error(fs::NAME_IN_USE))
                } else {
                    gemos::write_file(path.cstr(), b"").and_then(|_| {
                        path.log(b"[EXPLORER] Created ");
                        fs::open(path.cstr())
                    })
                }
            }
            NameAction::Rename(path) => {
                let name = CStr::from_bytes_with_nul(&prompt.name[..=prompt.len])
                    .expect("terminated GemFS name");
                fs::rename(path.cstr(), name)
            }
        };
        match result {
            Ok(()) => {
                let prompt = self.prompt.take().expect("active name prompt");
                self.selected = None;
                let created = if matches!(prompt.action, NameAction::CreateText) {
                    &text_name[..text_name.iter().position(|&byte| byte == 0).unwrap_or(0)]
                } else {
                    prompt.bytes()
                };
                self.refresh(window);
                self.show(created, window);
                debug_write("[EXPLORER] Named\n");
            }
            Err(err) => self.note(error_text(err), true),
        }
    }

    /// Choose the entry with this name and bring it into view.
    fn show(&mut self, name: &[u8], window: &Window) {
        let mut first = 0;
        while first < self.total() {
            let mut page = DirectoryPage::new();
            if self.usb.is_some() || fs::read_directory(self.path.cstr(), first, &mut page).is_err() { return; }
            if let Some(slot) = page.entries().iter().position(|entry| entry.name() == name) {
                self.choose(first + slot as u32, window);
                return;
            }
            if page.entries().is_empty() { return; }
            first += page.entries().len() as u32;
        }
    }

    fn choose(&mut self, index: u32, window: &Window) {
        if index >= self.total() { return; }
        let rows = self.layout().rows.max(1);
        if index < self.first {
            self.scroll(index as i32, window);
        } else if index >= self.first + rows {
            self.scroll((index + 1 - rows) as i32, window);
        }
        self.selected = Some(index);
        self.status_len = 0;
        self.dirty = true;
    }

    fn cancel_name(&mut self) {
        self.prompt = None;
        self.status_len = 0;
        self.dirty = true;
    }

    fn open_selected(&mut self, window: &Window) {
        let Some(entry) = self.selected.and_then(|index| self.entry(index)).copied() else {
            return;
        };
        if self.usb.is_some() {
            self.open_usb(entry, window);
            return;
        }
        let Some(path) = self.path.child(entry.name()) else {
            self.say(t!("The name % is too long"), entry.name(), true);
            return;
        };
        self.last_click = None;
        match Kind::of(&entry) {
            Kind::Directory => self.visit(path, window),
            Kind::RichText => {
                self.selected = None;
                match fs::open(path.cstr()) {
                    Ok(()) => {}
                    Err(Error(-6)) => self.note(t!("Install Rich Text in Versions first"), true),
                    Err(_) => self.say(t!("% did not open"), entry.name(), true),
                }
            }
            Kind::Text | Kind::Bitmap | Kind::Photo | Kind::Program => {
                self.selected = None;
                if fs::open(path.cstr()).is_err() {
                    self.say(t!("% did not start"), entry.name(), true);
                }
            }
            Kind::File => self.say(t!("No program opens %"), entry.name(), true),
        }
        self.dirty = true;
    }

    fn open_image_as(&mut self, action: u32) {
        if self.usb.is_some() { return; }
        let Some((entry, path)) = self.selected_entry() else { return; };
        if !matches!(Kind::of(&entry), Kind::Bitmap | Kind::Photo) { return; }
        match fs::open_as(path.cstr(), action) {
            Ok(()) if action == fs::OPEN_WALLPAPER =>
                self.say(t!("% becomes the wallpaper"), entry.name(), false),
            Ok(()) => {}
            Err(err) => self.note(error_text(err), true),
        }
    }

    fn right_press(&mut self, point: Pointer, window: &Window) {
        self.last_click = None;
        let layout = self.layout();
        if !self.loaded || self.prompt.is_some() || self.confirm.is_some() ||
            !layout.content.contains(point.x, point.y)
        {
            return;
        }
        let row = layout.row_at(point.y);
        let index = self.first + row;
        self.status_len = 0;
        self.dirty = true;
        if row < layout.rows && let Some(entry) = self.entry(index).copied() {
            self.selected = Some(index);
            let open = MenuItem::new(OPEN, t!("Open"));
            let rename = MenuItem::new(RENAME, t!("Rename"));
            let copy = MenuItem::new(COPY, t!("Copy"));
            let delete = MenuItem::new(DELETE, t!("Delete"));
            if self.usb.is_some() {
                if entry.is_directory() {
                    let _ = window.menu(point.x, point.y, &[open, copy]);
                } else {
                    let _ = window.menu(point.x, point.y, &[copy]);
                }
            } else if self.home_entry(&entry) {
                let _ = window.menu(point.x, point.y, &[open, copy]);
            } else {
                let kind = Kind::of(&entry);
                let mut items = [open; 6];
                let mut count = usize::from(!matches!(kind, Kind::File));
                if matches!(kind, Kind::Bitmap | Kind::Photo) {
                    items[count] = MenuItem::new(OPEN_PAINT, t!("Open in Paint"));
                    items[count + 1] = MenuItem::new(SET_WALLPAPER, t!("Set as wallpaper"));
                    count += 2;
                }
                let writable = !matches!(kind, Kind::Program) &&
                    index.checked_sub(self.base).and_then(|i| self.page.info(i as usize))
                        .is_some_and(|info| info.known() && !info.system());
                if writable {
                    items[count..count + 3].copy_from_slice(&[rename, copy, delete]);
                    count += 3;
                }
                let _ = window.menu(point.x, point.y, &items[..count]);
            }
        } else if self.usb.is_none() && (index >= self.total() || row >= layout.rows) {
            self.selected = None;
            let folder = MenuItem::new(NEW_FOLDER, t!("New folder"));
            let text = MenuItem::new(NEW_TEXT, t!("New text"));
            if self.clipboard.is_some() {
                let _ = window.menu(point.x, point.y, &[folder, text, MenuItem::new(PASTE, t!("Paste"))]);
            } else {
                let _ = window.menu(point.x, point.y, &[folder, text]);
            }
        }
    }

    fn left_press(&mut self, point: Pointer, window: &Window) {
        let layout = self.layout();
        let last = self.last_click.take();
        if let Some(prompt) = &mut self.prompt {
            let row = match prompt.action {
                NameAction::Rename(_) => self.selected.map_or(0, |index| index.saturating_sub(self.first)),
                _ => self.page.total - self.first.min(self.page.total),
            };
            let field = layout.field(row);
            if field.contains(point.x, point.y) {
                let start = view::visible_name(prompt, field.w);
                let x = point.x - field.x - 10;
                let mut caret = start;
                while caret < prompt.len {
                    let next = next_name_byte(prompt.bytes(), caret);
                    if gemos::window::text_width(&prompt.name[start..next], view::FONT) > x {
                        break;
                    }
                    caret = next;
                }
                prompt.caret = caret;
                prompt.selected = false;
                self.dirty = true;
                return;
            }
            // Elsewhere the name is taken as it stands, like in the editor
            self.submit_name(window);
            if self.prompt.is_some() { return; }
        }
        self.status_len = 0;
        self.dirty = true;
        if layout.back.contains(point.x, point.y) && self.can_go_back() {
            self.go_back(window);
        } else if layout.find.contains(point.x, point.y) {
            let query = if self.query.is_some() { None } else { Some(Query::EMPTY) };
            self.find(query, window);
        } else if layout.new_folder.contains(point.x, point.y) && self.usb.is_none() {
            self.begin_new(NameAction::Create, window);
        } else if layout.home.contains(point.x, point.y) && self.media & fs::MEDIA_GEMFS != 0 {
            self.visit(Path::home(), window);
        } else if layout.system.contains(point.x, point.y) && self.media & fs::MEDIA_GEMFS != 0 {
            self.visit(Path::ROOT, window);
        } else if layout.usb.contains(point.x, point.y) &&
                  self.media & fs::MEDIA_USB != 0 && self.usb.is_none() {
            self.switch_medium(window);
        } else if layout.cd(self.media).contains(point.x, point.y) && self.media & fs::MEDIA_CD != 0 {
            if let Err(err) = fs::open_as(c"", fs::OPEN_VERSIONS) {
                self.note(error_text(err), true);
            }
        } else if layout.last_top > 0 && layout.track.contains(point.x, point.y) {
            let thumb = layout.thumb(self.first, self.total());
            if thumb.contains(point.x, point.y) {
                self.drag = Some(point.y - thumb.y);
            } else {
                let page = layout.rows as i32;
                let delta = if point.y < thumb.y { -page } else { page };
                self.scroll(self.first as i32 + delta, window);
            }
        } else if layout.list.contains(point.x, point.y) {
            let index = self.first + layout.row_at(point.y);
            if self.entry(index).is_some() {
                let twice = last.is_some_and(|last| {
                    point.time_ms.wrapping_sub(last.time_ms) <= 500
                        && (last.x - point.x).abs() <= 5
                        && (last.y - point.y).abs() <= 5
                });
                if self.selected == Some(index) && twice {
                    self.open_selected(window);
                } else {
                    self.selected = Some(index);
                    self.last_click = Some(point);
                }
            } else if index >= self.total() {
                self.selected = None;
            }
        }
    }

    fn drag_to(&mut self, point: Pointer, window: &Window) {
        let Some(offset) = self.drag else { return; };
        let layout = self.layout();
        if layout.last_top == 0 {
            return;
        }
        let thumb = layout.thumb(self.first, self.total());
        let span = layout.track.h - thumb.h;
        if span > 0 {
            let delta = (point.y - layout.track.y - offset).clamp(0, span);
            self.scroll((delta * layout.last_top as i32 + span / 2) / span, window);
        }
    }

    fn key(&mut self, key: Key, control: bool, alt: bool, window: &Window) {
        self.last_click = None;
        if let Some(prompt) = &mut self.prompt {
            match key {
                Key::Escape => self.cancel_name(),
                Key::Enter => self.submit_name(window),
                Key::Byte(b'a' | b'A') if control => {
                    prompt.caret = 0;
                    prompt.selected = true;
                    self.dirty = true;
                }
                _ if !control && !alt && prompt.edit(key) => {
                    self.status_len = 0;
                    self.dirty = true;
                }
                _ => {}
            }
            return;
        }
        let layout = self.layout();
        let top = self.first as i32;
        let page = layout.rows as i32;
        match key {
            Key::Up => self.choose(self.selected.map_or(0, |index| index.saturating_sub(1)), window),
            Key::Down => self.choose(self.selected.map_or(0, |index| (index + 1).min(self.total().max(1) - 1)), window),
            Key::PageUp => self.scroll(top - page, window),
            Key::PageDown => self.scroll(top + page, window),
            Key::Home => self.scroll(0, window),
            Key::End => self.scroll(layout.last_top as i32, window),
            Key::Enter => self.open_selected(window),
            Key::F2 => self.begin_rename(),
            Key::Delete => self.begin_delete(window),
            Key::Byte(b'c' | b'C') if control => self.copy_selected(),
            Key::Byte(b'v' | b'V') if control => self.paste(),
            Key::Escape if self.query.is_some() => self.find(None, window),
            Key::Backspace if self.query.is_some() => {
                let mut query = self.query.unwrap_or(Query::EMPTY);
                if query.len == 0 { self.find(None, window); } else { query.pop(); self.find(Some(query), window); }
            }
            Key::Backspace => self.go_up(window),
            Key::Left if alt => self.go_back(window),
            Key::Byte(b'u' | b'U') if control => self.switch_medium(window),
            Key::Byte(b'r' | b'R') if self.usb.is_some() && control => {
                self.usb = Some(UsbView::new());
                self.reset_view(window);
                self.refresh(window);
            }
            Key::Byte(byte @ 0x21..=0x7e) if !control && !alt => {
                let mut query = self.query.unwrap_or(Query::EMPTY);
                query.push(&[byte]);
                self.find(Some(query), window);
            }
            Key::Byte(b' ') if self.query.is_some() => {
                let mut query = self.query.unwrap_or(Query::EMPTY);
                query.push(b" ");
                self.find(Some(query), window);
            }
            Key::Unicode(ch) if ch >= '\u{a0}' => {
                let mut query = self.query.unwrap_or(Query::EMPTY);
                let mut utf8 = [0; 4];
                query.push(ch.encode_utf8(&mut utf8).as_bytes());
                self.find(Some(query), window);
            }
            _ => {}
        }
    }

    fn event(&mut self, event: Event, window: &Window) {
        match event {
            Event::Key { key, control, alt, .. } => self.key(key, control, alt, window),
            Event::LeftPress(point) => self.left_press(point, window),
            Event::RightPress(point) => self.right_press(point, window),
            Event::PointerMove(point) => self.drag_to(point, window),
            Event::LeftRelease => self.drag = None,
            Event::Resize { width, height } => {
                self.width = width;
                self.height = height;
                self.first = self.first.min(self.layout().last_top);
                if self.loaded { self.refresh(window); }
                self.dirty = true;
            }
            Event::Answer(1) => self.submit_delete(window),
            Event::Answer(_) => self.cancel_confirm(),
            Event::Menu(OPEN) => self.open_selected(window),
            Event::Menu(OPEN_PAINT) => self.open_image_as(fs::OPEN_PAINT),
            Event::Menu(SET_WALLPAPER) => self.open_image_as(fs::OPEN_WALLPAPER),
            Event::Menu(RENAME) => self.begin_rename(),
            Event::Menu(NEW_FOLDER) => self.begin_new(NameAction::Create, window),
            Event::Menu(NEW_TEXT) => self.begin_new(NameAction::CreateText, window),
            Event::Menu(COPY) => self.copy_selected(),
            Event::Menu(PASTE) => self.paste(),
            Event::Menu(DELETE) => self.begin_delete(window),
            #[cfg(gemos_selftest)]
            Event::Menu(u32::MAX) => panic!("Explorer self-test panic"),
            _ => {}
        }
    }
}

fn usb_error(error: Error) -> &'static [u8] {
    match error.0 {
        -10 => t!("There is no stick GemOS can read"),
        -12 => t!("The stick is not FAT, or is damaged"),
        -6 => t!("The stick changed: open it again"),
        -1 => t!("A name on the stick does not fit here"),
        _ => error_text(error),
    }
}

fn error_text(error: Error) -> &'static [u8] {
    match error.0 {
        fs::NO_DISK => t!("There is no disk with GemOS"),
        fs::NAME_IN_USE => t!("That name is taken"),
        -4 => t!("The disk is full"),
        -6 => t!("It is not there any more"),
        -7 => t!("This belongs to GemOS and stays"),
        _ => t!("That did not work"),
    }
}

// The retained drawing list and directory page live outside the 8 KiB stack.
static mut EXPLORER: Explorer = Explorer::new();

fn run() -> Result<()> {
    let window = Window::open_whole(c"\x01Files", FIRST_WIDTH as u32, FIRST_HEIGHT as u32, Icon::Folder)?;
    // GemOS starts one thread in the process. Only this event loop uses the state.
    let explorer = unsafe { &mut *(&raw mut EXPLORER) };
    explorer.refresh_media();
    explorer.navigate(Path::home(), &window);
    loop {
        if explorer.dirty {
            // A refused frame keeps the last one on screen; the next change
            // draws again.
            if view::render(explorer, &window).is_err() {
                debug_write("[EXPLORER] The kernel refused a frame\n");
            }
            explorer.dirty = false;
        }
        // During a copy don't issue synchronous directory calls. Input
        // and resize events still arrive, and Esc can request a rollback.
        let copying = explorer.copying.is_some();
        let event = window.wait_event(if copying { 100 } else { 750 })?;
        if matches!(event, Some(Event::CloseRequested)) {
            return Ok(());
        }
        if copying {
            if let Some(event) = event {
                explorer.copying_event(event);
            }
            explorer.finish_copy(&window);
        } else {
            if event.is_none() { explorer.refresh_media(); }
            if explorer.usb.is_none() && explorer.generation != fs::generation() {
                explorer.refresh(&window);
            }
            if let Some(event) = event {
                explorer.event(event, &window);
            }
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn main(_argc: i32, _argv: *const *const c_char) -> i32 {
    match run() {
        Ok(()) => 0,
        Err(_) => {
            debug_write("[EXPLORER] Could not run the window\n");
            1
        }
    }
}
