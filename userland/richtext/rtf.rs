//! Bounded, seven-bit RTF subset. Unicode scalars are stored as signed UTF-16
//! control words followed by one ASCII fallback character per code unit.
#[cfg(test)]
extern crate alloc;
use alloc::{string::String, vec::Vec};
use core::fmt::Write;

pub const MAX_CHARS: usize = 16_384;
pub const MAX_FILE: usize = 1_048_576;
pub const NAMES: [&str; 8] = [
    "Gem Sans", "Gem Serif", "Gem Mono", "Gem Display",
    "Gem Book", "Gem Type", "Gem Classic", "Gem Office",
];
const FAMILIES: [&str; 8] = [
    "fswiss", "froman", "fmodern", "fswiss", "froman", "fmodern", "froman", "fswiss",
];

pub const BOLD: u8 = 1;
pub const ITALIC: u8 = 2;
pub const UNDERLINE: u8 = 4;
pub const STRIKE: u8 = 8;
const FLAGS: [(&str, u8); 4] = [
    ("b", BOLD), ("i", ITALIC), ("ul", UNDERLINE), ("strike", STRIKE),
];

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Style {
    pub face: u8,
    pub size: u8,
    pub flags: u8,
}

impl Default for Style {
    fn default() -> Self { Self { face: 0, size: 16, flags: 0 } }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Cell {
    pub ch: char,
    pub style: Style,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error { Malformed, Unsupported, TooLarge }

impl Error {
    pub fn message(self) -> &'static str {
        match self {
            Self::Malformed => "Invalid RTF. The document is unchanged.",
            Self::Unsupported => "Unsupported RTF. Rich Text opens its own subset.",
            Self::TooLarge => "RTF is too large. Limit 16,384 characters / 1 MiB.",
        }
    }
}

const HEADER: &str = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1";
const FONT_TABLE: &[u8] = b"{\\fonttbl";

fn font_table(out: &mut String) {
    out.push_str("{\\fonttbl");
    for (id, name) in NAMES.iter().enumerate() {
        let _ = write!(out, "{{\\f{id}\\{} {name};}}", FAMILIES[id]);
    }
    out.push('}');
}

pub fn encode(cells: &[Cell]) -> String {
    let mut out = String::with_capacity(cells.len() * 3 + 256);
    out.push_str(HEADER);
    font_table(&mut out);
    out.push_str("\\pard ");
    let mut current: Option<Style> = None;
    for cell in cells {
        let style = cell.style;
        if current != Some(style) {
            if current.is_none_or(|old| old.face != style.face) {
                let _ = write!(out, "\\f{} ", style.face);
            }
            if current.is_none_or(|old| old.size != style.size) {
                let _ = write!(out, "\\fs{} ", u32::from(style.size) * 2);
            }
            for (name, bit) in FLAGS {
                let on = style.flags & bit != 0;
                if current.is_none_or(|old| (old.flags & bit != 0) != on) {
                    let _ = write!(out, "\\{name}{} ", u8::from(on));
                }
            }
            current = Some(style);
        }
        match cell.ch {
            '\n' => out.push_str("\\par\n"),
            '\t' => out.push_str("\\tab "),
            '\\' | '{' | '}' => { out.push('\\'); out.push(cell.ch); }
            ch if ch.is_ascii() => out.push(ch),
            ch => {
                for unit in ch.encode_utf16(&mut [0; 2]) {
                    let _ = write!(out, "\\u{}?", *unit as i16);
                }
            }
        }
    }
    out.push('}');
    out
}

struct Reader<'a> {
    bytes: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    fn peek(&self) -> Option<u8> { self.bytes.get(self.pos).copied() }

    fn byte(&mut self) -> Result<u8, Error> {
        let byte = self.peek().ok_or(Error::Malformed)?;
        self.pos += 1;
        Ok(byte)
    }

    fn expect(&mut self, bytes: &[u8]) -> Result<(), Error> {
        if !self.bytes[self.pos..].starts_with(bytes) { return Err(Error::Unsupported); }
        self.pos += bytes.len();
        Ok(())
    }

    fn control(&mut self) -> Result<(&'a [u8], Option<i32>), Error> {
        let start = self.pos;
        while self.peek().is_some_and(|byte| byte.is_ascii_alphabetic()) {
            self.pos += 1;
            if self.pos - start > 16 { return Err(Error::Unsupported); }
        }
        if start == self.pos { return Err(Error::Malformed); }
        let word = &self.bytes[start..self.pos];
        let negative = self.peek() == Some(b'-');
        if negative { self.pos += 1; }
        let mut number = None;
        while let Some(d @ b'0'..=b'9') = self.peek() {
            let value = number.unwrap_or(0) * 10 + i32::from(d - b'0');
            if value > 65_535 { return Err(Error::Unsupported); }
            self.pos += 1;
            number = Some(value);
        }
        if negative && number.is_none() { return Err(Error::Malformed); }
        if self.peek() == Some(b' ') { self.pos += 1; }
        Ok((word, number.map(|n| if negative { -n } else { n })))
    }

    fn fonts(&mut self) -> Result<[Option<u8>; 8], Error> {
        self.expect(FONT_TABLE)?;
        let mut table = [None; 8];
        while self.peek() == Some(b'{') {
            self.expect(b"{\\")?;
            let (b"f", Some(id @ 0..=7)) = self.control()? else {
                return Err(Error::Unsupported);
            };
            self.expect(b"\\")?;
            let (family, None) = self.control()? else { return Err(Error::Unsupported); };
            if !matches!(family, b"fswiss" | b"froman" | b"fmodern" | b"fnil") {
                return Err(Error::Unsupported);
            }
            let start = self.pos;
            while !matches!(self.peek(), None | Some(b';' | b'{' | b'}' | b'\\')) {
                self.pos += 1;
                if self.pos - start > 32 { return Err(Error::Unsupported); }
            }
            let face = NAMES.iter().position(|name| name.as_bytes() == &self.bytes[start..self.pos])
                .ok_or(Error::Unsupported)? as u8;
            if table[id as usize].replace(face).is_some() { return Err(Error::Malformed); }
            self.expect(b";}")?;
        }
        self.expect(b"}")?;
        if table[0].is_none() { return Err(Error::Malformed); }
        Ok(table)
    }

    fn unicode_unit(&mut self, value: Option<i32>) -> Result<u16, Error> {
        if self.byte()? != b'?' { return Err(Error::Unsupported); }
        let unit = value.and_then(|value| i16::try_from(value).ok()).ok_or(Error::Malformed)?;
        Ok(unit as u16)
    }

    fn unicode(&mut self, value: Option<i32>) -> Result<char, Error> {
        let hi = self.unicode_unit(value)?;
        let value = if (0xd800..=0xdbff).contains(&hi) {
            self.expect(b"\\")?;
            let (b"u", value) = self.control()? else { return Err(Error::Malformed); };
            let lo = self.unicode_unit(value)?;
            if !(0xdc00..=0xdfff).contains(&lo) { return Err(Error::Malformed); }
            0x10000 + ((u32::from(hi) - 0xd800) << 10) + u32::from(lo) - 0xdc00
        } else {
            u32::from(hi)
        };
        let ch = char::from_u32(value).ok_or(Error::Malformed)?;
        if ch.is_control() { return Err(Error::Unsupported); }
        Ok(ch)
    }
}

pub fn decode(bytes: &[u8]) -> Result<Vec<Cell>, Error> {
    if bytes.len() > MAX_FILE { return Err(Error::TooLarge); }
    let mut reader = Reader { bytes, pos: 0 };
    reader.expect(HEADER.as_bytes())?;
    let table = reader.fonts()?;
    let default = Style { face: table[0].ok_or(Error::Malformed)?, ..Style::default() };
    let mut style = default;
    let mut cells = Vec::new();
    let mut groups = [default; 12];
    let mut depth = 0;
    loop {
        let ch = match reader.byte()? {
            b'}' if depth == 0 => break,
            b'}' => { depth -= 1; style = groups[depth]; continue; }
            b'{' => {
                let save = groups.get_mut(depth).ok_or(Error::TooLarge)?;
                *save = style;
                depth += 1;
                continue;
            }
            b'\r' | b'\n' => continue,
            b'\\' => match reader.peek() {
                Some(b'\\' | b'{' | b'}') => char::from(reader.byte()?),
                _ => {
                    let (word, value) = reader.control()?;
                    match (word, value) {
                        (b"pard", None) => continue,
                        (b"plain", None) => { style = default; continue; }
                        (b"par", None) => '\n',
                        (b"tab", None) => '\t',
                        (b"u", value) => reader.unicode(value)?,
                        (b"f", Some(id @ 0..=7)) => {
                            style.face = table[id as usize].ok_or(Error::Unsupported)?;
                            continue;
                        }
                        (b"fs", Some(n @ 10..=200)) if n % 2 == 0 => {
                            style.size = (n / 2) as u8;
                            continue;
                        }
                        (b"ulnone", None) => { style.flags &= !UNDERLINE; continue; }
                        (word, value) => {
                            let bit = FLAGS.iter().find(|(name, _)| name.as_bytes() == word)
                                .ok_or(Error::Unsupported)?.1;
                            match value {
                                None | Some(1) => style.flags |= bit,
                                Some(0) => style.flags &= !bit,
                                _ => return Err(Error::Unsupported),
                            }
                            continue;
                        }
                    }
                }
            },
            byte @ b' '..=b'~' => char::from(byte),
            _ => return Err(Error::Unsupported),
        };
        if cells.len() == MAX_CHARS { return Err(Error::TooLarge); }
        cells.push(Cell { ch, style });
    }
    if reader.bytes[reader.pos..].iter().any(|byte| !byte.is_ascii_whitespace()) {
        return Err(Error::Malformed);
    }
    Ok(cells)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_all_fonts_styles_sizes_and_unicode() {
        let text = "Zażółć gęślą jaźń, ĄĆĘŁŃÓŚŹŻ {} \\ 🐈\n\t";
        let cells: Vec<_> = (0..8).flat_map(|face| {
            text.chars().enumerate().map(move |(i, ch)| Cell {
                ch,
                style: Style { face, size: if i % 2 == 0 { 5 } else { 100 }, flags: i as u8 % 16 },
            })
        }).collect();
        let rtf = encode(&cells);
        assert!(rtf.is_ascii() && rtf.contains("\\u380?"));
        assert_eq!(decode(rtf.as_bytes()), Ok(cells));
    }

    #[test]
    fn malformed_and_unsupported_are_bounded() {
        let empty = encode(&[]);
        let prefix = &empty[..empty.len() - 1];
        for body in ["\\bin10 Evil", "\\fs201 A", "\\fs7 A", "\\f8 A",
                     "\\u-10179? A", "\\u-8704?", "\\u281x", "{",
                     "\\fs123456789", "é", "}x"] {
            let mut rtf = String::from(prefix);
            rtf.push_str(body);
            rtf.push('}');
            assert!(decode(rtf.as_bytes()).is_err(), "{body}");
        }
        assert_eq!(decode(&alloc::vec![b' '; MAX_FILE + 1]), Err(Error::TooLarge));
        let mut rtf = String::from(prefix);
        for _ in 0..=MAX_CHARS { rtf.push('a'); }
        rtf.push('}');
        assert_eq!(decode(rtf.as_bytes()), Err(Error::TooLarge));
    }
}
