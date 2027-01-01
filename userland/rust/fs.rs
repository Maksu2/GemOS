use super::{Result, syscall_result};
use core::ffi::{CStr, c_char, c_void};

pub const NAME_BYTES: usize = 56;
pub const PATH_BYTES: usize = 128;
pub const PAGE_ENTRIES: usize = 48;
pub const NAME_IN_USE: i32 = -8;
pub const NO_DISK: i32 = -9;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct DirectoryEntry {
    pub inode: u32,
    kind: u32,
    name: [u8; NAME_BYTES],
}

impl DirectoryEntry {
    const EMPTY: Self = Self { inode: 0, kind: 0, name: [0; NAME_BYTES] };

    pub fn name(&self) -> &[u8] {
        let end = self.name.iter().position(|&byte| byte == 0).unwrap_or(NAME_BYTES);
        &self.name[..end]
    }

    pub fn is_directory(&self) -> bool {
        self.kind == 2
    }
}

pub const MEDIA_GEMFS: u32 = 1;
pub const MEDIA_USB: u32 = 2;
pub const MEDIA_CD: u32 = 4;
pub const OPEN_PAINT: u32 = 1;
pub const OPEN_WALLPAPER: u32 = 2;
pub const OPEN_VERSIONS: u32 = 3;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct DirectoryInfo {
    pub size: u32,
    flags: u32,
}

impl DirectoryInfo {
    const EMPTY: Self = Self { size: 0, flags: 0 };

    pub fn known(&self) -> bool { self.flags & 0x8000_0000 == 0 }
    pub fn system(&self) -> bool { self.flags & 1 != 0 }
}

#[repr(C)]
pub struct DirectoryPage {
    pub total: u32,
    pub generation: u32,
    count: u32,
    entries: [DirectoryEntry; PAGE_ENTRIES],
    info: [DirectoryInfo; PAGE_ENTRIES],
}

impl DirectoryPage {
    pub const fn new() -> Self {
        Self { total: 0, generation: 0, count: 0, entries: [DirectoryEntry::EMPTY; PAGE_ENTRIES],
               info: [DirectoryInfo::EMPTY; PAGE_ENTRIES] }
    }

    /// Start a page put together by the program, as for a search.
    pub fn clear(&mut self) { self.count = 0; self.total = 0; }

    pub fn add(&mut self, entry: DirectoryEntry, info: DirectoryInfo) -> bool {
        let at = self.count as usize;
        if at == PAGE_ENTRIES { return false; }
        self.entries[at] = entry;
        self.info[at] = info;
        self.count += 1;
        self.total = self.count;
        true
    }

    pub fn info(&self, index: usize) -> Option<DirectoryInfo> {
        self.entries().get(index).map(|_| self.info[index])
    }

    pub fn entries(&self) -> &[DirectoryEntry] {
        &self.entries[..(self.count as usize).min(PAGE_ENTRIES)]
    }
}

unsafe extern "C" {
    fn gemos_rust_directory_read(path: *const c_char, first: u32, page: *mut DirectoryPage) -> i32;
    fn gemos_rust_directory_create(path: *const c_char) -> i32;
    fn gemos_rust_entry_rename(path: *const c_char, name: *const c_char) -> i32;
    fn gemos_rust_open_path(path: *const c_char) -> i32;
    fn gemos_rust_entry_delete(path: *const c_char) -> i32;
    fn gemos_rust_entry_copy(source: *const c_char, target: *const c_char) -> i32;
    fn gemos_rust_fs_generation() -> u32;
    fn gemos_rust_open_as(path: *const c_char, action: u32) -> i32;
    fn gemos_rust_files_media() -> u32;
    fn gemos_rust_home() -> *const c_char;
}

pub fn home() -> &'static CStr {
    // The ABI returns the address of the permanent, terminated GemOS home path.
    unsafe { CStr::from_ptr(gemos_rust_home()) }
}

pub fn read_directory(path: &CStr, first: u32, page: &mut DirectoryPage) -> Result<()> {
    syscall_result(unsafe { gemos_rust_directory_read(path.as_ptr(), first, page) }).map(|_| ())
}

pub fn create_directory(path: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_directory_create(path.as_ptr()) }).map(|_| ())
}

pub fn rename(path: &CStr, name: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_entry_rename(path.as_ptr(), name.as_ptr()) }).map(|_| ())
}

/// Delete a file, or a directory with everything in it.
pub fn delete(path: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_entry_delete(path.as_ptr()) }).map(|_| ())
}

/// Copy a file, or a directory with everything in it, to `target`, which
/// must not exist (`NAME_IN_USE`). A failed copy leaves nothing behind.
pub fn copy(source: &CStr, target: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_entry_copy(source.as_ptr(), target.as_ptr()) })
        .map(|_| ())
}

pub fn open(path: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_open_path(path.as_ptr()) }).map(|_| ())
}

pub fn open_as(path: &CStr, action: u32) -> Result<()> {
    syscall_result(unsafe { gemos_rust_open_as(path.as_ptr(), action) }).map(|_| ())
}

pub fn media() -> u32 {
    unsafe { gemos_rust_files_media() }
}

pub fn generation() -> u32 {
    unsafe { gemos_rust_fs_generation() }
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct UsbRef {
    pub media: u32,
    pub directory: u32,
    pub entry: u32,
}

unsafe extern "C" {
    fn gemos_rust_usb_directory(reference: &UsbRef, first: u32, page: &mut DirectoryPage,
                                directory: &mut u32) -> i32;
    fn gemos_rust_usb_copy(reference: &UsbRef, target: *const c_char) -> i32;
}

pub fn usb_directory(reference: UsbRef, first: u32, page: &mut DirectoryPage) -> Result<u32> {
    let mut directory = 0;
    syscall_result(unsafe { gemos_rust_usb_directory(&reference, first, page, &mut directory) })?;
    Ok(directory)
}

pub fn usb_copy(reference: UsbRef, target: &CStr) -> Result<()> {
    syscall_result(unsafe { gemos_rust_usb_copy(&reference, target.as_ptr()) }).map(|_| ())
}

pub const COPY_CANCELLED: i32 = -14;

unsafe extern "C" {
    fn gemos_rust_copy_start(source: *const c_void, target: *const c_char, usb: u32) -> i32;
    fn gemos_rust_copy_poll() -> i32;
    fn gemos_rust_copy_cancel() -> i32;
}

/// Start the caller's single background copy. The kernel takes a snapshot
/// of the source path/reference and destination before returning.
pub fn copy_start(source: &CStr, usb: Option<UsbRef>, target: &CStr) -> Result<()> {
    let result = match usb {
        Some(reference) => unsafe {
            gemos_rust_copy_start((&raw const reference).cast(), target.as_ptr(), 1)
        },
        None => unsafe { gemos_rust_copy_start(source.as_ptr().cast(), target.as_ptr(), 0) },
    };
    syscall_result(result).map(|_| ())
}

pub fn copy_pending() -> Result<bool> {
    syscall_result(unsafe { gemos_rust_copy_poll() }).map(|result| result != 0)
}

pub fn copy_cancel() -> Result<()> {
    syscall_result(unsafe { gemos_rust_copy_cancel() }).map(|_| ())
}
