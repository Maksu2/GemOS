//! Packages for Version Manager (include/gemos/package_abi.h).

use super::{Error, Result, syscall_result};
use core::ffi::c_char;

pub const LIST_MAX: usize = 32;
pub const DENIED: i32 = -7;
pub const NO_DISK: i32 = -10;
pub const IO: i32 = -11;
pub const FORMAT: i32 = -12;
pub const SYSTEM: u8 = 1;
pub const APP: u8 = 2;
const FILE_BYTES: usize = 13;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct PackageInfo {
    name: [u8; 16],
    title: [u8; 32],
    version: [u8; 24],
    file: [u8; FILE_BYTES],
    pub kind: u8,
    pub valid: u8,
    /// Where it was found: `Source::Floppy` or `Source::Cd` as a number.
    pub source: u8,
    pub size: u32,
}

fn text(field: &[u8]) -> &[u8] {
    let end = field.iter().position(|&byte| byte == 0).unwrap_or(field.len());
    &field[..end]
}

impl PackageInfo {
    pub const EMPTY: Self = Self {
        name: [0; 16], title: [0; 32], version: [0; 24], file: [0; FILE_BYTES],
        kind: 0, valid: 0, source: 0, size: 0,
    };

    pub fn name(&self) -> &[u8] { text(&self.name) }
    pub fn title(&self) -> &[u8] { text(&self.title) }
    pub fn version(&self) -> &[u8] { text(&self.version) }
    /// The file on the floppy or CD ("RUSTDEMO.GPK"); empty for an
    /// installed one.
    pub fn file(&self) -> &[u8] { text(&self.file) }
}

#[derive(Clone, Copy, PartialEq)]
pub enum Source {
    /// GemOS itself first, then the installed apps.
    Installed = 0,
    /// The *.GPK files on the floppy in drive A (reads the disk).
    Floppy = 1,
    /// The *.GPK files on the CD in the CD drive (reads the disc).
    Cd = 2,
    /// The *.GPK files on the USB stick (FAT).
    Usb = 3,
}

unsafe extern "C" {
    fn gemos_rust_package_list(source: u32, out: *mut PackageInfo, max: u32) -> i32;
    fn gemos_rust_package_install(file: *const c_char, source: u32) -> i32;
}

/// Fill `out`; returns how many entries it holds.
pub fn list(source: Source, out: &mut [PackageInfo; LIST_MAX]) -> Result<usize> {
    // The kernel writes at most LIST_MAX entries into the array.
    let count = syscall_result(unsafe {
        gemos_rust_package_list(source as u32, out.as_mut_ptr(), LIST_MAX as u32)
    })?;
    Ok((count as usize).min(LIST_MAX))
}

/// Install the package `file` from the floppy or the CD.
pub fn install(source: Source, file: &[u8]) -> Result<()> {
    if file.is_empty() || file.len() >= FILE_BYTES {
        return Err(Error(-1));
    }
    let mut name = [0u8; FILE_BYTES];
    name[..file.len()].copy_from_slice(file);
    syscall_result(unsafe { gemos_rust_package_install(name.as_ptr().cast(), source as u32) }).map(|_| ())
}
