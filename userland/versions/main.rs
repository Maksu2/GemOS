#![no_std]

//! Version Manager: GemOS and the installed apps with their versions, and
//! the packages on a USB stick, a CD and the floppy in drive A that can be
//! installed or are newer (include/gemos/package_abi.h, docs/PACKAGES.md).
//! It reads all three when it opens and on Check drives (or R).

use core::cmp::Ordering;
use core::ffi::c_char;
use gemos::package::{self, LIST_MAX, PackageInfo, Source};
use gemos::t;
use gemos::theme::*;
use gemos::window::{Align, Event, Frame, Icon, Key, Rect, Window, look, phrase, text_width};
use gemos::{Result, debug_write};

const FIRST_WIDTH: i32 = 538;
const FIRST_HEIGHT: i32 = 416;
const CARD: i32 = 54;
const PACE: i32 = 60;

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

    fn number(&mut self, mut value: usize) -> &mut Self {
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

    fn get(&self) -> &[u8] {
        &self.bytes[..self.len]
    }

    /// "[VERSIONS] ..." lines: tools/smoke.py waits for them.
    fn log(&self) {
        let mut line = Text::EMPTY;
        line.push(b"[VERSIONS] ").push(self.get()).push(b"\n");
        if let Ok(text) = core::str::from_utf8(line.get()) {
            debug_write(text);
        }
    }
}

fn number_at(bytes: &[u8]) -> (u64, usize) {
    let mut value = 0u64;
    let mut used = 0;
    while used < bytes.len() && bytes[used].is_ascii_digit() {
        value = value.saturating_mul(10).saturating_add(u64::from(bytes[used] - b'0'));
        used += 1;
    }
    (value, used)
}

/// Compare "1.2.0", "0.3.0-test.2": numbers part by part (a missing part
/// is 0); a version with a pre-release ("-test.2") comes before the same
/// version without one; pre-release parts compare as numbers when both
/// are numbers, else byte by byte. "+build" is ignored.
fn compare_versions(a: &[u8], b: &[u8]) -> Ordering {
    fn split(v: &[u8]) -> (&[u8], &[u8]) {
        let v = &v[..v.iter().position(|&c| c == b'+').unwrap_or(v.len())];
        match v.iter().position(|&c| c == b'-') {
            Some(dash) => (&v[..dash], &v[dash + 1..]),
            None => (v, &[]),
        }
    }
    let ((mut core_a, pre_a), (mut core_b, pre_b)) = (split(a), split(b));
    while !core_a.is_empty() || !core_b.is_empty() {
        let (x, used_a) = number_at(core_a);
        let (y, used_b) = number_at(core_b);
        if x != y {
            return x.cmp(&y);
        }
        core_a = core_a.get(used_a + 1..).unwrap_or(&[]);
        core_b = core_b.get(used_b + 1..).unwrap_or(&[]);
    }
    match (pre_a.is_empty(), pre_b.is_empty()) {
        (true, true) => return Ordering::Equal,
        (true, false) => return Ordering::Greater,
        (false, true) => return Ordering::Less,
        _ => {}
    }
    let mut parts_a = pre_a.split(|&c| c == b'.');
    let mut parts_b = pre_b.split(|&c| c == b'.');
    loop {
        match (parts_a.next(), parts_b.next()) {
            (None, None) => return Ordering::Equal,
            (None, Some(_)) => return Ordering::Less,
            (Some(_), None) => return Ordering::Greater,
            (Some(x), Some(y)) => {
                let numeric = |p: &[u8]| !p.is_empty() && p.iter().all(u8::is_ascii_digit);
                let order = if numeric(x) && numeric(y) {
                    number_at(x).0.cmp(&number_at(y).0)
                } else {
                    x.cmp(y)
                };
                if order != Ordering::Equal {
                    return order;
                }
            }
        }
    }
}

/// Packages found on the stick, the CD and the floppy together.
const FOUND_MAX: usize = 3 * LIST_MAX;

/// What can be done with a package on a drive.
#[derive(Clone, Copy, PartialEq)]
enum Offer {
    Install,
    Update,
    Installed,
    Older,
    AfterRestart,
    Broken,
}

impl Offer {
    fn can_install(self) -> bool {
        matches!(self, Offer::Install | Offer::Update)
    }
}

struct Manager {
    installed: [PackageInfo; LIST_MAX],
    installed_count: usize,
    /// The stick's packages first, then the CD's, then the floppy's.
    found: [PackageInfo; FOUND_MAX],
    found_count: usize,
    scratch: [PackageInfo; LIST_MAX],
    usb_problem: Option<i32>,
    cd_problem: Option<i32>,
    floppy_problem: Option<i32>,
    selected: Option<usize>,
    first: usize,
    /// GemOS version installed by this window: it runs after a restart.
    restart_version: Text,
    working: Option<usize>,
    status: Text,
    status_error: bool,
    width: i32,
    height: i32,
}

impl Manager {
    const fn new() -> Self {
        Self {
            installed: [PackageInfo::EMPTY; LIST_MAX],
            installed_count: 0,
            found: [PackageInfo::EMPTY; FOUND_MAX],
            found_count: 0,
            scratch: [PackageInfo::EMPTY; LIST_MAX],
            usb_problem: None,
            cd_problem: None,
            floppy_problem: None,
            selected: None,
            first: 0,
            restart_version: Text::EMPTY,
            working: None,
            status: Text::EMPTY,
            status_error: false,
            width: FIRST_WIDTH,
            height: FIRST_HEIGHT,
        }
    }

    fn installed(&self) -> &[PackageInfo] {
        &self.installed[..self.installed_count]
    }

    fn offer(&self, package: &PackageInfo) -> Offer {
        if package.valid == 0 {
            return Offer::Broken;
        }
        let Some(current) = self.installed().iter().find(|p| p.name() == package.name()) else {
            return Offer::Install;
        };
        if package.kind == package::SYSTEM && self.restart_version.len > 0 &&
            compare_versions(package.version(), self.restart_version.get()) != Ordering::Greater
        {
            return Offer::AfterRestart;
        }
        match compare_versions(package.version(), current.version()) {
            Ordering::Greater => Offer::Update,
            Ordering::Equal => Offer::Installed,
            Ordering::Less => Offer::Older,
        }
    }

    fn say(&mut self, error: bool, text: &[u8]) {
        self.status = Text::EMPTY;
        self.status.push(text);
        self.status_error = error;
    }

    fn load_installed(&mut self) {
        self.installed_count = package::list(Source::Installed, &mut self.installed).unwrap_or(0);
    }

    fn first_installable(&self) -> Option<usize> {
        (0..self.found_count).find(|&i| self.offer(&self.found[i]).can_install())
    }

    fn ready(&self, from: usize) -> usize {
        (from..self.found_count).filter(|&i| self.offer(&self.found[i]).can_install()).count()
    }

    /// Add the packages of one drive to the list; its problem, if any.
    fn read_medium(&mut self, source: Source) -> Option<i32> {
        let mut line = Text::EMPTY;
        line.push(medium_name(source)).push(b": ");
        let problem = match package::list(source, &mut self.scratch) {
            Ok(count) => {
                let first = self.found_count;
                for i in 0..count {
                    if self.found_count < FOUND_MAX {
                        self.found[self.found_count] = self.scratch[i];
                        self.found_count += 1;
                    }
                }
                line.number(count).push(b" package(s), ").number(self.ready(first))
                    .push(b" to install");
                None
            }
            Err(error) => {
                line.push(problem_text(source, error.0));
                Some(error.0)
            }
        };
        line.log();
        problem
    }

    fn check_drives(&mut self, window: &Window) {
        self.say(false, t!("Checking the drives…"));
        self.found_count = 0;
        self.selected = None;
        let _ = self.render(window);
        self.usb_problem = self.read_medium(Source::Usb);
        self.cd_problem = self.read_medium(Source::Cd);
        self.floppy_problem = self.read_medium(Source::Floppy);
        let count = self.found_count;
        let ready = self.ready(0);
        let mut line = Text::EMPTY;
        line.push(b"Packages: ").number(count).push(b", ").number(ready).push(b" to install");
        self.say(false, b"");
        self.selected = self.first_installable().or(if count > 0 { Some(0) } else { None });
        line.log();
    }

    fn install(&mut self, index: usize, window: &Window) {
        let package = self.found[index];
        if !self.offer(&package).can_install() {
            return;
        }
        let source = source_of(&package);
        self.say(false, b"");
        self.working = Some(index);
        let _ = self.render(window);
        let mut line = Text::EMPTY;
        let result = package::install(source, package.file());
        self.working = None;
        match result {
            Ok(()) => {
                line.push(b"Installed ").push(package.file());
                if package.kind == package::SYSTEM {
                    self.restart_version = Text::EMPTY;
                    self.restart_version.push(package.version());
                }
                self.load_installed();
                if let Some(next) = self.first_installable() {
                    self.selected = Some(next);
                }
            }
            Err(error) => {
                let reason: &[u8] = if error.0 == package::FORMAT {
                    t!("This package is damaged")
                } else {
                    problem_text(source, error.0)
                };
                line.push(b"Could not install ").push(package.file()).push(b": ").push(reason);
                self.say(true, reason);
            }
        }
        line.log();
    }

    /// The card of a found package; None when it lies below the window.
    fn card(&self, index: usize) -> Option<Rect> {
        let y = 140 + (index.checked_sub(self.first)?) as i32 * PACE;
        (y + CARD < self.height - 50).then(|| Rect::new(16, y, self.width - 32, CARD))
    }

    fn action(&self, index: usize) -> Option<Rect> {
        let label = match self.offer(&self.found[index]) {
            Offer::Install => t!("Install"),
            Offer::Update => t!("Update"),
            _ => return None,
        };
        let card = self.card(index)?;
        let width = button_width(label);
        Some(Rect::new(card.x + card.w - 14 - width, card.y + 13, width, 28))
    }

    fn check_button(&self) -> Rect {
        let width = button_width(t!("Check drives"));
        Rect::new(self.width - 18 - width, self.height - 44, width, 28)
    }

    fn restart_button(&self) -> Rect {
        let width = button_width(t!("Restart"));
        Rect::new(self.check_button().x - 8 - width, self.height - 44, width, 28)
    }

    fn keep_in_view(&mut self) {
        if let Some(index) = self.selected {
            if index < self.first { self.first = index; }
            while self.card(index).is_none() && self.first < index { self.first += 1; }
        }
    }

    fn event(&mut self, event: Event, window: &Window) -> bool {
        match event {
            Event::Resize { width, height } => {
                self.width = width;
                self.height = height;
            }
            Event::Key { key: Key::Up, .. } => {
                self.selected = match self.selected {
                    Some(i) if i > 0 => Some(i - 1),
                    Some(i) => Some(i),
                    None if self.found_count > 0 => Some(0),
                    None => None,
                };
            }
            Event::Key { key: Key::Down, .. } => {
                self.selected = match self.selected {
                    Some(i) if i + 1 < self.found_count => Some(i + 1),
                    Some(i) => Some(i),
                    None if self.found_count > 0 => Some(0),
                    None => None,
                };
            }
            Event::Key { key: Key::Enter, .. } => {
                if let Some(index) = self.selected {
                    self.install(index, window);
                }
            }
            Event::Key { key: Key::Byte(b'r' | b'R'), control: false, alt: false, .. } => {
                self.check_drives(window);
            }
            Event::LeftPress(pointer) => {
                if self.check_button().contains(pointer.x, pointer.y) {
                    self.check_drives(window);
                } else if self.restart_version.len > 0 && self.restart_button().contains(pointer.x, pointer.y) {
                    debug_write("[VERSIONS] Restarting\n");
                    if let Err(error) = gemos::setup::restart() {
                        self.say(true, problem_text(Source::Installed, error.0));
                    }
                } else if let Some(index) = (0..self.found_count)
                    .find(|&i| self.card(i).is_some_and(|card| card.contains(pointer.x, pointer.y)))
                {
                    self.selected = Some(index);
                    if self.action(index).is_some_and(|button| button.contains(pointer.x, pointer.y)) {
                        self.install(index, window);
                    }
                }
            }
            _ => return false,
        }
        self.keep_in_view();
        true
    }

    fn render(&mut self, window: &Window) -> Result<()> {
        // One thread runs in the process, and a frame is larger than its stack likes.
        let frame = unsafe { &mut *(&raw mut FRAME) };
        self.draw(frame, window)
    }

    fn draw(&self, frame: &mut Frame, window: &Window) -> Result<()> {
        let mut buffer = [0; 128];
        frame.clear();
        frame.fill(Rect::new(0, 0, self.width, self.height), PAPER);
        frame.label(Rect::new(20, 0, self.width - 130, 40), STRONG, Align::Left, MUTED, t!("Versions"));

        // GemOS itself
        frame.sign(24, 52, 46, SIGN_GEM, ACCENT);
        let mut heading = Text::EMPTY;
        heading.push(b"GemOS");
        if let Some(system) = self.installed().first() {
            heading.push(b" ").push(system.version());
        }
        frame.label(Rect::new(88, 48, self.width - 100, 30), HEAD, Align::Left, INK, heading.get());
        let waiting = self.found[..self.found_count].iter()
            .find(|p| p.kind == package::SYSTEM && self.offer(p) == Offer::Update);
        let state = if self.restart_version.len > 0 {
            t!("The new version starts working after a restart")
        } else if let Some(package) = waiting {
            phrase(t!("Version % is waiting"), package.version(), &mut buffer)
        } else if self.found_count > 0 {
            t!("You have the newest version")
        } else {
            t!("New versions come on a USB stick or a CD")
        };
        frame.label(Rect::new(88, 76, self.width - 100, 22), TEXT, Align::Left, MUTED, state);

        frame.label(Rect::new(24, 114, self.width - 48, 20), SMALL, Align::Left, MUTED, t!("On the drives"));
        for i in self.first..self.found_count {
            let Some(card) = self.card(i) else { break };
            let info = &self.found[i];
            let offer = self.offer(info);
            frame.round(card, 9, if self.selected == Some(i) { PICK } else { SIDE });
            frame.picture(card.x + 12, card.y + 13, 28, sign_of(info));
            let name = if info.valid != 0 { info.title() } else { info.file() };
            frame.label(Rect::new(card.x + 54, card.y + 9, card.w - 200, 19), STRONG, Align::Left, INK, name);
            let current = self.installed().iter().find(|p| p.name() == info.name());
            let mut both = Text::EMPTY;
            let detail = if self.working == Some(i) {
                t!("Installing, leave the drive alone")
            } else {
                match (offer, current) {
                    (Offer::Broken, _) => t!("This package is damaged"),
                    (Offer::AfterRestart, _) => t!("The new version starts working after a restart"),
                    (Offer::Installed, _) => phrase(t!("Version %, installed"), info.version(), &mut buffer),
                    (_, Some(mine)) => {
                        both.push(info.version()).push(b"\x02").push(mine.version());
                        phrase(t!("Version %, you have %"), both.get(), &mut buffer)
                    }
                    _ => phrase(t!("Version %"), info.version(), &mut buffer),
                }
            };
            let color = if offer == Offer::Broken { ERROR } else { MUTED };
            frame.label(Rect::new(card.x + 54, card.y + 27, card.w - 200, 18), SMALL, Align::Left, color, detail);
            if self.working == Some(i) {
                frame.progress(Rect::new(card.x + card.w - 134, card.y + 24, 120, 6), 500);
            } else if let Some(button) = self.action(i) {
                frame.button(button, look::MAIN, if offer == Offer::Update { t!("Update") } else { t!("Install") });
            } else if matches!(offer, Offer::Installed | Offer::AfterRestart) {
                frame.sign(card.x + card.w - 36, card.y + 17, 20, SIGN_DONE, ACCENT);
            }
            let medium = match source_of(info) {
                Source::Usb => SIGN_USB,
                Source::Cd => SIGN_CD,
                _ => SIGN_DRIVE,
            };
            frame.sign(card.x + card.w - 160, card.y + 19, 16, medium, MUTED);
        }
        if self.found_count == 0 {
            let card = Rect::new(16, 140, self.width - 32, 3 * 24 + 16);
            frame.round(card, 9, SIDE);
            let drives = [(Source::Usb, SIGN_USB, self.usb_problem), (Source::Cd, SIGN_CD, self.cd_problem),
                          (Source::Floppy, SIGN_DRIVE, self.floppy_problem)];
            for (i, (source, sign, problem)) in drives.into_iter().enumerate() {
                let y = card.y + 8 + i as i32 * 24;
                frame.sign(card.x + 14, y + 4, 16, sign, MUTED);
                let text = problem.map_or(t!("No packages here"), |code| problem_text(source, code));
                frame.label(Rect::new(card.x + 42, y, card.w - 56, 24), TEXT, Align::Left, MUTED, text);
            }
        }
        frame.label(Rect::new(24, self.height - 44, self.restart_button().x - 34, 28), TEXT, Align::Left,
                    if self.status_error { ERROR } else { MUTED }, self.status.get());
        frame.button(self.check_button(), 0, t!("Check drives"));
        if self.restart_version.len > 0 {
            frame.button(self.restart_button(), look::MAIN, t!("Restart"));
        }
        window.present(frame)
    }
}

fn button_width(label: &[u8]) -> i32 { (text_width(label, STRONG) + 26).max(64) }

fn sign_of(info: &PackageInfo) -> u32 {
    match (info.valid, info.kind) {
        (0, _) => SIGN_TEXT,
        (_, package::SYSTEM) => SIGN_VERSIONS,
        _ if info.name() == b"rich-text" => SIGN_RICH,
        _ => SIGN_PACK,
    }
}

fn source_of(info: &PackageInfo) -> Source {
    match info.source {
        3 => Source::Usb,
        2 => Source::Cd,
        _ => Source::Floppy,
    }
}

fn medium_name(source: Source) -> &'static [u8] {
    match source {
        Source::Usb => b"USB",
        Source::Cd => b"CD",
        _ => b"Floppy",
    }
}

fn problem_text(source: Source, code: i32) -> &'static [u8] {
    match (code, source) {
        (package::NO_DISK, Source::Usb) => t!("There is no USB stick"),
        (package::NO_DISK, Source::Cd) => t!("There is no CD in the drive"),
        (package::NO_DISK, _) => t!("There is no floppy in the drive"),
        (package::IO, Source::Usb) => t!("The USB stick cannot be read"),
        (package::IO, Source::Cd) => t!("The CD cannot be read"),
        (package::IO, _) => t!("The floppy cannot be read"),
        (package::FORMAT, Source::Usb) => t!("The stick is not FAT, or is damaged"),
        (package::FORMAT, Source::Cd) => t!("This CD has no files GemOS can read"),
        (package::FORMAT, _) => t!("This floppy has no files GemOS can read"),
        (package::DENIED, _) => t!("GemOS did not start from its disk"),
        (-4, _) => t!("The disk is full"),
        (-9, _) => t!("There is no disk with GemOS"),
        (-5, Source::Usb) => t!("The drive is busy"),
        (-5, Source::Cd) => t!("The drive is busy"),
        (-5, _) => t!("The drive is busy"),
        _ => t!("That did not work"),
    }
}

// The drawing list and the package lists live outside the 8 KiB stack.
static mut FRAME: Frame = Frame::new();
static mut MANAGER: Manager = Manager::new();

fn run() -> Result<()> {
    let window = Window::open_whole(c"\x01Versions", FIRST_WIDTH as u32, FIRST_HEIGHT as u32,
                              Icon::Versions)?;
    // GemOS starts one thread in the process. Only this loop uses the state.
    let manager = unsafe { &mut *(&raw mut MANAGER) };
    manager.load_installed();
    manager.check_drives(&window);
    let mut dirty = true;
    loop {
        if dirty && manager.render(&window).is_err() {
            debug_write("[VERSIONS] The kernel refused a frame\n");
        }
        let event = window.wait_event(gemos::WAIT_FOREVER)?;
        dirty = match event {
            Some(Event::CloseRequested) => return Ok(()),
            Some(event) => manager.event(event, &window),
            None => false,
        };
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn main(_argc: i32, _argv: *const *const c_char) -> i32 {
    match run() {
        Ok(()) => 0,
        Err(_) => {
            debug_write("[VERSIONS] Could not run the window\n");
            1
        }
    }
}
