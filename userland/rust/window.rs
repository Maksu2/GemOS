use super::{Error, INVALID, RawEvent, Result, syscall_result};
use core::ffi::{CStr, c_char};

const DRAW_LIMIT: usize = 192;
const TEXT_BYTES: usize = 128;
const MENU_LIMIT: usize = 8;
const MENU_LABEL_BYTES: usize = 32;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Key {
    Byte(u8),
    Unicode(char),
    Backspace,
    Enter,
    Escape,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    F2,
    Delete,
}

impl Key {
    pub(crate) fn from_character(character: u32) -> Self {
        const MAPPED: [Key; 13] = [
            Key::Backspace, Key::Enter, Key::Escape, Key::Up, Key::Down, Key::Left,
            Key::Right, Key::Home, Key::End, Key::PageUp, Key::PageDown, Key::F2,
            Key::Delete,
        ];
        // The immutable table is emitted from the GemOS C key ABI.
        let codes = unsafe { gemos_rust_window_keys };
        match codes.iter().position(|&code| u32::from(code) == character) {
            Some(index) => MAPPED[index],
            None if character < 0x80 => Key::Byte(character as u8),
            None => Key::Unicode(char::from_u32(character).unwrap_or('\u{fffd}')),
        }
    }
}

#[derive(Clone, Copy, Debug)]
pub struct Pointer {
    pub x: i32,
    pub y: i32,
    pub time_ms: u32,
}

#[derive(Clone, Copy, Debug)]
pub enum Event {
    Key { key: Key, control: bool, alt: bool, shift: bool },
    CloseRequested,
    LeftPress(Pointer),
    RightPress(Pointer),
    PointerMove(Pointer),
    LeftRelease,
    Resize { width: i32, height: i32 },
    Menu(u32),
    /// GemFS changed since this window last heard of it.
    FsChanged,
    /// A sheet was answered: the number of the button, 0 when cancelled.
    Answer(u32),
    /// The colours of the system changed: `color` gives new ones.
    Colors,
}

#[derive(Clone, Copy)]
pub struct Rect {
    pub x: i32,
    pub y: i32,
    pub w: i32,
    pub h: i32,
}

impl Rect {
    pub const fn new(x: i32, y: i32, w: i32, h: i32) -> Self {
        Self { x, y, w, h }
    }

    pub fn contains(self, x: i32, y: i32) -> bool {
        x >= self.x && x < self.x + self.w && y >= self.y && y < self.y + self.h
    }
}

#[repr(u32)]
#[derive(Clone, Copy)]
pub enum Icon {
    Folder = 1,
    Text = 2,
    Program = 3,
    File = 4,
    Package = 5,
    Floppy = 6,
    System = 7,
    Versions = 8,
    Setup = 9,
    Disk = 10,
    Cd = 11,
    Usb = 12,
    Paint = 13,
    Photos = 14,
    RichText = 15,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct DrawCommand {
    kind: u32,
    area: RectAbi,
    color: u32,
    value: u32,
    text: [u8; TEXT_BYTES],
}

#[repr(C)]
#[derive(Clone, Copy)]
struct RectAbi {
    x: i32,
    y: i32,
    w: i32,
    h: i32,
}

impl DrawCommand {
    const EMPTY: Self = Self {
        kind: 0,
        area: RectAbi { x: 0, y: 0, w: 0, h: 0 },
        color: 0,
        value: 0,
        text: [0; TEXT_BYTES],
    };
}

fn label<const N: usize>(bytes: &[u8]) -> [u8; N] {
    let mut out = [0; N];
    let mut count = bytes.len().min(N - 1);
    if count < bytes.len() {
        while count > 0 && bytes[count] & 0xc0 == 0x80 {
            count -= 1;
        }
    }
    out[..count].copy_from_slice(&bytes[..count]);
    out
}

/// Retained drawing commands in client-relative logical pixels.
pub struct Frame {
    commands: [DrawCommand; DRAW_LIMIT],
    count: usize,
    overflowed: bool,
}

impl Frame {
    pub const fn new() -> Self {
        Self { commands: [DrawCommand::EMPTY; DRAW_LIMIT], count: 0, overflowed: false }
    }

    pub fn clear(&mut self) {
        self.count = 0;
        self.overflowed = false;
    }

    fn push(&mut self, kind: u32, rect: Rect, color: u32, value: u32, text: &[u8]) {
        let Some(command) = self.commands.get_mut(self.count) else {
            self.overflowed = true;
            return;
        };
        *command = DrawCommand {
            kind,
            area: RectAbi { x: rect.x, y: rect.y, w: rect.w, h: rect.h },
            color,
            value,
            text: label(text),
        };
        self.count += 1;
    }

    pub fn fill(&mut self, rect: Rect, color: u32) {
        if rect.w > 0 && rect.h > 0 {
            self.push(1, rect, color, 0, b"");
        }
    }

    pub fn round(&mut self, rect: Rect, radius: u32, color: u32) {
        if rect.w > 0 && rect.h > 0 {
            self.push(5, rect, color, radius, b"");
        }
    }

    pub fn chrome(&mut self, rect: Rect) {
        if rect.w > 0 && rect.h > 0 {
            self.push(6, rect, 0, 0, b"");
        }
    }

    pub fn ghost(&mut self, rect: Rect) {
        if rect.w > 0 && rect.h > 0 {
            self.push(7, rect, 0, 0, b"");
        }
    }

    pub fn outline(&mut self, rect: Rect, color: u32) {
        if rect.w > 0 && rect.h > 0 {
            self.push(2, rect, color, 0, b"");
        }
    }

    pub fn text(&mut self, x: i32, y: i32, width: i32, size: u32, color: u32, text: &[u8]) {
        if width > 0 && !text.is_empty() {
            self.push(3, Rect::new(x, y, width, 0), color, size, text);
        }
    }

    /// Text in the middle of a box's height; size: theme::TEXT, STRONG, ...
    pub fn label(&mut self, rect: Rect, size: u32, align: Align, color: u32, text: &[u8]) {
        if rect.w > 0 && rect.h > 0 && !text.is_empty() {
            self.push(18, rect, color, size | align as u32, text);
        }
    }

    /// A sign in the colour given, or in its own.
    pub fn sign(&mut self, x: i32, y: i32, size: i32, sign: u32, color: u32) {
        self.push(19, Rect::new(x, y, size, size), color, sign, b"");
    }

    pub fn picture(&mut self, x: i32, y: i32, size: i32, sign: u32) {
        self.push(19, Rect::new(x, y, size, size), 0, sign | 256, b"");
    }

    /// The system's controls. They light up under the pointer by themselves.
    pub fn button(&mut self, rect: Rect, look: u32, text: &[u8]) { self.control(8, rect, 0, look, text); }
    pub fn tool(&mut self, rect: Rect, look: u32, sign: u32) { self.control(9, rect, sign, look, b""); }
    pub fn row(&mut self, rect: Rect, look: u32) { self.control(10, rect, 0, look, b""); }
    pub fn field(&mut self, rect: Rect, look: u32, text: &[u8]) { self.control(11, rect, 0, look, text); }
    pub fn segment(&mut self, rect: Rect, look: u32, text: &[u8]) { self.control(12, rect, 0, look, text); }
    pub fn pulldown(&mut self, rect: Rect, look: u32, text: &[u8]) { self.control(17, rect, 0, look, text); }
    pub fn progress(&mut self, rect: Rect, promille: u32) { self.control(16, rect, 0, promille.min(1000), b""); }
    pub fn check(&mut self, rect: Rect, look: u32, text: &[u8]) { self.control(14, rect, 0, look, text); }
    /// Part of the window's own pixels, from (left, top) in them.
    pub fn pixels(&mut self, rect: Rect, left: u32, top: u32) { self.control(22, rect, left | top << 16, 0, b""); }
    /// A sheet of the program's own over the window.
    pub fn sheet(&mut self, rect: Rect) { self.control(21, rect, 0, 0, b""); }

    fn control(&mut self, kind: u32, rect: Rect, color: u32, value: u32, text: &[u8]) {
        if rect.w > 0 && rect.h > 0 {
            self.push(kind, rect, color, value, text);
        }
    }

    pub fn icon(&mut self, x: i32, y: i32, icon: Icon, color: u32) {
        self.push(4, Rect::new(x, y, 0, 0), color, icon as u32, b"");
    }
}

#[repr(u32)]
#[derive(Clone, Copy)]
pub enum Align { Left = 0, Middle = 512, Right = 1024 }

/// How a control looks (GEMOS_LOOK_* in window_abi.h)
pub mod look {
    pub const PLAIN: u32 = 0;
    pub const MAIN: u32 = 1;
    pub const ASKS: u32 = 2;
    pub const RED: u32 = 3;
    pub const CHOSEN: u32 = 16;
    pub const OFF: u32 = 32;
    pub const FOCUS: u32 = 64;
    pub const HINT: u32 = 128;
    pub const SEARCH: u32 = 256;
}

/// Marks a text of the interface: the system shows it in the chosen
/// language (assets/words.tsv).
#[macro_export]
macro_rules! t {
    ($text:literal) => { concat!("\u{1}", $text).as_bytes() };
}

/// A sentence with a name in it: `phrase(t!("Delete %?"), name, &mut buffer)`.
pub fn phrase<'a>(pattern: &[u8], name: &[u8], out: &'a mut [u8; TEXT_BYTES]) -> &'a [u8] {
    let room = TEXT_BYTES - 2 - pattern.len();
    let mut count = name.len().min(room);
    while count < name.len() && count > 0 && name[count] & 0xc0 == 0x80 {
        count -= 1;
    }
    out[..pattern.len()].copy_from_slice(pattern);
    out[pattern.len()] = 2;
    out[pattern.len() + 1..pattern.len() + 1 + count].copy_from_slice(&name[..count]);
    &out[..pattern.len() + 1 + count]
}

/// A question, Open or Save as, drawn and run by the system (sheet_abi.h).
#[repr(C)]
pub struct Sheet {
    kind: u32,
    sign: u32,
    danger: u32,
    title: [u8; 96],
    text: [u8; 160],
    buttons: [[u8; 32]; 3],
    path: [u8; 128],
    endings: [u8; 32],
}

impl Sheet {
    const fn empty(kind: u32) -> Self {
        Self { kind, sign: 0, danger: 0, title: [0; 96], text: [0; 160], buttons: [[0; 32]; 3],
               path: [0; 128], endings: [0; 32] }
    }

    /// The first button is the one Enter takes, the last one Escape.
    pub fn ask(sign: u32, danger: bool, title: &[u8], text: &[u8], buttons: &[&[u8]]) -> Self {
        let mut sheet = Self::empty(0);
        sheet.sign = sign;
        sheet.danger = danger.into();
        sheet.title = label(title);
        sheet.text = label(text);
        for (to, from) in sheet.buttons.iter_mut().zip(buttons) {
            *to = label(from);
        }
        sheet
    }

    pub fn open(path: &[u8], endings: &[u8]) -> Self {
        let mut sheet = Self::empty(1);
        sheet.path = label(path);
        sheet.endings = label(endings);
        sheet
    }

    pub fn save(path: &[u8], endings: &[u8]) -> Self {
        Self { kind: 2, ..Self::open(path, endings) }
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct MenuItem {
    action: u32,
    label: [u8; MENU_LABEL_BYTES],
}

impl MenuItem {
    pub fn new(action: u32, text: &[u8]) -> Self {
        Self { action, label: label(text) }
    }
}

#[repr(C)]
struct Menu {
    x: i32,
    y: i32,
    count: u32,
    items: [MenuItem; MENU_LIMIT],
}

unsafe extern "C" {
    static gemos_rust_window_keys: [u8; 13];
    fn gemos_rust_window_open(title: *const c_char, width: u32, height: u32, icon: u32) -> i32;
    fn gemos_rust_window_present(handle: i32, commands: *const DrawCommand, count: u32) -> i32;
    fn gemos_rust_window_menu(handle: i32, menu: *const Menu) -> i32;
    fn gemos_rust_window_sheet(handle: i32, sheet: *const Sheet) -> i32;
    fn gemos_rust_window_answer(handle: i32, path: *mut u8) -> i32;
    fn gemos_rust_window_title(handle: i32, title: *const c_char) -> i32;
    fn gemos_rust_window_pixels(handle: i32, width: u32, height: u32) -> i32;
    fn gemos_rust_canvas_part(handle: i32, pixels: *const u32, stride: u32, x: i32, y: i32, w: i32, h: i32) -> i32;
    fn gemos_rust_color(name: u32) -> u32;
    fn gemos_rust_clipboard_put(text: *const u8, length: u32) -> i32;
    fn gemos_rust_clipboard_get(text: *mut u8, capacity: u32) -> i32;
    fn gemos_rust_window_actions(handle: i32, menu: *const Menu) -> i32;
    fn gemos_rust_language(polish: i32) -> i32;
    fn gemos_rust_text_width(text: *const c_char, size: u32) -> i32;
}

/// The kernel owns decorations, focus and destruction of a hosted window.
pub struct Window(i32);

impl Window {
    pub fn open(title: &CStr, width: u32, height: u32, icon: Icon) -> Result<Self> {
        syscall_result(unsafe { gemos_rust_window_open(title.as_ptr(), width, height, icon as u32 | 0x4000_0000) })
            .map(Self)
    }

    /// A window whose title bar the program draws too: 40 points of it, the
    /// last 94 of them for the system's buttons.
    pub fn open_whole(title: &CStr, width: u32, height: u32, icon: Icon) -> Result<Self> {
        syscall_result(unsafe { gemos_rust_window_open(title.as_ptr(), width, height, icon as u32 | 0x6000_0000) })
            .map(Self)
    }

    pub fn sheet(&self, sheet: &Sheet) -> Result<()> {
        syscall_result(unsafe { gemos_rust_window_sheet(self.0, sheet) }).map(|_| ())
    }

    /// The file chosen in the sheet that was just answered.
    pub fn answer(&self, path: &mut [u8; 128]) -> Result<usize> {
        syscall_result(unsafe { gemos_rust_window_answer(self.0, path.as_mut_ptr()) })?;
        Ok(path.iter().position(|&byte| byte == 0).unwrap_or(0))
    }

    /// Commands behind the small arrow left of the window's buttons. They
    /// come back as `Event::Menu`.
    pub fn actions(&self, items: &[MenuItem]) -> Result<()> {
        if items.len() > MENU_LIMIT { return Err(INVALID); }
        let mut menu = Menu {
            x: 0, y: 0, count: items.len() as u32,
            items: [MenuItem { action: 0, label: [0; MENU_LABEL_BYTES] }; MENU_LIMIT],
        };
        menu.items[..items.len()].copy_from_slice(items);
        syscall_result(unsafe { gemos_rust_window_actions(self.0, &menu) }).map(|_| ())
    }

    pub fn title(&self, title: &CStr) {
        let _ = unsafe { gemos_rust_window_title(self.0, title.as_ptr()) };
    }

    /// Pixels of its own for this window; `Frame::pixels` shows them.
    pub fn make_pixels(&self, width: u32, height: u32) -> Result<()> {
        syscall_result(unsafe { gemos_rust_window_pixels(self.0, width, height) }).map(|_| ())
    }

    /// Copy a rectangle of a buffer `stride` pixels wide to the same place
    /// of the window's pixels.
    pub fn put_pixels(&self, pixels: &[u32], stride: u32, rect: Rect) -> Result<()> {
        let end = (rect.y + rect.h - 1) as usize * stride as usize + (rect.x + rect.w) as usize;
        if rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0 || end > pixels.len() {
            return Err(INVALID);
        }
        syscall_result(unsafe {
            gemos_rust_canvas_part(self.0, pixels.as_ptr(), stride, rect.x, rect.y, rect.w, rect.h)
        }).map(|_| ())
    }

    pub fn present(&self, frame: &Frame) -> Result<()> {
        if frame.overflowed {
            return Err(Error(-4));
        }
        syscall_result(unsafe {
            gemos_rust_window_present(self.0, frame.commands.as_ptr(), frame.count as u32)
        }).map(|_| ())
    }

    /// Open a system context menu. An empty slice dismisses this window's menu.
    pub fn menu(&self, x: i32, y: i32, items: &[MenuItem]) -> Result<()> {
        if items.len() > MENU_LIMIT {
            return Err(INVALID);
        }
        let mut menu = Menu {
            x, y, count: items.len() as u32,
            items: [MenuItem { action: 0, label: [0; MENU_LABEL_BYTES] }; MENU_LIMIT],
        };
        menu.items[..items.len()].copy_from_slice(items);
        syscall_result(unsafe { gemos_rust_window_menu(self.0, &menu) }).map(|_| ())
    }

    /// Wait for one event. A timeout, and an event kind this SDK does not
    /// know yet (a newer kernel), both return `None`.
    pub fn wait_event(&self, timeout_ms: u32) -> Result<Option<Event>> {
        let mut raw = RawEvent::default();
        let ready = syscall_result(unsafe {
            super::gemos_rust_console_wait_event(self.0, &mut raw, timeout_ms)
        })?;
        if ready == 0 {
            return Ok(None);
        }
        let pointer = Pointer {
            x: raw.key_code as i32,
            y: raw.character as i32,
            time_ms: raw.modifiers,
        };
        Ok(Some(match raw.kind {
            super::EVENT_KEY => Event::Key {
                key: Key::from_character(raw.character),
                control: raw.modifiers & 1 != 0,
                alt: raw.modifiers & 4 != 0,
                shift: raw.modifiers & 2 != 0,
            },
            super::EVENT_CLOSE_REQUEST => Event::CloseRequested,
            3 => Event::LeftPress(pointer),
            4 => Event::RightPress(pointer),
            5 => Event::PointerMove(pointer),
            6 => Event::LeftRelease,
            7 => Event::Resize { width: pointer.x, height: pointer.y },
            8 => Event::Menu(raw.key_code),
            9 => Event::FsChanged,
            11 => Event::Answer(raw.key_code),
            12 => Event::Colors,
            _ => return Ok(None),
        }))
    }
}

/// The colour a name of `theme` stands for now, for a program's own pixels
pub fn color(name: u32) -> u32 { unsafe { gemos_rust_color(name) } }

/// The one clipboard of all programs
pub fn copy(text: &[u8]) { let _ = unsafe { gemos_rust_clipboard_put(text.as_ptr(), text.len() as u32) }; }
/// Returns the length of the whole text, which may be more than fits.
pub fn paste(out: &mut [u8]) -> usize {
    unsafe { gemos_rust_clipboard_get(out.as_mut_ptr(), out.len() as u32) }.max(0) as usize
}

/// Whether the interface speaks Polish (else English)
pub fn polish() -> bool { unsafe { gemos_rust_language(-1) != 0 } }
pub fn set_polish(polish: bool) { let _ = unsafe { gemos_rust_language(polish.into()) }; }

pub fn text_width(text: &[u8], size: u32) -> i32 {
    let buffer = label::<TEXT_BYTES>(text);
    unsafe { gemos_rust_text_width(buffer.as_ptr().cast(), size) }.max(0)
}
