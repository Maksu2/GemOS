#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

extern crate alloc;

mod editor;
mod font;
mod layout;
mod rtf;
mod view;

use alloc::{boxed::Box, vec, vec::Vec};
use core::ffi::{CStr, c_char};
use editor::{Action, Editor, PathName};
use font::{Cache, Face};
use gemos::{Result, WAIT_FOREVER, debug_write, read_file, t, theme,
            window::{Align, Event, Frame, Icon, Key, MenuItem, Rect, Window}};
use view::View;

const FILES: [&CStr; 8] = [
    c"/Apps/rich-text/SANS.GFN", c"/Apps/rich-text/SERIF.GFN",
    c"/Apps/rich-text/MONO.GFN", c"/Apps/rich-text/DISPLAY.GFN",
    c"/Apps/rich-text/BOOK.GFN", c"/Apps/rich-text/TYPE.GFN",
    c"/Apps/rich-text/CLASSIC.GFN", c"/Apps/rich-text/OFFICE.GFN",
];

fn faces() -> Option<Vec<Face>> {
    let mut scratch = vec![0; 65_538];
    FILES.iter().map(|path| {
        let data = read_file(path, &mut scratch).ok()?;
        if data.len() > 65_536 { return None; }
        Face::load(data.to_vec())
    }).collect()
}

const MENU_NEW: u32 = 1;
const MENU_OPEN: u32 = 2;
const MENU_SAVE_AS: u32 = 3;

fn click(editor: &mut Editor, view: &View, window: &Window, faces: &[Face], x: i32, y: i32) -> bool {
    if editor.modified && view::save_button(view.width).contains(x, y) {
        return editor.save_or_ask(window, false, None);
    }
    if view::FACE.contains(x, y) {
        view::face_menu(window);
    } else if view::SIZE.contains(x, y) {
        view::size_menu(window);
    } else if let Some((_, flag)) = view::STYLES.iter().find(|(area, _)| area.contains(x, y)) {
        editor.toggle(*flag);
    } else if y >= editor.page.y {
        editor.status = b"";
        editor.hit(x, y, faces, false);
    }
    true
}

fn run(path: Option<PathName>) -> Result<()> {
    let window = Window::open_whole(c"\x01Rich Text", view::WIDTH as u32, view::HEIGHT as u32, Icon::RichText)?;
    let mut frame = Box::new(Frame::new());
    let Some(faces) = faces() else {
        frame.fill(Rect::new(0, 0, view::WIDTH, view::HEIGHT), theme::PAPER);
        frame.label(Rect::new(0, 0, view::WIDTH, view::HEIGHT), theme::TEXT, Align::Middle, theme::ERROR,
                    t!("The typefaces are missing: install Rich Text again"));
        window.present(&frame)?;
        loop {
            if matches!(window.wait_event(WAIT_FOREVER)?,
                        Some(Event::CloseRequested | Event::Key { key: Key::Escape, .. })) {
                return Ok(());
            }
        }
    };
    debug_write("[RICHTEXT] Loaded eight fonts\n");
    let _ = window.actions(&[MenuItem::new(MENU_NEW, t!("New document")), MenuItem::new(MENU_OPEN, t!("Open")),
                             MenuItem::new(MENU_SAVE_AS, t!("Save as"))]);
    let mut editor = Editor::new();
    let mut view = View::new();
    editor.resize(view.width, view.height);
    if let Some(path) = path { editor.open(path); }
    let mut cache = Cache::new();
    let mut repaint = true;
    loop {
        // What waits is taken first: one frame shows all of it.
        let Some(event) = window.wait_event(if repaint { 0 } else { WAIT_FOREVER })? else {
            if repaint {
                editor.prepare(&faces);
                view.draw(&window, &mut frame, &editor, &faces, &mut cache)?;
                repaint = false;
            }
            continue;
        };
        if repaint { editor.prepare(&faces); }
        let mut changed = true;
        let keep_open = match event {
            Event::CloseRequested => editor.request(&window, Action::Close),
            Event::Key { key, control, shift, .. } if key != Key::Byte(0) =>
                editor.key(&window, &faces, key, u32::from(control) | u32::from(shift) << 1),
            Event::LeftPress(point) => click(&mut editor, &view, &window, &faces, point.x, point.y),
            Event::PointerMove(point) => { changed = editor.hit(point.x, point.y, &faces, true); true }
            Event::LeftRelease => { editor.release(); changed = false; true }
            Event::Resize { width, height } => {
                view.width = width;
                view.height = height;
                editor.resize(width, height);
                true
            }
            Event::Answer(answer) => editor.answered(&window, answer),
            Event::Menu(MENU_NEW) => editor.request(&window, Action::New),
            Event::Menu(MENU_OPEN) => editor.request(&window, Action::Open),
            Event::Menu(MENU_SAVE_AS) => editor.save_or_ask(&window, true, None),
            Event::Menu(size @ view::SIZE_MENU..) => { editor.size((size - view::SIZE_MENU) as u8); true }
            Event::Menu(face @ view::FACE_MENU..) => { editor.face((face - view::FACE_MENU) as u8); true }
            Event::Colors => true,
            _ => { changed = false; true }
        };
        if !keep_open { return Ok(()); }
        repaint |= changed;
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn main(argc: i32, argv: *const *const c_char) -> i32 {
    let path = if argc > 1 && !argv.is_null() {
        // The kernel's startup frame owns the terminated string until exit.
        let pointer = unsafe { *argv.add(1) };
        if pointer.is_null() { None } else { PathName::new(unsafe { CStr::from_ptr(pointer) }.to_bytes()) }
    } else { None };
    match run(path) {
        Ok(()) => 0,
        Err(_) => { debug_write("[RICHTEXT] Could not display the editor\n"); 1 }
    }
}
