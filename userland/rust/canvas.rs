//! Pixel surfaces and window updates. A pixel is 0x00RRGGBB at every VBE depth.

use super::{INVALID, RawEvent, Result, WAIT_FOREVER, syscall_result};
use crate::window::{Icon, Key, Pointer};
use core::ffi::{CStr, c_char};

pub const MAX_WIDTH: i32 = 1024;
pub const MAX_HEIGHT: i32 = 768;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct Point {
    pub x: i32,
    pub y: i32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct Rect {
    pub x: i32,
    pub y: i32,
    pub w: i32,
    pub h: i32,
}

#[repr(C)]
struct RawSurface {
    pixels: *mut u32,
    width: i32,
    height: i32,
    stride: i32,
}

unsafe extern "C" {
    fn gemos_rust_canvas_open(title: *const c_char, width: u32, height: u32, flags: u32) -> i32;
    fn gemos_rust_ticks_ms() -> u32;
    fn gemos_canvas_present(handle: i32, s: &RawSurface, rect: Rect) -> i32;
    fn gemos_draw_text(s: &RawSurface, at: Point, text: *const c_char, size: u32, color: u32) -> i32;
    fn gemos_draw_fill(s: &RawSurface, rect: Rect, color: u32);
    fn gemos_draw_round(s: &RawSurface, rect: Rect, radius: i32, color: u32);
    fn gemos_draw_line(s: &RawSurface, a: Point, b: Point, thickness: i32, color: u32);
    fn gemos_draw_rect(s: &RawSurface, rect: Rect, thickness: i32, color: u32);
    fn gemos_draw_ellipse(s: &RawSurface, a: Point, b: Point, thickness: i32, color: u32);
    fn gemos_draw_flood(s: &RawSurface, seed: Point, color: u32, changed: &mut Rect) -> i32;
    fn gemos_draw_blit(dst: &RawSurface, at: Point, src: &RawSurface, rect: Rect);
}

pub struct Surface<'a> {
    pixels: &'a mut [u32],
    width: i32,
    height: i32,
    stride: i32,
}

impl<'a> Surface<'a> {
    pub fn new(pixels: &'a mut [u32], width: i32, height: i32, stride: i32) -> Result<Self> {
        if width < 1 || height < 1 || height > MAX_HEIGHT || stride < width || stride > MAX_WIDTH ||
            pixels.len() < ((height - 1) * stride + width) as usize {
            return Err(INVALID);
        }
        Ok(Self { pixels, width, height, stride })
    }

    fn raw(&mut self) -> RawSurface {
        RawSurface { pixels: self.pixels.as_mut_ptr(), width: self.width,
                     height: self.height, stride: self.stride }
    }

    // The C functions called with a source descriptor never write to it.
    fn source(&self) -> RawSurface {
        RawSurface { pixels: self.pixels.as_ptr().cast_mut(), width: self.width,
                     height: self.height, stride: self.stride }
    }

    pub fn pixels_mut(&mut self) -> &mut [u32] { self.pixels }

    pub fn round(&mut self, rect: Rect, radius: i32, color: u32) {
        unsafe { gemos_draw_round(&self.raw(), rect, radius, color) }
    }

    pub fn fill(&mut self, rect: Rect, color: u32) {
        unsafe { gemos_draw_fill(&self.raw(), rect, color) }
    }
    pub fn line(&mut self, a: Point, b: Point, thickness: i32, color: u32) {
        unsafe { gemos_draw_line(&self.raw(), a, b, thickness, color) }
    }
    pub fn rectangle(&mut self, rect: Rect, thickness: i32, color: u32) {
        unsafe { gemos_draw_rect(&self.raw(), rect, thickness, color) }
    }
    pub fn ellipse(&mut self, a: Point, b: Point, thickness: i32, color: u32) {
        unsafe { gemos_draw_ellipse(&self.raw(), a, b, thickness, color) }
    }
    pub fn flood(&mut self, seed: Point, color: u32) -> Result<Rect> {
        let mut changed = Rect::default();
        syscall_result(unsafe { gemos_draw_flood(&self.raw(), seed, color, &mut changed) })?;
        Ok(changed)
    }
    pub fn blit(&mut self, at: Point, src: &Surface<'_>, rect: Rect) {
        unsafe { gemos_draw_blit(&self.raw(), at, &src.source(), rect) }
    }
    pub fn text(&mut self, at: Point, text: &CStr, size: u32, color: u32) -> Result<()> {
        if text.count_bytes() >= 128 { return Err(INVALID); }
        syscall_result(unsafe { gemos_draw_text(&self.raw(), at, text.as_ptr(), size, color) })?;
        Ok(())
    }
}

#[derive(Clone, Copy, Debug)]
pub enum Event {
    Key { down: bool, scan_code: u32, key: Key, modifiers: u32 },
    CloseRequested,
    LeftPress(Pointer),
    RightPress(Pointer),
    Move(Pointer),
    LeftRelease(Pointer),
    Resize { width: i32, height: i32 },
    Menu(u32),
    FsChanged,
    Tick(u32),
}

pub struct Canvas(i32);
impl Canvas {
    pub fn open(title: &CStr, width: u32, height: u32, icon: Icon, fixed: bool) -> Result<Self> {
        Self::open_flags(title, width, height, icon, fixed, 0)
    }

    pub fn open_unicode(title: &CStr, width: u32, height: u32, icon: Icon,
                        fixed: bool) -> Result<Self> {
        Self::open_flags(title, width, height, icon, fixed, 0x4000_0000)
    }

    fn open_flags(title: &CStr, width: u32, height: u32, icon: Icon,
                  fixed: bool, extra: u32) -> Result<Self> {
        let flags = icon as u32 | extra | if fixed { 0x8000_0000 } else { 0 };
        syscall_result(unsafe { gemos_rust_canvas_open(title.as_ptr(), width, height, flags) })
            .map(Self)
    }

    /// Handle for calling C helpers that take an owned canvas.
    pub fn handle(&self) -> i32 { self.0 }

    pub fn present(&self, surface: &Surface<'_>, dirty: Rect) -> Result<()> {
        syscall_result(unsafe { gemos_canvas_present(self.0, &surface.source(), dirty) })?;
        Ok(())
    }

    /// A finite timeout produces Tick. Use an absolute animation deadline
    /// with ticks_ms() if input is also arriving continuously.
    pub fn wait(&self, timeout_ms: u32) -> Result<Option<Event>> {
        let mut raw = RawEvent::default();
        let ready = syscall_result(unsafe {
            super::gemos_rust_console_wait_event(self.0, &mut raw, timeout_ms)
        })?;
        let pointer = || Pointer {
            x: raw.key_code as i32, y: raw.character as i32, time_ms: raw.modifiers,
        };
        Ok(match (ready, raw.kind) {
            (0, _) if timeout_ms != WAIT_FOREVER => Some(Event::Tick(ticks_ms())),
            (1, 1 | 10) => Some(Event::Key {
                down: raw.kind == 1, scan_code: raw.key_code,
                key: Key::from_character(raw.character), modifiers: raw.modifiers,
            }),
            (1, 2) => Some(Event::CloseRequested),
            (1, 3) => Some(Event::LeftPress(pointer())),
            (1, 4) => Some(Event::RightPress(pointer())),
            (1, 5) => Some(Event::Move(pointer())),
            (1, 6) => Some(Event::LeftRelease(pointer())),
            (1, 7) => Some(Event::Resize { width: raw.key_code as i32, height: raw.character as i32 }),
            (1, 8) => Some(Event::Menu(raw.key_code)),
            (1, 9) => Some(Event::FsChanged),
            _ => None,
        })
    }
}

pub fn ticks_ms() -> u32 { unsafe { gemos_rust_ticks_ms() } }
