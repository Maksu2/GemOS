#![no_std]

//! GemOS Setup: installs GemOS from the install floppy or CD onto an ATA
//! disk (include/gemos/setup_abi.h, docs/INSTALL.md). It opens by itself
//! when GemOS starts from one: choose a disk, confirm that everything on it
//! goes, wait, restart.

use core::ffi::c_char;
use gemos::package;
use gemos::setup::{self, Disk, Installed, LIST_MAX};
use gemos::t;
use gemos::theme::*;
use gemos::window::{Align, Event, Frame, Icon, Key, Rect, Window, look, phrase, text_width};
use gemos::{Result, debug_write};

const WIDTH: i32 = 480;
const HEIGHT: i32 = 330;
const LEFT: i32 = 32;

/// Short text built in place (no heap in GemOS programs).
#[derive(Clone, Copy)]
struct Text {
    bytes: [u8; 120],
    len: usize,
}

impl Text {
    const EMPTY: Self = Self { bytes: [0; 120], len: 0 };

    fn push(&mut self, part: &[u8]) -> &mut Self {
        let take = part.len().min(self.bytes.len() - self.len);
        self.bytes[self.len..self.len + take].copy_from_slice(&part[..take]);
        self.len += take;
        self
    }

    fn number(&mut self, mut value: u32) -> &mut Self {
        let mut digits = [0u8; 10];
        let mut first = digits.len();
        loop {
            first -= 1;
            digits[first] = b'0' + (value % 10) as u8;
            value /= 10;
            if value == 0 {
                break;
            }
        }
        self.push(&digits[first..])
    }

    fn size(&mut self, disk: &Disk) -> &mut Self {
        let megabytes = disk.megabytes();
        if megabytes < 1024 { return self.number(megabytes).push(b" MB"); }
        let tenths = megabytes * 10 / 1024;
        self.number(tenths / 10);
        if tenths % 10 != 0 { self.push(if gemos::window::polish() { b"," } else { b"." }).number(tenths % 10); }
        self.push(b" GB")
    }

    fn get(&self) -> &[u8] {
        &self.bytes[..self.len]
    }

    /// "[INSTALLER] ..." lines: tools/smoke.py waits for them.
    fn log(&self) {
        let mut line = Text::EMPTY;
        line.push(b"[INSTALLER] ").push(self.get()).push(b"\n");
        if let Ok(text) = core::str::from_utf8(line.get()) {
            debug_write(text);
        }
    }
}

fn contents_text(disk: &Disk) -> &'static [u8] {
    if disk.sectors < setup::MIN_SECTORS {
        return t!("Too small: GemOS needs 16 MB");
    }
    match disk.contents {
        setup::EMPTY => t!("Empty"),
        setup::GEMOS => b"GemOS",
        setup::GEMFS => t!("Files of GemOS"),
        _ => t!("Another system or data"),
    }
}

/// What to do with the install medium before the restart.
fn take_out(installed: Installed) -> &'static [u8] {
    match installed {
        Installed::Floppy => t!("Take the floppy out and restart the computer."),
        Installed::Cd => t!("Take the CD out and restart the computer."),
        Installed::CdEjected => t!("The drive has opened. Take the CD out and restart the computer."),
    }
}

fn problem_text(code: i32) -> &'static [u8] {
    match code {
        -4 => t!("This disk is too small for GemOS"),
        -7 => t!("GemOS did not start from its CD or floppy"),
        package::NO_DISK => t!("Put the CD or floppy back in"),
        package::FORMAT => t!("This is not the CD or floppy GemOS comes on"),
        package::IO => t!("The disk or the drive did not answer"),
        _ => t!("That did not work"),
    }
}

#[derive(Clone, Copy, PartialEq)]
enum Step {
    Choose,
    Confirm,
    Working,
    Done,
}

struct Setup {
    disks: [Disk; LIST_MAX],
    count: usize,
    selected: Option<usize>,
    step: Step,
    installed: Installed,
    status: Text,
    status_error: bool,
}

impl Setup {
    const fn new() -> Self {
        Self {
            disks: [Disk::EMPTY; LIST_MAX],
            count: 0,
            selected: None,
            step: Step::Choose,
            installed: Installed::Floppy,
            status: Text::EMPTY,
            status_error: false,
        }
    }

    fn set_status(&mut self, error: bool, parts: &[&[u8]]) {
        self.status = Text::EMPTY;
        for part in parts {
            self.status.push(part);
        }
        self.status_error = error;
    }

    fn usable(&self, index: usize) -> bool {
        index < self.count && self.disks[index].sectors >= setup::MIN_SECTORS
    }

    fn load(&mut self) {
        self.count = setup::disks(&mut self.disks).unwrap_or(0);
        self.selected = (0..self.count).find(|&i| self.usable(i));
        let mut line = Text::EMPTY;
        line.push(b"Disks: ").number(self.count as u32);
        line.log();
        if self.count == 0 {
            self.set_status(true, &[t!("There is no hard disk in this computer")]);
        } else {
            self.set_status(false, &[]);
        }
    }

    fn disk_row(&self, index: usize) -> Rect {
        let pace = if self.count > 2 { 42 } else { 62 };
        Rect::new(LEFT - 8, 104 + index as i32 * pace, WIDTH - 2 * LEFT + 16, pace - 6)
    }

    fn primary(&self) -> (Rect, &'static [u8]) {
        let label = match self.step {
            Step::Choose | Step::Working => t!("Next"),
            Step::Confirm => t!("Erase and install"),
            Step::Done => t!("Restart"),
        };
        let width = button_width(label);
        (Rect::new(WIDTH - 28 - width, HEIGHT - 50, width, 28), label)
    }

    fn back(&self) -> Rect {
        let width = button_width(t!("Back"));
        Rect::new(self.primary().0.x - 8 - width, HEIGHT - 50, width, 28)
    }

    fn confirm(&mut self) {
        if let Some(index) = self.selected.filter(|&i| self.usable(i)) {
            self.step = Step::Confirm;
            self.set_status(false, &[]);
            let mut line = Text::EMPTY;
            line.push(b"Confirm ").push(self.disks[index].model());
            line.log();
        }
    }

    fn install(&mut self, window: &Window) {
        let Some(index) = self.selected else { return };
        let disk = self.disks[index];
        self.step = Step::Working;
        self.set_status(false, &[]);
        let _ = self.render(window);
        let mut line = Text::EMPTY;
        match setup::install(disk.index) {
            Ok(installed) => {
                self.step = Step::Done;
                self.installed = installed;
                line.push(b"Installed on ").push(disk.model());
                self.set_status(false, &[]);
            }
            Err(error) => {
                self.step = Step::Choose;
                line.push(b"Could not install: ").push(problem_text(error.0));
                self.set_status(true, &[problem_text(error.0)]);
            }
        }
        line.log();
    }

    fn restart(&mut self) {
        let mut line = Text::EMPTY;
        line.push(b"Restarting");
        line.log();
        if let Err(error) = setup::restart() {
            self.set_status(true, &[problem_text(error.0)]);
        }
    }

    fn event(&mut self, event: Event, window: &Window) -> bool {
        match (self.step, event) {
            (Step::Choose, Event::Key { key: Key::Up, .. }) => {
                self.selected = match self.selected {
                    Some(i) if i > 0 => Some(i - 1),
                    other => other.or(if self.count > 0 { Some(0) } else { None }),
                };
            }
            (Step::Choose, Event::Key { key: Key::Down, .. }) => {
                self.selected = match self.selected {
                    Some(i) if i + 1 < self.count => Some(i + 1),
                    other => other.or(if self.count > 0 { Some(0) } else { None }),
                };
            }
            (Step::Choose, Event::Key { key: Key::Enter, .. }) => self.confirm(),
            (Step::Choose, Event::LeftPress(pointer)) => {
                if self.primary().0.contains(pointer.x, pointer.y) {
                    self.confirm();
                } else if let Some(index) =
                    (0..self.count).find(|&i| self.disk_row(i).contains(pointer.x, pointer.y))
                {
                    self.selected = Some(index);
                } else {
                    for (i, area) in LANGUAGES.into_iter().enumerate() {
                        if area.contains(pointer.x, pointer.y) { gemos::window::set_polish(i == 0); }
                    }
                }
            }
            (Step::Confirm, Event::Key { key: Key::Enter, .. }) => self.install(window),
            (Step::Confirm, Event::Key { key: Key::Escape, .. }) => {
                self.step = Step::Choose;
                self.set_status(false, &[]);
            }
            (Step::Confirm, Event::LeftPress(pointer)) => {
                if self.primary().0.contains(pointer.x, pointer.y) {
                    self.install(window);
                } else if self.back().contains(pointer.x, pointer.y) {
                    self.step = Step::Choose;
                }
            }
            (Step::Done, Event::Key { key: Key::Enter, .. }) => self.restart(),
            (Step::Done, Event::LeftPress(pointer)) => {
                if self.primary().0.contains(pointer.x, pointer.y) {
                    self.restart();
                }
            }
            _ => return false,
        }
        true
    }

    fn render(&mut self, window: &Window) -> Result<()> {
        // One thread runs in the process, and a frame is larger than its stack likes.
        let frame = unsafe { &mut *(&raw mut FRAME) };
        self.draw(frame, window)
    }

    fn draw(&self, frame: &mut Frame, window: &Window) -> Result<()> {
        let (primary, label) = self.primary();
        let wide = WIDTH - 2 * LEFT;
        frame.clear();
        frame.fill(Rect::new(0, 0, WIDTH, HEIGHT), PAPER);
        let heading = |frame: &mut Frame, text: &[u8]| {
            frame.label(Rect::new(LEFT, 26, wide, 30), HEAD, Align::Left, INK, text);
        };
        let notice = |frame: &mut Frame, sign: u32, color: u32, text: &[u8]| {
            frame.sign(LEFT, 32, 40, sign, color);
            frame.label(Rect::new(LEFT + 60, 34, wide - 60, 34), HEAD, Align::Left, INK, text);
        };
        let line = |frame: &mut Frame, y: i32, color: u32, text: &[u8]| {
            frame.label(Rect::new(LEFT, y, wide, 22), TEXT, Align::Left, color, text);
        };
        match self.step {
            Step::Choose => {
                heading(frame, t!("Install GemOS"));
                line(frame, 62, MUTED, t!("Choose a disk. Everything on it will be erased."));
                for i in 0..self.count {
                    let (disk, row) = (&self.disks[i], self.disk_row(i));
                    frame.round(row, 10, if self.selected == Some(i) { PICK } else { SIDE });
                    frame.sign(row.x + 16, row.y + (row.h - 28) / 2, 28, SIGN_DRIVE, ACCENT);
                    let top = row.y + (row.h - 38) / 2;
                    frame.label(Rect::new(row.x + 62, top, 250, 20), STRONG, Align::Left, INK, disk.model());
                    frame.label(Rect::new(row.x + 62, top + 19, 260, 18), SMALL, Align::Left, MUTED, contents_text(disk));
                    let mut size = Text::EMPTY;
                    size.size(disk);
                    frame.label(Rect::new(row.x, row.y, row.w - 16, row.h), TEXT, Align::Right, INK, size.get());
                }
                let all = Rect::new(LANGUAGES[0].x, LANGUAGES[0].y, 2 * LANGUAGES[0].w, 28);
                frame.round(all, 7, BUTTON);
                for (i, area) in LANGUAGES.into_iter().enumerate() {
                    frame.segment(area, if gemos::window::polish() == (i == 0) { look::CHOSEN } else { 0 },
                                  if i == 0 { b"Polski" } else { b"English" });
                }
                let ready = self.selected.is_some_and(|i| self.usable(i));
                frame.button(primary, look::MAIN | if ready { 0 } else { look::OFF }, label);
            }
            Step::Confirm => {
                if let Some(disk) = self.selected.map(|i| &self.disks[i]) {
                    let mut name = [0; 128];
                    notice(frame, SIGN_WARN, ERROR, phrase(t!("Erase %?"), disk.model(), &mut name));
                    let mut size = Text::EMPTY;
                    size.size(disk).push(b", ");
                    let mut detail = Rect::new(LEFT, 84, wide, 22);
                    frame.label(detail, TEXT, Align::Left, MUTED, size.get());
                    detail.x += text_width(size.get(), TEXT);
                    detail.w -= detail.x - LEFT;
                    frame.label(detail, TEXT, Align::Left, MUTED, contents_text(disk));
                }
                line(frame, 120, INK, t!("This cannot be undone. Only GemOS will be on it."));
                frame.button(primary, look::RED, label);
                frame.button(self.back(), 0, t!("Back"));
            }
            Step::Working => {
                heading(frame, t!("Installing GemOS"));
                line(frame, 84, INK, t!("The disk is being prepared and the system copied."));
                line(frame, 110, MUTED, t!("It takes a minute or two. Do not turn the computer off."));
                frame.progress(Rect::new(LEFT, HEIGHT - 52, wide, 6), 400);
            }
            Step::Done => {
                notice(frame, SIGN_DONE, ACCENT, t!("GemOS is installed"));
                line(frame, 112, INK, take_out(self.installed));
                frame.button(primary, look::MAIN, label);
            }
        }
        if self.status_error {
            line(frame, HEIGHT - 86, ERROR, self.status.get());
        }
        window.present(frame)
    }
}

const LANGUAGES: [Rect; 2] = [Rect::new(LEFT - 8, HEIGHT - 50, 76, 28), Rect::new(LEFT + 68, HEIGHT - 50, 76, 28)];

fn button_width(label: &[u8]) -> i32 { (text_width(label, STRONG) + 26).max(64) }

// The drawing list lives outside the 8 KiB stack.
static mut FRAME: Frame = Frame::new();
static mut SETUP: Setup = Setup::new();

fn run() -> Result<()> {
    let window = Window::open_whole(c"\x01Install GemOS", WIDTH as u32, HEIGHT as u32,
                              Icon::Setup)?;
    // GemOS starts one thread in the process. Only this loop uses the state.
    let setup = unsafe { &mut *(&raw mut SETUP) };
    setup.load();
    let mut dirty = true;
    loop {
        if dirty && setup.render(&window).is_err() {
            debug_write("[INSTALLER] The kernel refused a frame\n");
        }
        let event = window.wait_event(gemos::WAIT_FOREVER)?;
        dirty = match event {
            Some(Event::CloseRequested) => false, // there is nothing else here
            Some(event) => setup.event(event, &window),
            None => false,
        };
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn main(_argc: i32, _argv: *const *const c_char) -> i32 {
    match run() {
        Ok(()) => 0,
        Err(_) => {
            debug_write("[INSTALLER] Could not run the window\n");
            1
        }
    }
}
