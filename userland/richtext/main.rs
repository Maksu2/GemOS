#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

extern crate alloc;

mod editor;
mod font;
mod layout;
mod rtf;
mod view;

use alloc::{vec, vec::Vec};
use core::ffi::{CStr, c_char};
use editor::{Action, Editor, PathName};
use font::{Cache, Face};
use gemos::{Result, WAIT_FOREVER, canvas::{Canvas, Event, Rect, Surface}, debug_write,
            read_file, window::{Icon, Key}};
use view::{H, W, contains};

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

fn click(editor: &mut Editor, faces: &[Face], x: i32, y: i32) -> bool {
    if editor.confirmation.is_some() || editor.prompt.is_some() {
        if contains(view::CANCEL, x, y) {
            editor.confirmation = None;
            editor.prompt = None;
            editor.status = "";
        } else if contains(view::APPLY, x, y) {
            if let Some(action) = editor.confirmation {
                return editor.perform(action);
            }
            editor.submit_prompt();
        }
        return true;
    }
    if editor.font_menu {
        editor.font_menu = false;
        if let Some(index) = (0..8).find(|&i| contains(view::font_choice(i), x, y)) {
            editor.face(index as u8);
        }
        return true;
    }
    if editor.size_menu {
        editor.size_menu = false;
        if let Some(i) = (0..=view::POINT_SIZES.len()).find(|&i| contains(view::size_choice(i), x, y)) {
            if let Some(&size) = view::POINT_SIZES.get(i) { editor.size(size); }
            else { editor.size_prompt(); }
        }
        return true;
    }
    if contains(view::NEW, x, y) { return editor.request(Action::New); }
    if contains(view::OPEN, x, y) { return editor.request(Action::Open); }
    if contains(view::SAVE, x, y) { editor.save_as(false); }
    else if contains(view::SAVE_AS, x, y) { editor.save_as(true); }
    else if contains(view::FONT, x, y) { editor.font_menu = true; }
    else if contains(view::SIZE, x, y) { editor.size_menu = true; }
    else if let Some((_, _, flag)) = view::STYLES.iter().find(|(r, _, _)| contains(*r, x, y)) {
        editor.toggle(*flag);
    } else if contains(view::PAGE, x, y) {
        editor.hit(x, y, faces, false);
    } else if contains(view::UP, x, y) || contains(view::DOWN, x, y) {
        editor.page(faces, if contains(view::UP, x, y) { -1 } else { 1 }, false);
    }
    true
}

fn run(path: Option<PathName>) -> Result<()> {
    let window = Canvas::open_unicode(c"Rich Text", W as u32, H as u32, Icon::RichText, true)?;
    let mut pixels = vec![0u32; (W * H) as usize];
    let entire = Rect { x: 0, y: 0, w: W, h: H };
    let Some(faces) = faces() else {
        let mut canvas = Surface::new(&mut pixels, W, H, W)?;
        canvas.fill(entire, 0xf1efe8);
        canvas.text(gemos::canvas::Point { x: 18, y: 18 },
                    c"Missing or invalid fonts. Install the Rich Text GPK.", 16, 0x191a1b)?;
        window.present(&canvas, entire)?;
        loop {
            if matches!(window.wait(WAIT_FOREVER)?,
                        Some(Event::CloseRequested | Event::Key { down: true, key: Key::Escape, .. })) {
                return Ok(());
            }
        }
    };
    debug_write("[RICHTEXT] Loaded eight fonts\n");
    let mut editor = Editor::new();
    if let Some(path) = path { editor.open(path); }
    let mut cache = Cache::new();
    let mut repaint = true;
    loop {
        let event = window.wait(if repaint { 0 } else { WAIT_FOREVER })?;
        if matches!(event, Some(Event::Tick(_))) {
            editor.prepare(&faces);
            let mut canvas = Surface::new(&mut pixels, W, H, W)?;
            view::draw(&mut canvas, &editor, &faces, &mut cache);
            window.present(&canvas, entire)?;
            repaint = false;
            continue;
        }
        // Consume deferred input before copying another full canvas. Lay out
        // edits first, so a queued cursor move uses the current document.
        if repaint { editor.prepare(&faces); }
        let mut changed = true;
        let keep_open = match event {
            Some(Event::CloseRequested) => editor.request(Action::Close),
            Some(Event::Key { down: true, key, modifiers, .. }) if key != Key::Byte(0) =>
                editor.key(&faces, key, modifiers),
            Some(Event::LeftPress(point)) => click(&mut editor, &faces, point.x, point.y),
            Some(Event::Move(point)) if editor.prompt.is_none() && editor.confirmation.is_none()
                                        && !editor.font_menu && !editor.size_menu => {
                changed = editor.hit(point.x, point.y, &faces, true);
                true
            }
            Some(Event::LeftRelease(_)) => { editor.release(); changed = false; true }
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
