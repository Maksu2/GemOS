//! Memory for Rust programs: the `alloc` crate (Box, Vec, String) on GemOS's
//! own malloc (userland/common/malloc.c), which grows and shrinks the
//! program's heap through SYS_memory (include/gemos/memory_abi.h).

use core::alloc::{GlobalAlloc, Layout};
use core::ptr;

/// Blocks from malloc are aligned to this; larger alignments use
/// aligned_alloc.
const MALLOC_ALIGN: usize = 16;
const QUERY: u32 = u32::MAX;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct Info {
    /// The heap's first byte.
    pub base: u32,
    /// Bytes in the heap now (whole pages).
    pub size: u32,
    /// The most the heap can grow to.
    pub limit: u32,
    /// RAM programs can still get, in KB.
    pub free_kb: u32,
    /// RAM for programs, in KB.
    pub total_kb: u32,
}

unsafe extern "C" {
    fn malloc(size: usize) -> *mut u8;
    fn free(pointer: *mut u8);
    fn realloc(pointer: *mut u8, size: usize) -> *mut u8;
    fn aligned_alloc(alignment: usize, size: usize) -> *mut u8;
    fn malloc_used() -> usize;
    fn gemos_rust_memory(size: u32, info: *mut Info) -> i32;
}

/// The heap and the RAM left, as GemOS sees them now.
pub fn info() -> Info {
    let mut info = Info::default();
    unsafe {
        gemos_rust_memory(QUERY, &mut info);
    }
    info
}

/// Bytes the program holds in allocations now (with their headers).
pub fn used() -> usize {
    unsafe { malloc_used() }
}

pub struct Allocator;

unsafe impl GlobalAlloc for Allocator {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        unsafe {
            if layout.align() <= MALLOC_ALIGN {
                malloc(layout.size())
            } else {
                aligned_alloc(layout.align(), layout.size())
            }
        }
    }

    unsafe fn dealloc(&self, pointer: *mut u8, _layout: Layout) {
        unsafe { free(pointer) }
    }

    unsafe fn realloc(&self, pointer: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        unsafe {
            if layout.align() <= MALLOC_ALIGN {
                return realloc(pointer, new_size);
            }
            let new_layout = Layout::from_size_align_unchecked(new_size, layout.align());
            let moved = self.alloc(new_layout);
            if !moved.is_null() {
                ptr::copy_nonoverlapping(pointer, moved, layout.size().min(new_size));
                self.dealloc(pointer, layout);
            }
            moved
        }
    }
}

#[global_allocator]
static ALLOCATOR: Allocator = Allocator;
