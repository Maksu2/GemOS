//! The installer (include/gemos/setup_abi.h): only GemOS started from the
//! install floppy or CD may install and restart.

use super::{Result, syscall_result};

pub const LIST_MAX: usize = 4;
pub const MIN_SECTORS: u32 = 32768;
pub const EMPTY: u32 = 0;
pub const GEMOS: u32 = 1;
pub const GEMFS: u32 = 2;
pub const OTHER: u32 = 3;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Disk {
    pub index: u32,
    pub sectors: u32,
    pub contents: u32,
    model: [u8; 44],
}

impl Disk {
    pub const EMPTY: Self = Self { index: 0, sectors: 0, contents: 0, model: [0; 44] };

    pub fn model(&self) -> &[u8] {
        let end = self.model.iter().position(|&byte| byte == 0).unwrap_or(self.model.len());
        let mut model = &self.model[..end];
        while let [rest @ .., b' '] = model {
            model = rest;
        }
        model
    }

    pub fn megabytes(&self) -> u32 {
        self.sectors / 2048
    }
}

unsafe extern "C" {
    fn gemos_rust_disk_list(out: *mut Disk, max: u32) -> i32;
    fn gemos_rust_install(index: u32) -> i32;
    fn gemos_rust_restart() -> i32;
}

/// The ATA disks; returns how many of `out` hold one.
pub fn disks(out: &mut [Disk; LIST_MAX]) -> Result<usize> {
    // The kernel writes at most LIST_MAX entries.
    let count = syscall_result(unsafe { gemos_rust_disk_list(out.as_mut_ptr(), LIST_MAX as u32) })?;
    Ok((count as usize).min(LIST_MAX))
}

/// Where the installed system came from (GEMOS_INSTALLED_*).
#[derive(Clone, Copy, PartialEq)]
pub enum Installed {
    /// The install floppy in drive A.
    Floppy,
    /// The install CD, which is still in its drive.
    Cd,
    /// The install CD, and its drive has opened.
    CdEjected,
}

/// Erase that disk and install GemOS from the install floppy or CD.
pub fn install(index: u32) -> Result<Installed> {
    Ok(match syscall_result(unsafe { gemos_rust_install(index) })? {
        1 => Installed::Cd,
        2 => Installed::CdEjected,
        _ => Installed::Floppy,
    })
}

/// Restart the machine. Returns only when it is refused.
pub fn restart() -> Result<()> {
    syscall_result(unsafe { gemos_rust_restart() }).map(|_| ())
}
