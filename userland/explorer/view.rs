use gemos::fs::{DirectoryEntry, DirectoryPage};
use gemos::window::{Frame, Icon, Rect, Window, text_width};
use gemos::Result;

use super::{Confirm, Explorer, Kind, NameAction, NamePrompt, PATH_BYTES};

const TOOLBAR: i32 = 44;
const HEADER: i32 = 25;
const ROW: i32 = 28;
const FOOTER: i32 = 28;
const SCROLLBAR: i32 = 14;
const TYPE_WIDTH: i32 = 88;
const SIZE_WIDTH: i32 = 62;
pub(super) const FONT: u32 = 13;

const PAPER: u32 = 0xfbfaf7;
const PAPER_SHADED: u32 = 0xf1efea;
const INK: u32 = 0x121212;
const MUTED: u32 = 0x4a463f;
const RULE: u32 = 0x8a857b;
const HOVER: u32 = 0xdcd8cf;
const ACCENT: u32 = 0xb4441a;
const SELECTION_INK: u32 = 0xffffff;
const ERROR: u32 = 0x953f32;

pub(super) struct Layout {
    pub width: i32,
    pub rows: u32,
    pub last_top: u32,
    pub back: Rect,
    pub up: Rect,
    pub new_folder: Rect,
    pub home: Rect,
    pub system: Rect,
    pub usb: Rect,
    pub list: Rect,
    pub track: Rect,
    pub content: Rect,
    pub field: Rect,
    pub accept: Rect,
    pub cancel: Rect,
    pub delete: Rect,
    sidebar: Rect,
    path: Rect,
    footer: Rect,
}

impl Layout {
    pub fn new(width: i32, height: i32, total: u32) -> Self {
        let sidebar = if width >= 480 { 134 } else { 102 };
        let available = (height - TOOLBAR - HEADER - FOOTER).max(0);
        // The retained frame has a fixed command budget in every video mode.
        let rows = ((available / ROW) as u32).min(36);
        let last_top = total.saturating_sub(rows);
        let list_y = TOOLBAR + HEADER;
        let list_width = width - sidebar - SCROLLBAR - 8;
        let list_height = rows as i32 * ROW;
        let right = width - 8;
        Self {
            width, rows, last_top,
            back: Rect::new(8, 3, 32, 32),
            up: Rect::new(42, 3, 32, 32),
            new_folder: Rect::new(right - 102, 3, 102, 32),
            home: Rect::new(6, TOOLBAR + 30, sidebar - 12, 30),
            system: Rect::new(6, TOOLBAR + 60, sidebar - 12, 30),
            usb: Rect::new(6, TOOLBAR + 120, sidebar - 12, 30),
            sidebar: Rect::new(0, TOOLBAR, sidebar, height - TOOLBAR - FOOTER),
            path: Rect::new(80, 3, right - 188, 32),
            list: Rect::new(sidebar + 6, list_y, list_width, list_height),
            track: Rect::new(sidebar + 6 + list_width, list_y, SCROLLBAR, list_height),
            content: Rect::new(sidebar, list_y, width - sidebar, available),
            field: Rect::new(96, 3, right - 206, 32),
            accept: Rect::new(right - 106, 3, 38, 32),
            cancel: Rect::new(right - 60, 3, 60, 32),
            delete: Rect::new(right - 128, 3, 60, 32),
            footer: Rect::new(0, height - FOOTER, width, FOOTER),
        }
    }

    pub fn cd(&self, media: u32) -> Rect {
        let y = if media & gemos::fs::MEDIA_USB != 0 { self.usb.y + self.usb.h } else { self.usb.y };
        Rect::new(self.usb.x, y, self.usb.w, self.usb.h)
    }

    pub fn row_at(&self, y: i32) -> u32 {
        ((y - self.list.y).max(0) / ROW) as u32
    }

    pub fn thumb(&self, first: u32, total: u32) -> Rect {
        let height = (self.track.h * self.rows as i32 / total as i32).max(16).min(self.track.h);
        let y = self.track.y +
            (self.track.h - height) * first.min(self.last_top) as i32 / self.last_top as i32;
        Rect::new(self.track.x + 3, y, self.track.w - 6, height)
    }
}

fn button(frame: &mut Frame, area: Rect, label: &[u8], color: u32) {
    let width = text_width(label, FONT).min(area.w - 8);
    frame.text(area.x + (area.w - width) / 2, area.y + 7, width, FONT, color, label);
}

fn field_box(frame: &mut Frame, area: Rect, edge: u32) {
    frame.round(area, 7, edge);
    frame.round(Rect::new(area.x + 1, area.y + 1, area.w - 2, area.h - 2), 6, PAPER);
}

fn place(frame: &mut Frame, area: Rect, icon: Icon, label: &[u8], selected: bool) {
    if selected {
        frame.round(area, 7, HOVER);
        frame.round(Rect::new(area.x, area.y + 8, 3, 14), 1, ACCENT);
    }
    frame.icon(area.x + 8, area.y + 7, icon, INK);
    frame.text(area.x + 33, area.y + 6, area.w - 36, FONT, INK, label);
}

pub(super) fn visible_name(prompt: &NamePrompt, field_width: i32) -> usize {
    let mut start = 0;
    while start < prompt.caret && text_width(&prompt.name[start..prompt.caret], FONT) > field_width - 13 {
        start = super::next_name_byte(prompt.bytes(), start);
    }
    start
}

fn name_toolbar(frame: &mut Frame, layout: &Layout, prompt: &NamePrompt) {
    let field = layout.field;
    let label: &[u8] = match prompt.action {
        NameAction::Create => b"New Folder",
        NameAction::CreateText => b"New File",
        NameAction::Rename(_) => b"Rename",
    };
    frame.text(8, field.y + 7, field.x - 15, FONT, INK, label);
    field_box(frame, field, ACCENT);
    button(frame, layout.accept, b"OK", INK);
    button(frame, layout.cancel, b"Cancel", MUTED);

    let start = visible_name(prompt, field.w);
    let text_x = field.x + 6;
    let available = field.w - 12;
    if prompt.selected {
        frame.fill(Rect::new(text_x, field.y + 3, text_width(prompt.bytes(), FONT).min(available),
                             field.h - 6), ACCENT);
    }
    frame.text(text_x, field.y + 7, available, FONT,
               if prompt.selected { SELECTION_INK } else { INK }, &prompt.bytes()[start..]);
    if !prompt.selected {
        let caret = text_x + text_width(&prompt.name[start..prompt.caret], FONT);
        frame.fill(Rect::new(caret, field.y + 4, 1, field.h - 8), ACCENT);
    }
}

fn confirm_toolbar(frame: &mut Frame, layout: &Layout, confirm: &Confirm) {
    let question: &[u8] = if confirm.directory {
        b"Delete this folder and everything in it?"
    } else {
        b"Delete this file?"
    };
    let name = confirm.path.name();
    let question_width = text_width(question, FONT);
    let room = layout.delete.x - 16;
    frame.text(8, 8, room, FONT, ERROR, question);
    frame.text(8 + question_width + 6, 8, room - question_width - 6, FONT, INK, name);
    button(frame, layout.delete, b"Delete", ERROR);
    button(frame, layout.cancel, b"Cancel", MUTED);
}

fn draw_entry(frame: &mut Frame, row: Rect, type_x: i32, size_x: i32,
              entry: &DirectoryEntry, info: Option<gemos::fs::DirectoryInfo>, selected: bool) {
    let (icon, label): (_, &[u8]) = match Kind::of(entry) {
        Kind::Directory => (Icon::Folder, b"Folder"),
        Kind::Text => (Icon::Text, b"Text file"),
        Kind::RichText => (Icon::Text, b"RTF document"),
        Kind::Bitmap => (Icon::Paint, b"BMP image"),
        Kind::Photo => (Icon::Paint, b"Photo"),
        Kind::Program => (Icon::Program, b"Program"),
        Kind::File => (Icon::File, b"File"),
    };
    if selected {
        frame.round(row, 6, ACCENT);
    }
    let ink = if selected { SELECTION_INK } else { INK };
    let muted = if selected { SELECTION_INK } else { MUTED };
    frame.icon(row.x + 8, row.y + 6, icon, ink);
    frame.text(row.x + 31, row.y + 5, type_x - row.x - 39, FONT, ink, entry.name());
    if type_x != size_x {
        frame.text(type_x, row.y + 5, size_x - type_x - 8, FONT, muted, label);
    }
    if !entry.is_directory() {
        let mut size = [0; 20];
        let value = match info {
            Some(info) if info.known() => size_text(info.size, &mut size),
            _ => "—".as_bytes(),
        };
        let end = row.x + row.w - 8;
        let width = text_width(value, FONT).min(end - size_x);
        frame.text(end - width, row.y + 5, width, FONT, muted, value);
    }
}

fn entry_at(page: &DirectoryPage, base: u32, index: u32) -> Option<&DirectoryEntry> {
    page.entries().get(index.checked_sub(base)? as usize)
}

fn size_text(bytes: u32, out: &mut [u8; 20]) -> &[u8] {
    if bytes >= 1024 * 1024 { number_text(bytes / (1024 * 1024), b" MiB", out) }
    else if bytes >= 1024 { number_text(bytes / 1024, b" KiB", out) }
    else { number_text(bytes, b" B", out) }
}

fn number_text<'a>(mut total: u32, suffix: &[u8], out: &'a mut [u8; 20]) -> &'a [u8] {

    out[10..10 + suffix.len()].copy_from_slice(suffix);
    let mut first = 10;
    loop {
        first -= 1;
        out[first] = b'0' + (total % 10) as u8;
        total /= 10;
        if total == 0 { break; }
    }
    &out[first..10 + suffix.len()]
}

pub(super) fn render(explorer: &mut Explorer, window: &Window) -> Result<()> {
    let layout = explorer.layout();
    let total = explorer.total();
    let Explorer { frame, path, usb, prompt, confirm, loaded, page, base, first, selected, status,
                   status_len, error, back_len, media, .. } = explorer;
    frame.clear();
    frame.chrome(Rect::new(0, 0, layout.width, TOOLBAR));

    if let Some(confirm) = confirm {
        confirm_toolbar(frame, &layout, confirm);
    } else if let Some(prompt) = prompt {
        name_toolbar(frame, &layout, prompt);
    } else {
        button(frame, layout.back, "‹".as_bytes(), if *back_len > 0 || usb.is_some() { INK } else { MUTED });
        button(frame, layout.up, "↑".as_bytes(), if path.len > 1 || usb.is_some() { INK } else { MUTED });
        if usb.is_none() && *media & gemos::fs::MEDIA_GEMFS != 0 {
            button(frame, layout.new_folder, b"New folder", INK);
        }
        let bytes = &path.bytes[..path.len];
        let home = gemos::fs::home().to_bytes();
        let mut alias = [0; PATH_BYTES];
        let shown = if let Some(usb) = usb {
            if usb.depth == 0 {
                &b"USB /"[..]
            } else {
                let label = usb.levels[usb.depth].label();
                alias[..6].copy_from_slice(b"USB / ");
                alias[6..6 + label.len()].copy_from_slice(label);
                &alias[..6 + label.len()]
            }
        } else if bytes.starts_with(home) &&
            (bytes.len() == home.len() || bytes.get(home.len()) == Some(&b'/'))
        {
            let tail = &bytes[home.len()..];
            alias[..4].copy_from_slice(b"Home");
            alias[4..4 + tail.len()].copy_from_slice(tail);
            &alias[..4 + tail.len()]
        } else {
            bytes
        };
        field_box(frame, layout.path, RULE);
        frame.icon(layout.path.x + 9, layout.path.y + 8, Icon::Folder, MUTED);
        frame.text(layout.path.x + 33, layout.path.y + 7, layout.path.w - 41, FONT, INK, shown);
    }

    frame.fill(layout.sidebar, PAPER_SHADED);
    if *media & gemos::fs::MEDIA_GEMFS != 0 {
        frame.text(14, TOOLBAR + 13, layout.sidebar.w - 22, 12, MUTED, b"Places");
        let at_home = path.cstr().to_bytes() == gemos::fs::home().to_bytes();
        place(frame, layout.home, Icon::Folder, b"Home", usb.is_none() && at_home);
        place(frame, layout.system, Icon::System, b"System", usb.is_none() && path.len == 1);
    }
    if *media & (gemos::fs::MEDIA_USB | gemos::fs::MEDIA_CD) != 0 {
        frame.text(14, TOOLBAR + 100, layout.sidebar.w - 22, 12, MUTED, b"Drives");
        if *media & gemos::fs::MEDIA_USB != 0 {
            place(frame, layout.usb, Icon::Usb, b"USB stick", usb.is_some());
        }
        if *media & gemos::fs::MEDIA_CD != 0 {
            place(frame, layout.cd(*media), Icon::Cd, b"CD drive", false);
        }
    }
    let size_x = layout.list.x + layout.list.w - SIZE_WIDTH;
    let type_x = size_x - if layout.list.w >= 280 { TYPE_WIDTH } else { 0 };
    let name_x = layout.list.x + 8;
    frame.text(name_x, TOOLBAR + 5, type_x - name_x, FONT, MUTED, b"Name");
    if type_x != size_x {
        frame.text(type_x, TOOLBAR + 5, TYPE_WIDTH - 8, FONT, MUTED, b"Type");
    }
    frame.text(size_x + 28, TOOLBAR + 5, SIZE_WIDTH - 28, FONT, MUTED, b"Size");
    if *loaded {
        for index in *first..(*first + layout.rows).min(total) {
            if let Some(entry) = entry_at(page, *base, index) {
                let y = layout.list.y + (index - *first) as i32 * ROW;
                draw_entry(frame, Rect::new(layout.list.x, y, layout.list.w, ROW), type_x,
                           size_x, entry, page.info((index - *base) as usize), *selected == Some(index));
            }
        }
    }
    if layout.last_top > 0 && layout.rows > 0 {
        frame.fill(layout.track, PAPER_SHADED);
        frame.round(layout.thumb(*first, total), 4, RULE);
    }

    frame.chrome(layout.footer);
    let mut count = [0; 20];
    frame.text(10, layout.footer.y + 4, 100, FONT, MUTED, number_text(total, if total == 1 { b" item" } else { b" items" }, &mut count));
    let current = if *loaded {
        selected.and_then(|index| entry_at(page, *base, index)).map(DirectoryEntry::name)
    } else {
        None
    };
    if *status_len > 0 && *error {
        frame.fill(Rect::new(0, layout.footer.y + 1, 2, FOOTER - 1), ERROR);
    }
    let (detail, color) = if *status_len > 0 {
        (&status[..*status_len], if *error { ERROR } else { INK })
    } else {
        (current.unwrap_or(b""), MUTED)
    };
    frame.text(116, layout.footer.y + 4, layout.width - 126, FONT, color, detail);
    window.present(frame)
}
