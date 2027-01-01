//! The window: the system draws its bar and controls, the page is its own
//! pixels in the document's typefaces.
use gemos::Result;
use gemos::t;
use gemos::theme::*;
use gemos::window::{Align, Frame, MenuItem, Rect, Window, color, look, text_width};

use crate::{
    editor::{Editor, stem},
    font::{Cache, Face},
    layout::advance,
    rtf::{BOLD, ITALIC, NAMES, STRIKE, UNDERLINE},
};

pub const WIDTH: i32 = 632;
pub const HEIGHT: i32 = 478;
const ROW: i32 = 42;
pub const FACE: Rect = Rect::new(18, ROW, 118, 28);
pub const SIZE: Rect = Rect::new(142, ROW, 62, 28);
pub const POINT_SIZES: [u8; 8] = [10, 12, 14, 16, 20, 24, 36, 48];
pub const STYLES: [(Rect, u8); 4] = [
    (Rect::new(216, ROW, 28, 28), BOLD), (Rect::new(248, ROW, 28, 28), ITALIC),
    (Rect::new(280, ROW, 28, 28), UNDERLINE), (Rect::new(312, ROW, 28, 28), STRIKE),
];
/// Actions of the two menus: a typeface, a size in points
pub const FACE_MENU: u32 = 100;
pub const SIZE_MENU: u32 = 200;

pub struct View {
    pub width: i32,
    pub height: i32,
    /// The page's pixels, as large as the largest page so far
    pixels: alloc::vec::Vec<u32>,
    room: (i32, i32),
}

fn number(mut value: u32, out: &mut [u8; 4]) -> &[u8] {
    let mut at = out.len();
    loop {
        at -= 1;
        out[at] = b'0' + (value % 10) as u8;
        value /= 10;
        if value == 0 || at == 0 { return &out[at..]; }
    }
}

pub fn save_button(width: i32) -> Rect {
    let wide = (text_width(t!("Save"), STRONG) + 26).max(64);
    Rect::new(width - 94 - 27 - wide, 6, wide, 28)
}

pub fn face_menu(window: &Window) {
    let items: [MenuItem; 8] = core::array::from_fn(|i| MenuItem::new(FACE_MENU + i as u32, NAMES[i].as_bytes()));
    let _ = window.menu(FACE.x, FACE.y + 32, &items);
}

pub fn size_menu(window: &Window) {
    let items: [MenuItem; 8] = core::array::from_fn(|i| {
        let size = u32::from(POINT_SIZES[i]);
        MenuItem::new(SIZE_MENU + size, number(size, &mut [0; 4]))
    });
    let _ = window.menu(SIZE.x, SIZE.y + 32, &items);
}

impl View {
    pub fn new() -> Self {
        Self { width: WIDTH, height: HEIGHT, pixels: alloc::vec::Vec::new(), room: (0, 0) }
    }

    fn fill(&mut self, page: Rect, area: Rect, ink: u32) {
        let (left, right) = (area.x.max(0), (area.x + area.w).min(page.w));
        for y in area.y.max(0)..(area.y + area.h).min(page.h) {
            if left < right {
                let row = (y * self.room.0) as usize;
                self.pixels[row + left as usize..row + right as usize].fill(ink);
            }
        }
    }

    fn draw_page(&mut self, window: &Window, editor: &Editor, faces: &[Face], cache: &mut Cache) -> Result<()> {
        let page = Rect::new(editor.page.x, editor.page.y, editor.page.w.min(1024), editor.page.h.min(768));
        if page.w > self.room.0 || page.h > self.room.1 {
            self.room = (page.w.max(self.room.0), page.h.max(self.room.1));
            window.make_pixels(self.room.0 as u32, self.room.1 as u32)?;
            self.pixels = alloc::vec![0; (self.room.0 * self.room.1) as usize];
        }
        let (paper, ink, pick, accent) = (color(PAPER), color(INK), color(PICK), color(ACCENT));
        let clip = Rect::new(0, 0, page.w, page.h);
        self.fill(page, clip, paper);
        let selection = editor.selection();
        for line in &editor.lines[editor.lines.partition_point(|r| r.top + r.height <= editor.scroll)..] {
            let y = line.top - editor.scroll;
            if y >= page.h { break; }
            let baseline = line.baseline - editor.scroll;
            let lo = selection.start.max(line.start);
            let hi = selection.end.min(line.end);
            if lo < hi {
                let x = line.x_at(faces, &editor.cells, lo);
                let width = line.x_at(faces, &editor.cells, hi) - x;
                self.fill(page, Rect::new(x, y, width, line.height), pick);
            }
            let mut x = 0;
            for &cell in &editor.cells[line.start..line.end] {
                let width = advance(faces, cell, x);
                if !matches!(cell.ch, ' ' | '\t') {
                    let mask = cache.get(&faces[cell.style.face as usize], cell.ch, cell.style);
                    mask.paint(&mut self.pixels, self.room.0, clip, x, baseline, ink);
                }
                let size = i32::from(cell.style.size);
                let stroke = (size / 27).max(1);
                if cell.style.flags & UNDERLINE != 0 {
                    self.fill(page, Rect::new(x, baseline + 2, width, stroke), ink);
                }
                if cell.style.flags & STRIKE != 0 {
                    self.fill(page, Rect::new(x, baseline - size / 3, width, stroke), ink);
                }
                x += width;
            }
        }
        let line = &editor.lines[editor.line_index()];
        let x = line.x_at(faces, &editor.cells, editor.cursor);
        self.fill(page, Rect::new(x.min(page.w - 2), line.top - editor.scroll + 2, 2, line.height - 3), accent);
        window.put_pixels(&self.pixels, self.room.0 as u32, clip)
    }

    pub fn draw(&mut self, window: &Window, frame: &mut Frame, editor: &Editor, faces: &[Face],
                cache: &mut Cache) -> Result<()> {
        self.draw_page(window, editor, faces, cache)?;
        let save = save_button(self.width);
        frame.clear();
        frame.fill(Rect::new(0, 0, self.width, self.height), PAPER);
        let name = stem(editor.path.as_ref().map(|path| path.cstr()));
        let room = save.x - 44;
        frame.label(Rect::new(20, 0, room, 40), STRONG, Align::Left, MUTED, name);
        if editor.modified {
            frame.round(Rect::new(20 + text_width(name, STRONG).min(room) + 7, 17, 6, 6), 3, ACCENT);
            frame.button(save, look::MAIN, t!("Save"));
        }
        frame.pulldown(FACE, 0, NAMES[editor.style.face as usize].as_bytes());
        frame.pulldown(SIZE, 0, number(u32::from(editor.style.size), &mut [0; 4]));
        for ((area, flag), letter) in STYLES.into_iter().zip([b"B", b"I", b"U", b"S"]) {
            let on = editor.style.flags & flag != 0;
            let ink = if on { ACCENT } else { INK };
            frame.row(area, if on { look::CHOSEN } else { 0 });
            frame.label(area, if flag == BOLD { TITLE } else { BODY }, Align::Middle, ink, letter);
            if flag == UNDERLINE { frame.fill(Rect::new(area.x + 9, area.y + 21, 10, 1), ink); }
            if flag == STRIKE { frame.fill(Rect::new(area.x + 8, area.y + 14, 12, 1), ink); }
        }
        let page = editor.page;
        frame.pixels(Rect::new(page.x, page.y, page.w.min(1024), page.h.min(768)), 0, 0);
        let last = editor.lines.last().map_or(0, |line| line.top + line.height);
        if last > page.h {
            let height = (page.h * page.h / last).max(24);
            let y = page.y + (page.h - height) * editor.scroll / (last - page.h);
            frame.round(Rect::new(self.width - 18, y.min(page.y + page.h - height), 6, height), 3, TRACK);
        }
        if !editor.status.is_empty() {
            let width = (text_width(editor.status, TEXT) + 32).min(self.width - 24);
            let note = Rect::new((self.width - width) / 2, self.height - 40, width, 30);
            frame.round(note, 9, RING);
            frame.round(Rect::new(note.x + 1, note.y + 1, note.w - 2, note.h - 2), 8, SIDE);
            frame.label(Rect::new(note.x + 12, note.y, note.w - 24, note.h), TEXT, Align::Middle, ERROR, editor.status);
        }
        window.present(frame)
    }
}
