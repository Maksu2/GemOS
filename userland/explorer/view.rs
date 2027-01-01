use gemos::Result;
use gemos::fs::{self, DirectoryEntry, DirectoryPage};
use gemos::t;
use gemos::theme::*;
use gemos::window::{Align, Frame, Rect, Window, look, text_width};

use super::{Explorer, Kind, NameAction, NamePrompt};

const BAR: i32 = BAR_HEIGHT as i32;
const ROW: i32 = ROW_HEIGHT as i32;
pub(super) const FONT: u32 = TEXT;

pub(super) struct Layout {
    pub rows: u32,
    pub last_top: u32,
    pub back: Rect,
    pub find: Rect,
    pub new_folder: Rect,
    pub home: Rect,
    pub system: Rect,
    pub usb: Rect,
    pub list: Rect,
    pub track: Rect,
    pub content: Rect,
    side: Rect,
    title: Rect,
    note: Rect,
}

impl Layout {
    pub fn new(width: i32, height: i32, total: u32, back: bool) -> Self {
        let side = if width >= 440 { 138 } else { 110 };
        let top = BAR + 5;
        // The frame has a fixed number of commands in every video mode.
        let rows = (((height - top - 6).max(0) / ROW) as u32).min(30);
        let last_top = total.saturating_sub(rows);
        let bar = if last_top > 0 { 14 } else { 0 };
        let right = width - 90;
        let place = |index: i32, gap: i32| Rect::new(8, 12 + index * 31 + gap, side - 16, 29);
        let title = side + 20 + if back { 24 } else { 0 };
        Self {
            rows, last_top,
            side: Rect::new(0, 0, side, height),
            back: Rect::new(side + 12, 7, 28, 28),
            find: Rect::new(right - 68, 6, 28, 28),
            new_folder: Rect::new(right - 38, 6, 28, 28),
            home: place(0, 0),
            system: place(1, 0),
            usb: place(2, 12),
            title: Rect::new(title, 1, right - title - 72, BAR),
            list: Rect::new(side + 10, top, width - side - 20 - bar, rows as i32 * ROW),
            track: Rect::new(width - 22, top, 14, rows as i32 * ROW),
            content: Rect::new(side, top, width - side, height - top),
            note: Rect::new(side + 10, height - 38, width - side - 20, 30),
        }
    }

    pub fn cd(&self, media: u32) -> Rect {
        let y = if media & fs::MEDIA_USB != 0 { self.usb.y + 31 } else { self.usb.y };
        Rect::new(self.usb.x, y, self.usb.w, self.usb.h)
    }

    pub fn row_at(&self, y: i32) -> u32 {
        ((y - self.list.y).max(0) / ROW) as u32
    }

    pub fn row(&self, row: u32) -> Rect {
        Rect::new(self.list.x, self.list.y + row as i32 * ROW, self.list.w, ROW - 2)
    }

    /// Where a name is written: in its row, or after the last one.
    pub fn field(&self, row: u32) -> Rect {
        let row = self.row(row.min(self.rows.saturating_sub(1)));
        Rect::new(row.x + 30, row.y, row.w - 34, row.h)
    }

    pub fn thumb(&self, first: u32, total: u32) -> Rect {
        let height = (self.track.h * self.rows as i32 / total.max(1) as i32).max(24).min(self.track.h);
        let y = self.track.y +
            (self.track.h - height) * first.min(self.last_top) as i32 / self.last_top.max(1) as i32;
        Rect::new(self.track.x + 4, y, 6, height)
    }
}

fn place(frame: &mut Frame, area: Rect, sign: u32, label: &[u8], chosen: bool) {
    frame.row(area, if chosen { look::CHOSEN } else { 0 });
    frame.sign(area.x + 9, area.y + 6, 17, sign, ACCENT);
    frame.label(Rect::new(area.x + 35, area.y, area.w - 37, area.h),
                if chosen { STRONG } else { TEXT }, Align::Left, INK, label);
}

pub(super) fn visible_name(prompt: &NamePrompt, field_width: i32) -> usize {
    let mut start = 0;
    while start < prompt.caret && text_width(&prompt.name[start..prompt.caret], FONT) > field_width - 20 {
        start = super::next_name_byte(prompt.bytes(), start);
    }
    start
}

fn name_field(frame: &mut Frame, field: Rect, prompt: &NamePrompt) {
    let sign = match prompt.action {
        NameAction::Create => SIGN_FOLDER,
        NameAction::CreateText => SIGN_TEXT,
        NameAction::Rename(_) => 0,
    };
    frame.fill(Rect::new(field.x - 30, field.y, field.w + 34, field.h), PAPER);
    if sign != 0 {
        frame.picture(field.x - 20, field.y + 5, 20, sign);
    } else {
        frame.picture(field.x - 20, field.y + 5, 20, prompt.sign);
    }
    let start = visible_name(prompt, field.w);
    let shown = &prompt.bytes()[start..];
    // The system draws a caret after the text; one inside it is ours.
    if prompt.selected {
        frame.field(field, look::FOCUS | look::CHOSEN, shown);
    } else if prompt.caret == prompt.len {
        frame.field(field, look::FOCUS, shown);
    } else {
        frame.field(field, 0, shown);
        frame.round(Rect::new(field.x, field.y, field.w, field.h), 7, ACCENT);
        frame.round(Rect::new(field.x + 2, field.y + 2, field.w - 4, field.h - 4), 5, FIELD);
        frame.label(Rect::new(field.x + 10, field.y, field.w - 16, field.h), TEXT, Align::Left, INK, shown);
        let caret = field.x + 10 + text_width(&prompt.name[start..prompt.caret], FONT);
        frame.fill(Rect::new(caret, field.y + 7, 1, field.h - 14), ACCENT);
    }
}

pub(super) fn sign_of(entry: &DirectoryEntry) -> u32 {
    match Kind::of(entry) {
        Kind::Directory => SIGN_FOLDER,
        Kind::RichText => SIGN_RICH,
        Kind::Bitmap | Kind::Photo => SIGN_IMAGE,
        Kind::Program => SIGN_PACK,
        Kind::Text | Kind::File => SIGN_TEXT,
    }
}

fn draw_entry(frame: &mut Frame, row: Rect, entry: &DirectoryEntry,
              info: Option<fs::DirectoryInfo>, home: bool, chosen: bool) {
    frame.row(row, if chosen { look::CHOSEN } else { 0 });
    frame.picture(row.x + 10, row.y + 5, 20, sign_of(entry));
    let mut room = row.w - 50;
    if let Some(info) = info && !entry.is_directory() && info.known() {
        let mut size = [0; 20];
        let text = size_text(info.size, &mut size);
        room -= text_width(text, SMALL) + 8;
        frame.label(Rect::new(row.x, row.y, row.w - 12, row.h), SMALL, Align::Right, MUTED, text);
    }
    frame.label(Rect::new(row.x + 40, row.y, room, row.h), if chosen { STRONG } else { TEXT },
                Align::Left, INK, if home { t!("Home") } else { entry.name() });
}

fn entry_at(page: &DirectoryPage, base: u32, index: u32) -> Option<&DirectoryEntry> {
    page.entries().get(index.checked_sub(base)? as usize)
}

fn size_text(bytes: u32, out: &mut [u8; 20]) -> &[u8] {
    if bytes >= 1024 * 1024 { number_text(bytes / (1024 * 1024), b" MB", out) }
    else if bytes >= 1024 { number_text(bytes / 1024, b" KB", out) }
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
    let writable = explorer.writable();
    let back = explorer.can_go_back();
    let Explorer { frame, path, usb, prompt, loaded, page, base, first, selected, status,
                   status_len, error, media, width, height, query, .. } = explorer;
    frame.clear();
    frame.fill(layout.side, SIDE);
    frame.fill(Rect::new(layout.side.w, 0, *width - layout.side.w, *height), PAPER);

    let bytes = &path.bytes[..path.len];
    let home = fs::home().to_bytes();
    let in_home = bytes == home || (bytes.starts_with(home) && bytes.get(home.len()) == Some(&b'/'));
    if *media & fs::MEDIA_GEMFS != 0 {
        place(frame, layout.home, SIGN_HOME, t!("Home"), usb.is_none() && in_home);
        place(frame, layout.system, SIGN_SYSTEM, t!("System"), usb.is_none() && !in_home);
    }
    if *media & fs::MEDIA_USB != 0 {
        place(frame, layout.usb, SIGN_USB, t!("USB stick"), usb.is_some());
    }
    if *media & fs::MEDIA_CD != 0 {
        place(frame, layout.cd(*media), SIGN_CD, t!("CD"), false);
    }

    if back { frame.tool(layout.back, 0, SIGN_BACK); }
    if let Some(query) = query {
        if query.len == 0 {
            frame.label(layout.title, TITLE, Align::Left, MUTED, t!("Search"));
        } else {
            frame.label(layout.title, TITLE, Align::Left, INK, query.bytes());
        }
        let x = layout.title.x + if query.len == 0 { -3 } else { text_width(query.bytes(), TITLE) + 1 };
        frame.fill(Rect::new(x, 12, 1, 18), ACCENT);
    } else {
        let name = if let Some(usb) = usb {
            if usb.depth == 0 { t!("USB stick") } else { usb.levels[usb.depth].label() }
        } else if bytes == home { t!("Home") } else if path.len == 1 { t!("System") } else { path.name() };
        frame.label(layout.title, TITLE, Align::Left, INK, name);
    }
    frame.tool(layout.find, if query.is_some() { look::CHOSEN } else { 0 }, SIGN_SEARCH);
    frame.tool(layout.new_folder, if writable { 0 } else { look::OFF }, SIGN_PLUS);

    if *loaded {
        for index in *first..(*first + layout.rows).min(total) {
            if let Some(entry) = entry_at(page, *base, index) {
                let home_row = path.len == 1 && usb.is_none() && entry.is_directory() && entry.name() == &home[1..];
                draw_entry(frame, layout.row(index - *first), entry, page.info((index - *base) as usize),
                           home_row, *selected == Some(index));
            }
        }
        if total == 0 && prompt.is_none() {
            let middle = Rect::new(layout.content.x, layout.content.y, layout.content.w, layout.content.h - BAR);
            frame.label(middle, TEXT, Align::Middle, MUTED,
                        if query.is_some() { t!("Nothing like that here") } else { t!("Nothing here yet") });
        }
    }
    if layout.last_top > 0 && layout.rows > 0 {
        frame.round(layout.thumb(*first, total), 3, TRACK);
    }
    if let Some(prompt) = prompt {
        let row = match prompt.action {
            NameAction::Rename(_) => selected.map_or(0, |index| index.saturating_sub(*first)),
            _ => total - (*first).min(total),
        };
        name_field(frame, layout.field(row), prompt);
    }
    if *status_len > 0 {
        let text = &status[..*status_len];
        let note = layout.note;
        let width = (text_width(text, TEXT) + 32).min(note.w);
        let note = Rect::new(note.x + (note.w - width) / 2, note.y, width, note.h);
        frame.round(Rect::new(note.x, note.y, note.w, note.h), 9, RING);
        frame.round(Rect::new(note.x + 1, note.y + 1, note.w - 2, note.h - 2), 8, SIDE);
        frame.label(Rect::new(note.x + 12, note.y, note.w - 24, note.h), TEXT, Align::Middle,
                    if *error { ERROR } else { INK }, text);
    }
    window.present(frame)
}
