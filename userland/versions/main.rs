#![no_std]

//! Version Manager: GemOS and the installed apps with their versions, and
//! the packages on the floppy in drive A that can be installed or are
//! newer (include/gemos/package_abi.h, docs/PACKAGES.md). It reads the
//! floppy when it opens and on Check floppy (or R).

use core::cmp::Ordering;
use core::ffi::c_char;
use gemos::package::{self, LIST_MAX, PackageInfo, Source};
use gemos::window::{Event, Frame, Icon, Key, Rect, Window, text_width};
use gemos::{Result, debug_write};

const FIRST_WIDTH: i32 = 540;
const FIRST_HEIGHT: i32 = 400;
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

/// What can be done with a package on the floppy.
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
    frame: Frame,
    installed: [PackageInfo; LIST_MAX],
    installed_count: usize,
    floppy: [PackageInfo; LIST_MAX],
    floppy_count: usize,
    floppy_problem: Option<i32>,
    selected: Option<usize>,
    /// GemOS version installed by this window: it runs after a restart.
    restart_version: Text,
    status: Text,
    status_error: bool,
    width: i32,
    height: i32,
}

impl Manager {
    const fn new() -> Self {
        Self {
            frame: Frame::new(),
            installed: [PackageInfo::EMPTY; LIST_MAX],
            installed_count: 0,
            floppy: [PackageInfo::EMPTY; LIST_MAX],
            floppy_count: 0,
            floppy_problem: None,
            selected: None,
            restart_version: Text::EMPTY,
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

    fn set_status(&mut self, error: bool, parts: &[&[u8]]) {
        self.status = Text::EMPTY;
        for part in parts {
            self.status.push(part);
        }
        self.status_error = error;
    }

    fn load_installed(&mut self) {
        self.installed_count = package::list(Source::Installed, &mut self.installed).unwrap_or(0);
    }

    fn first_installable(&self) -> Option<usize> {
        (0..self.floppy_count).find(|&i| self.offer(&self.floppy[i]).can_install())
    }

    fn check_floppy(&mut self, window: &Window) {
        self.set_status(false, &[b"Reading the floppy in drive A..."]);
        self.floppy_count = 0;
        self.selected = None;
        let _ = self.render(window);
        let mut line = Text::EMPTY;
        match package::list(Source::Floppy, &mut self.floppy) {
            Ok(count) => {
                self.floppy_count = count;
                self.floppy_problem = None;
                let ready = (0..count).filter(|&i| self.offer(&self.floppy[i]).can_install())
                    .count();
                line.push(b"Floppy: ").number(count).push(b" package(s), ")
                    .number(ready).push(b" to install");
                if count == 0 {
                    self.set_status(false, &[b"No packages on this floppy."]);
                } else if ready == 0 {
                    self.set_status(false, &[b"Everything on the floppy is installed."]);
                } else {
                    self.set_status(false, &[b"Choose Install or Update, or press Enter."]);
                }
                self.selected = self.first_installable().or(if count > 0 { Some(0) } else { None });
            }
            Err(error) => {
                self.floppy_problem = Some(error.0);
                line.push(b"Floppy: ").push(problem_text(error.0));
                self.set_status(true, &[problem_text(error.0)]);
            }
        }
        line.log();
    }

    fn install(&mut self, index: usize, window: &Window) {
        let package = self.floppy[index];
        if !self.offer(&package).can_install() {
            return;
        }
        self.set_status(false, &[b"Installing ", package.title(), b" ", package.version(), b"..."]);
        let _ = self.render(window);
        let mut line = Text::EMPTY;
        match package::install(package.file()) {
            Ok(()) => {
                line.push(b"Installed ").push(package.file());
                if package.kind == package::SYSTEM {
                    self.restart_version = Text::EMPTY;
                    self.restart_version.push(package.version());
                    self.set_status(false, &[b"GemOS ", package.version(),
                                             b" is installed. Restart the computer to use it."]);
                } else {
                    self.set_status(false, &[b"Installed ", package.title(), b" ",
                                             package.version(), b". It is in the Apps menu."]);
                }
                self.load_installed();
                if let Some(next) = self.first_installable() {
                    self.selected = Some(next);
                }
            }
            Err(error) => {
                let reason: &[u8] = if error.0 == package::FORMAT {
                    b"The package is damaged."
                } else {
                    problem_text(error.0)
                };
                line.push(b"Could not install ").push(package.file()).push(b": ").push(reason);
                self.set_status(true, &[b"Could not install ", package.title(), b": ", reason]);
            }
        }
        line.log();
    }

    fn layout(&self) -> Layout {
        Layout::new(self.width, self.height, self.installed_count, self.floppy_count)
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
                    None if self.floppy_count > 0 => Some(0),
                    None => None,
                };
            }
            Event::Key { key: Key::Down, .. } => {
                self.selected = match self.selected {
                    Some(i) if i + 1 < self.floppy_count => Some(i + 1),
                    Some(i) => Some(i),
                    None if self.floppy_count > 0 => Some(0),
                    None => None,
                };
            }
            Event::Key { key: Key::Enter, .. } => {
                if let Some(index) = self.selected {
                    self.install(index, window);
                }
            }
            Event::Key { key: Key::Byte(b'r' | b'R'), control: false, alt: false } => {
                self.check_floppy(window);
            }
            Event::LeftPress(pointer) => {
                let layout = self.layout();
                if layout.check.contains(pointer.x, pointer.y) {
                    self.check_floppy(window);
                } else if let Some(index) = layout.floppy_row_at(pointer.y) {
                    if index < self.floppy_count {
                        self.selected = Some(index);
                        if layout.action(index).contains(pointer.x, pointer.y) {
                            self.install(index, window);
                        }
                    }
                }
            }
            _ => return false,
        }
        true
    }

    fn render(&mut self, window: &Window) -> Result<()> {
        let layout = self.layout();
        let offers: [Offer; LIST_MAX] = core::array::from_fn(|i| {
            if i < self.floppy_count { self.offer(&self.floppy[i]) } else { Offer::Broken }
        });
        let frame = &mut self.frame;
        frame.clear();

        // toolbar: GemOS and its version, Check floppy
        let mut heading = Text::EMPTY;
        if let Some(system) = self.installed[..self.installed_count].first() {
            heading.push(b"GemOS ").push(system.version());
        }
        frame.icon(12, 10, Icon::System, ACCENT);
        frame.text(36, 10, layout.check.x - 44, 14, INK, heading.get());
        icon_button(frame, layout.check, Icon::Floppy, b"Check floppy", INK);
        frame.fill(Rect::new(0, TOOLBAR - 1, layout.width, 1), RULE);

        section(frame, &layout, layout.installed_header, None, b"Installed", b"Version");
        for (i, info) in self.installed[..self.installed_count].iter().enumerate() {
            let row = layout.installed_row(i);
            if row.y + ROW > layout.floppy_header.y {
                break;
            }
            let kind: &[u8] = if info.kind == package::SYSTEM { b"System" } else { b"App" };
            frame.icon(12, row.y + 5, kind_icon(info), INK);
            frame.text(38, row.y + 5, layout.version_x - 184, FONT, INK, info.title());
            frame.text(layout.version_x - 140, row.y + 5, 132, FONT, MUTED, kind);
            frame.text(layout.version_x, row.y + 5, layout.width - layout.version_x - 8, FONT,
                       INK, info.version());
            frame.fill(Rect::new(10, row.y + ROW - 1, layout.width - 20, 1), HEADER_PAPER);
        }

        section(frame, &layout, layout.floppy_header, Some(Icon::Floppy),
                b"On the floppy (drive A)", b"Version");
        if self.floppy_count == 0 {
            let note: &[u8] = match self.floppy_problem {
                Some(code) => problem_text(code),
                None => b"No packages.",
            };
            frame.text(38, layout.floppy_header.y + HEADER + 6, layout.width - 52, FONT, MUTED,
                       note);
        }
        for i in 0..self.floppy_count {
            let row = layout.floppy_row(i);
            if row.y + ROW > layout.footer.y {
                break;
            }
            let info = &self.floppy[i];
            if self.selected == Some(i) {
                frame.fill(row, SELECTION);
                frame.fill(Rect::new(row.x, row.y, 2, row.h), ACCENT);
            }
            let name = if info.valid != 0 { info.title() } else { info.file() };
            frame.icon(12, row.y + 5, kind_icon(info), if info.valid != 0 { INK } else { MUTED });
            frame.text(38, row.y + 5, layout.version_x - 46, FONT, INK, name);
            frame.text(layout.version_x, row.y + 5, layout.action_x - layout.version_x - 8,
                       FONT, INK, if info.valid != 0 { info.version() } else { b"" });
            let action = layout.action(i);
            match offers[i] {
                Offer::Install => button(frame, action, b"Install", ACCENT),
                Offer::Update => button(frame, action, b"Update", ACCENT),
                Offer::Installed => note(frame, action, b"Installed", GOOD),
                Offer::Older => note(frame, action, b"Older", MUTED),
                Offer::AfterRestart => note(frame, action, b"Restart", ACCENT),
                Offer::Broken => note(frame, action, b"Not a package", ERROR),
            }
            frame.fill(Rect::new(10, row.y + ROW - 1, layout.width - 20, 1), HEADER_PAPER);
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

fn problem_text(code: i32) -> &'static [u8] {
    match code {
        package::NO_DISK => b"No disk in drive A.",
        package::IO => b"The floppy could not be read.",
        package::FORMAT => b"Not a FAT12 floppy, or a damaged package.",
        package::DENIED => b"GemOS does not start from the disk it would change.",
        -4 => b"Not enough free space on the disk.",
        -9 => b"There is no GemOS disk to install to.",
        -5 => b"The floppy drive is busy.",
        _ => b"Something went wrong.",
    }
}

struct Layout {
    width: i32,
    check: Rect,
    installed_header: Rect,
    floppy_header: Rect,
    footer: Rect,
    version_x: i32,
    action_x: i32,
}

impl Layout {
    fn new(width: i32, height: i32, installed: usize, _floppy: usize) -> Self {
        let installed_header = Rect::new(0, TOOLBAR, width, HEADER);
        let rows = installed.max(1) as i32;
        let floppy_y = (TOOLBAR + HEADER + rows * ROW + 8).min(height - FOOTER - HEADER);
        Self {
            width,
            check: Rect::new(width - 132, 6, 124, 24),
            installed_header,
            floppy_header: Rect::new(0, floppy_y, width, HEADER),
            footer: Rect::new(0, height - FOOTER, width, FOOTER),
            version_x: (width - 220).max(160),
            action_x: width - 110,
        }
    }

    fn installed_row(&self, index: usize) -> Rect {
        Rect::new(0, self.installed_header.y + HEADER + index as i32 * ROW, self.width, ROW)
    }

    fn floppy_row(&self, index: usize) -> Rect {
        Rect::new(0, self.floppy_header.y + HEADER + index as i32 * ROW, self.width, ROW)
    }

    fn floppy_row_at(&self, y: i32) -> Option<usize> {
        let top = self.floppy_header.y + HEADER;
        if y < top || y >= self.footer.y {
            return None;
        }
        Some(((y - top) / ROW) as usize)
    }

    fn action(&self, index: usize) -> Rect {
        let row = self.floppy_row(index);
        Rect::new(self.action_x, row.y + 2, 100, ROW - 4)
    }
}

/// The icon of a package: the GemOS gem, a parcel for an app, a plain file
/// for something that is not a package.
fn kind_icon(info: &PackageInfo) -> Icon {
    match (info.valid, info.kind) {
        (0, _) => Icon::File,
        (_, package::SYSTEM) => Icon::System,
        _ => Icon::Package,
    }
}

fn section(frame: &mut Frame, layout: &Layout, area: Rect, icon: Option<Icon>, title: &[u8],
           column: &[u8]) {
    frame.fill(area, HEADER_PAPER);
    let x = match icon {
        Some(icon) => {
            frame.icon(12, area.y + 4, icon, MUTED);
            36
        }
        None => 12,
    };
    frame.text(x, area.y + 5, layout.version_x - x - 8, FONT, MUTED, title);
    frame.text(layout.version_x, area.y + 5, 100, FONT, MUTED, column);
    frame.fill(Rect::new(0, area.y + area.h - 1, layout.width, 1), RULE);
}

fn button(frame: &mut Frame, area: Rect, label: &[u8], color: u32) {
    frame.fill(Rect::new(area.x + 1, area.y + 1, area.w - 2, area.h - 2), HEADER_PAPER);
    frame.outline(area, RULE);
    let width = text_width(label, FONT);
    frame.text(area.x + (area.w - width) / 2, area.y + (area.h - 15) / 2, area.w - 8, FONT,
               color, label);
}

/// A button with an icon to the left of its label.
fn icon_button(frame: &mut Frame, area: Rect, icon: Icon, label: &[u8], color: u32) {
    frame.fill(Rect::new(area.x + 1, area.y + 1, area.w - 2, area.h - 2), HEADER_PAPER);
    frame.outline(area, RULE);
    let width = 16 + 6 + text_width(label, FONT);
    let x = area.x + (area.w - width) / 2;
    frame.icon(x, area.y + (area.h - 16) / 2, icon, color);
    frame.text(x + 22, area.y + (area.h - 15) / 2, area.w - (x - area.x) - 26, FONT, color,
               label);
}

fn note(frame: &mut Frame, area: Rect, label: &[u8], color: u32) {
    frame.text(area.x + 6, area.y + (area.h - 15) / 2, area.w - 8, FONT, color, label);
}

// The drawing list and the package lists live outside the 8 KiB stack.
static mut MANAGER: Manager = Manager::new();

fn run() -> Result<()> {
    let window = Window::open(c"Version Manager", FIRST_WIDTH as u32, FIRST_HEIGHT as u32,
                              Icon::Versions)?;
    // GemOS starts one thread in the process. Only this loop uses the state.
    let manager = unsafe { &mut *(&raw mut MANAGER) };
    manager.load_installed();
    manager.check_floppy(&window);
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
