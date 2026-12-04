#![no_std]

extern crate alloc;

use alloc::vec;
use core::fmt::{self, Write};
use core::ffi::c_char;
use gemos::canvas::{Canvas, Event, Point, Rect, Surface, ticks_ms};
use gemos::debug_write;
use gemos::window::{Icon, Key};

unsafe extern "C" {
    fn canvas_probe_bounds(handle: i32) -> i32;
}

const BG: u32 = 0x206040;
const INK: u32 = 0xe02030;
const WIDTH: i32 = 200;
const HEIGHT: i32 = 140;
const FULL: Rect = Rect { x: 0, y: 0, w: WIDTH, h: HEIGHT };
const DIRTY: Rect = Rect { x: 21, y: 23, w: 16, h: 16 };
const COUNT: usize = 1200;
fn point(x: i32, y: i32) -> Point { Point { x, y } }

struct Line {
    bytes: [u8; 128],
    used: usize,
}
impl Write for Line {
    fn write_str(&mut self, text: &str) -> fmt::Result {
        let dst = self.bytes.get_mut(self.used..self.used + text.len()).ok_or(fmt::Error)?;
        dst.copy_from_slice(text.as_bytes());
        self.used += text.len();
        Ok(())
    }
}

fn log(args: fmt::Arguments<'_>) {
    let mut line = Line { bytes: [0; 128], used: 0 };
    line.write_fmt(args).unwrap();
    debug_write(core::str::from_utf8(&line.bytes[..line.used]).unwrap());
}


fn primitives() {
    let mut src = [0; 80];
    let mut dst = [0; 80];
    assert!(Surface::new(&mut src[..7], 8, 8, 10).is_err());
    let mut src = Surface::new(&mut src, 8, 8, 10).unwrap();
    src.fill(Rect { x: -3, y: -4, w: 5, h: 5 }, INK);
    src.line(point(2, 2), point(6, 6), 1, INK);
    assert_eq!(src.pixels_mut()[1], INK);
    assert_eq!(src.pixels_mut()[66], INK);
    assert_eq!(src.pixels_mut()[8], 0);
    src.rectangle(Rect { x: 1, y: 1, w: 7, h: 7 }, 1, INK);
    src.ellipse(point(2, 2), point(6, 6), 1, BG);
    assert_eq!(src.pixels_mut()[24], BG);
    let changed = src.flood(point(0, 7), BG).unwrap();
    assert_eq!(changed.x, 0);
    assert_eq!(src.pixels_mut()[70], BG);
    assert_eq!(src.pixels_mut()[8], 0);
    let mut dst = Surface::new(&mut dst, 8, 8, 10).unwrap();
    dst.blit(point(0, 0), &src, Rect { x: 2, y: 2, w: 5, h: 5 });
    assert_eq!(dst.pixels_mut()[2], BG);
    assert_eq!(dst.pixels_mut()[8], 0);
}

fn run() {
    primitives();
    let canvas = Canvas::open(c"Canvas test", WIDTH as u32, HEIGHT as u32, Icon::Paint, true).unwrap();
    let mut pixels = vec![BG; (WIDTH * HEIGHT) as usize];
    let mut surface = Surface::new(&mut pixels, WIDTH, HEIGHT, WIDTH).unwrap();
    canvas.present(&surface, FULL).unwrap();
    for area in [DIRTY, FULL] {
        let start = ticks_ms();
        for _ in 0..COUNT { canvas.present(&surface, area).unwrap(); }
        let elapsed = ticks_ms().wrapping_sub(start);
        log(format_args!("[CANVAS] {}x{} {COUNT} presents in {elapsed} ms\n", area.w, area.h));
    }

    let fault = unsafe { canvas_probe_bounds(canvas.handle()) };
    if fault != 0 {
        log(format_args!("[CANVAS] ABI case {fault} failed\n"));
        panic!("ABI case");
    }
    debug_write("[CANVAS] Geometry, ownership and page guards passed\n");

    surface.fill(DIRTY, INK);
    surface.fill(Rect { x: 0, y: 0, w: 10, h: 10 }, INK);
    canvas.present(&surface, DIRTY).unwrap();
    surface.text(point(10, 65), c"System font", 15, INK).unwrap();
    canvas.present(&surface, Rect { x: 9, y: 63, w: 112, h: 25 }).unwrap();
    let mut tick_seen = false;
    let mut press = None;
    let mut both = false;
    let mut moved = false;
    loop {
        match canvas.wait(if tick_seen { gemos::WAIT_FOREVER } else { 25 }).unwrap() {
            Some(Event::CloseRequested) => break,
            Some(Event::Tick(_)) => {
                tick_seen = true;
                debug_write("[CANVAS] Timer event\n");
            }
            Some(Event::Key { down: true, scan_code, key: Key::Left, .. }) =>
                press = Some(scan_code),
            Some(Event::Key { down: false, scan_code, key: Key::Left, .. })
                if !both && press == Some(scan_code) && scan_code & 0x100 != 0 => {
                    both = true;
                    debug_write("[CANVAS] Key down and up share the extended scan code\n");
                }
            Some(Event::Move(_)) if !moved => {
                moved = true;
                debug_write("[CANVAS] Pointer moved\n");
            }
            _ => {}
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn main(_: i32, _: *const *const c_char) -> i32 {
    run();
    0
}
