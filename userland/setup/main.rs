#![no_std]

//! GemOS Setup: installs GemOS from the install floppy or CD onto an ATA
//! disk (include/gemos/setup_abi.h, docs/INSTALL.md). It opens by itself
//! when GemOS starts from one: choose a disk, confirm that everything on it
//! goes, wait, restart.

use core::ffi::c_char;
use gemos::package::{self, LIST_MAX as PACKAGES_MAX, PackageInfo, Source};
use gemos::setup::{self, Disk, Installed, LIST_MAX};
use gemos::window::{Event, Frame, Icon, Key, Rect, Window, text_width};
use gemos::{Result, debug_write};

const FIRST_WIDTH: i32 = 540;
const FIRST_HEIGHT: i32 = 360;
const FONT: u32 = 13;
const TOOLBAR: i32 = 36;
const HEADER: i32 = 25;
const ROW: i32 = 26;
const FOOTER: i32 = 24;

const PAPER_SHADED: u32 = 0xe7e4dc;
const HEADER_PAPER: u32 = 0xedeae3;
const INK: u32 = 0x191a1b;
const MUTED: u32 = 0x595751;
const RULE: u32 = 0xbfbbb0;
const ACCENT: u32 = 0xb45436;
const SELECTION: u32 = 0xeaded3;
const ERROR: u32 = 0x953f32;
const GOOD: u32 = 0x3f6b3a;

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
        self.number(disk.megabytes()).push(b" MB")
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

fn contents_text(disk: &Disk) -> (&'static [u8], u32) {
    if disk.sectors < setup::MIN_SECTORS {
        return (b"Too small (16 MB at least)", ERROR);
    }
    match disk.contents {
        setup::EMPTY => (b"Empty", GOOD),
        setup::GEMOS => (b"GemOS", INK),
        setup::GEMFS => (b"GemFS data disk", INK),
        _ => (b"Another system or data", ERROR),
    }
}

/// What to do with the install medium before the restart.
fn take_out(installed: Installed) -> &'static [u8] {
    match installed {
        Installed::Floppy => b"Take the floppy out of drive A, then restart the computer.",
        Installed::Cd => b"Take the CD out of its drive, then restart the computer.",
        Installed::CdEjected => b"The CD drive has opened: take the CD out and restart.",
    }
}

fn problem_text(code: i32) -> &'static [u8] {
    match code {
        -4 => b"The disk is too small for GemOS.",
        -7 => b"GemOS did not start from the install floppy or CD.",
        package::NO_DISK => b"Put the install floppy or CD back in.",
        package::FORMAT => b"The floppy or CD is not the GemOS install disk.",
        package::IO => b"The floppy, the CD or the disk could not be read or written.",
        _ => b"Something went wrong.",
    }
}

#[derive(Clone, Copy, PartialEq)]
enum Step {
    Choose,
    Confirm,
    Done,
}

struct Setup {
    frame: Frame,
    disks: [Disk; LIST_MAX],
    count: usize,
    selected: Option<usize>,
    step: Step,
    installed: Installed,
    version: Text,
    status: Text,
    status_error: bool,
    width: i32,
    height: i32,
}

struct Layout {
    width: i32,
    list: Rect,
    footer: Rect,
    primary: Rect,
    secondary: Rect,
    size_x: i32,
    contents_x: i32,
}

impl Layout {
    fn new(width: i32, height: i32) -> Self {
        let footer = Rect::new(0, height - FOOTER, width, FOOTER);
        let buttons_y = footer.y - 36;
        Self {
            width,
            list: Rect::new(0, TOOLBAR + 34 + HEADER, width, ROW * LIST_MAX as i32),
            footer,
            primary: Rect::new(width - 160, buttons_y, 150, 26),
            secondary: Rect::new(width - 260, buttons_y, 90, 26),
            size_x: (width - 250).max(180),
            contents_x: (width - 170).max(260),
        }
    }

    fn row(&self, index: usize) -> Rect {
        Rect::new(0, self.list.y + index as i32 * ROW, self.width, ROW)
    }

    fn row_at(&self, y: i32) -> Option<usize> {
        if y < self.list.y || y >= self.list.y + self.list.h {
            return None;
        }
        Some(((y - self.list.y) / ROW) as usize)
    }
}

impl Setup {
    const fn new() -> Self {
        Self {
            frame: Frame::new(),
            disks: [Disk::EMPTY; LIST_MAX],
            count: 0,
            selected: None,
            step: Step::Choose,
            installed: Installed::Floppy,
            version: Text::EMPTY,
            status: Text::EMPTY,
            status_error: false,
            width: FIRST_WIDTH,
            height: FIRST_HEIGHT,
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
        let mut installed = [PackageInfo::EMPTY; PACKAGES_MAX];
        if let Ok(count) = package::list(Source::Installed, &mut installed) {
            if count > 0 {
                self.version.push(installed[0].version());
            }
        }
        self.count = setup::disks(&mut self.disks).unwrap_or(0);
        self.selected = (0..self.count).find(|&i| self.usable(i));
        let mut line = Text::EMPTY;
        line.push(b"Disks: ").number(self.count as u32);
        line.log();
        if self.count == 0 {
            self.set_status(true, &[b"No hard disk was found."]);
        } else {
            self.set_status(false, &[b"Choose a disk and Install, or press Enter."]);
        }
    }

    fn layout(&self) -> Layout {
        Layout::new(self.width, self.height)
    }

    fn confirm(&mut self) {
        if let Some(index) = self.selected.filter(|&i| self.usable(i)) {
            self.step = Step::Confirm;
            self.set_status(false, &[b"Enter erases the disk, Esc goes back."]);
            let mut line = Text::EMPTY;
            line.push(b"Confirm ").push(self.disks[index].model());
            line.log();
        }
    }

    fn install(&mut self, window: &Window) {
        let Some(index) = self.selected else { return };
        let disk = self.disks[index];
        self.set_status(false, &[b"Installing GemOS on ", disk.model(),
                                 b"... Do not turn off the computer."]);
        let _ = self.render(window);
        let mut line = Text::EMPTY;
        match setup::install(disk.index) {
            Ok(installed) => {
                self.step = Step::Done;
                self.installed = installed;
                line.push(b"Installed on ").push(disk.model());
                self.set_status(false, &[take_out(installed)]);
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
        let layout = self.layout();
        match (self.step, event) {
            (_, Event::Resize { width, height }) => {
                self.width = width;
                self.height = height;
            }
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
                if layout.primary.contains(pointer.x, pointer.y) {
                    self.confirm();
                } else if let Some(index) = layout.row_at(pointer.y) {
                    if index < self.count {
                        self.selected = Some(index);
                    }
                }
            }
            (Step::Confirm, Event::Key { key: Key::Enter, .. }) => self.install(window),
            (Step::Confirm, Event::Key { key: Key::Escape, .. }) => {
                self.step = Step::Choose;
                self.set_status(false, &[b"Choose a disk and Install, or press Enter."]);
            }
            (Step::Confirm, Event::LeftPress(pointer)) => {
                if layout.primary.contains(pointer.x, pointer.y) {
                    self.install(window);
                } else if layout.secondary.contains(pointer.x, pointer.y) {
                    self.step = Step::Choose;
                }
            }
            (Step::Done, Event::Key { key: Key::Enter, .. }) => self.restart(),
            (Step::Done, Event::LeftPress(pointer)) => {
                if layout.primary.contains(pointer.x, pointer.y) {
                    self.restart();
                }
            }
            _ => return false,
        }
        true
    }

    fn render(&mut self, window: &Window) -> Result<()> {
        let layout = self.layout();
        let selected = self.selected.map(|i| self.disks[i]);
        let frame = &mut self.frame;
        frame.clear();

        let mut heading = Text::EMPTY;
        heading.push(b"GemOS ").push(self.version.get()).push(b" Setup");
        frame.icon(12, 10, Icon::Setup, ACCENT);
        frame.text(36, 10, layout.width - 48, 14, INK, heading.get());
        frame.fill(Rect::new(0, TOOLBAR - 1, layout.width, 1), RULE);

        match self.step {
            Step::Choose => {
                frame.text(12, TOOLBAR + 10, layout.width - 24, FONT, MUTED,
                           b"Choose the disk for GemOS. Everything on it will be erased.");
                let header = Rect::new(0, layout.list.y - HEADER, layout.width, HEADER);
                frame.fill(header, HEADER_PAPER);
                frame.text(38, header.y + 5, layout.size_x - 46, FONT, MUTED, b"Disk");
                frame.text(layout.size_x, header.y + 5, 70, FONT, MUTED, b"Size");
                frame.text(layout.contents_x, header.y + 5, layout.width - layout.contents_x - 8,
                           FONT, MUTED, b"Now on it");
                frame.fill(Rect::new(0, header.y + HEADER - 1, layout.width, 1), RULE);
                for i in 0..self.count {
                    let disk = &self.disks[i];
                    let row = layout.row(i);
                    if self.selected == Some(i) {
                        frame.fill(row, SELECTION);
                        frame.fill(Rect::new(row.x, row.y, 2, row.h), ACCENT);
                    }
                    frame.icon(12, row.y + 5, Icon::Disk, INK);
                    frame.text(38, row.y + 5, layout.size_x - 46, FONT, INK, disk.model());
                    let mut size = Text::EMPTY;
                    size.size(disk);
                    frame.text(layout.size_x, row.y + 5, 70, FONT, INK, size.get());
                    let (what, color) = contents_text(disk);
                    frame.text(layout.contents_x, row.y + 5,
                               layout.width - layout.contents_x - 8, FONT, color, what);
                    frame.fill(Rect::new(10, row.y + ROW - 1, layout.width - 20, 1), HEADER_PAPER);
                }
                if selected.is_some() {
                    button(frame, layout.primary, Icon::Setup, b"Install", ACCENT);
                }
            }
            Step::Confirm => {
                if let Some(disk) = selected {
                    let mut question = Text::EMPTY;
                    question.push(b"Erase ").push(disk.model()).push(b" (").size(&disk)
                        .push(b") and install GemOS?");
                    frame.icon(12, TOOLBAR + 24, Icon::Disk, ERROR);
                    frame.text(38, TOOLBAR + 24, layout.width - 50, 14, INK, question.get());
                    let (what, _) = contents_text(&disk);
                    let mut detail = Text::EMPTY;
                    detail.push(b"Everything on this disk will be lost. Now on it: ").push(what);
                    frame.text(38, TOOLBAR + 52, layout.width - 50, FONT, MUTED, detail.get());
                    frame.text(38, TOOLBAR + 74, layout.width - 50, FONT, MUTED,
                               b"GemOS takes the whole disk: 4 MB to start from, the rest for files.");
                }
                button(frame, layout.primary, Icon::Disk, b"Erase and install", ERROR);
                text_button(frame, layout.secondary, b"Back");
            }
            Step::Done => {
                if let Some(disk) = selected {
                    let mut done = Text::EMPTY;
                    done.push(b"GemOS is installed on ").push(disk.model()).push(b".");
                    frame.icon(12, TOOLBAR + 24, Icon::System, GOOD);
                    frame.text(38, TOOLBAR + 24, layout.width - 50, 14, INK, done.get());
                }
                frame.text(38, TOOLBAR + 52, layout.width - 50, FONT, MUTED,
                           take_out(self.installed));
                frame.text(38, TOOLBAR + 74, layout.width - 50, FONT, MUTED,
                           b"New versions and apps come later through Version Manager.");
                button(frame, layout.primary, Icon::System, b"Restart", ACCENT);
            }
        }

        frame.fill(layout.footer, PAPER_SHADED);
        frame.fill(Rect::new(0, layout.footer.y, layout.width, 1), RULE);
        if self.status_error {
            frame.fill(Rect::new(0, layout.footer.y + 1, 2, FOOTER - 1), ERROR);
        }
        frame.text(10, layout.footer.y + 4, layout.width - 20, FONT,
                   if self.status_error { ERROR } else { INK }, self.status.get());
        window.present(frame)
    }
}

/// A button with an icon to the left of its label.
fn button(frame: &mut Frame, area: Rect, icon: Icon, label: &[u8], color: u32) {
    frame.fill(Rect::new(area.x + 1, area.y + 1, area.w - 2, area.h - 2), HEADER_PAPER);
    frame.outline(area, RULE);
    let width = 16 + 6 + text_width(label, FONT);
    let x = area.x + (area.w - width) / 2;
    frame.icon(x, area.y + (area.h - 16) / 2, icon, color);
    frame.text(x + 22, area.y + (area.h - 15) / 2, area.w - (x - area.x) - 26, FONT, color,
               label);
}

fn text_button(frame: &mut Frame, area: Rect, label: &[u8]) {
    frame.fill(Rect::new(area.x + 1, area.y + 1, area.w - 2, area.h - 2), HEADER_PAPER);
    frame.outline(area, RULE);
    let width = text_width(label, FONT);
    frame.text(area.x + (area.w - width) / 2, area.y + (area.h - 15) / 2, area.w - 8, FONT,
               MUTED, label);
}

// The drawing list lives outside the 8 KiB stack.
static mut SETUP: Setup = Setup::new();

fn run() -> Result<()> {
    let window = Window::open(c"GemOS Setup", FIRST_WIDTH as u32, FIRST_HEIGHT as u32,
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
            Some(Event::CloseRequested) => return Ok(()),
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
