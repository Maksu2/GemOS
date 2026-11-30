#![no_std]

extern crate alloc;

use alloc::boxed::Box;
use alloc::string::String;
use alloc::vec::Vec;
use core::ffi::c_char;
use core::fmt::Write;
use gemos::{Console, Event, WAIT_FOREVER};

#[unsafe(no_mangle)]
pub extern "C" fn main(_argc: i32, _argv: *const *const c_char) -> i32 {
    match run() {
        Ok(()) => 0,
        Err(_) => {
            gemos::debug_write("[RUST] demo could not open its console or copy the example file\n");
            1
        }
    }
}

/// Box, Vec and String on the heap (SYS_memory): a 2 MB Vec grown one
/// element at a time, read back, then freed.
fn check_alloc() -> bool {
    let boxed = Box::new(0x1234_5678u32);
    let mut numbers: Vec<u32> = Vec::new();
    for i in 0..512 * 1024u32 {
        numbers.push(i.wrapping_mul(2_654_435_761));
    }
    let good = numbers
        .iter()
        .enumerate()
        .all(|(i, &value)| value == (i as u32).wrapping_mul(2_654_435_761));
    let mut text = String::new();
    let _ = write!(text, "{} numbers, {:#x}", numbers.len(), *boxed);
    drop(numbers);
    good && text == "524288 numbers, 0x12345678"
}

fn run() -> gemos::Result<()> {
    if check_alloc() {
        gemos::debug_write("[RUST] alloc: Box, a 2 MB Vec and String work\n");
    } else {
        gemos::debug_write("[RUST] alloc: wrong contents\n");
        return Err(gemos::Error(-1));
    }
    let console = Console::open(c"Rust on GemOS", 46, 9)?;
    let mut buffer = [0; 256];
    let example = gemos::read_file(c"/Rust example.txt", &mut buffer)?;
    gemos::write_file(c"/Rust copy.txt", example)?;
    console.write(example)?;
    console.write(b"\nSaved a copy as Rust copy.txt.\n\nEsc or X closes the app.\nP tests recovery from a Rust panic.")?;
    gemos::debug_write("[RUST] GemFS example copied\n");

    loop {
        match console.wait_event(WAIT_FOREVER)? {
            Some(Event::CloseRequested) => return Ok(()),
            Some(event) if event.is_escape() => return Ok(()),
            Some(Event::Key { character, .. })
                if character == u32::from(b'p') || character == u32::from(b'P') =>
            {
                panic!("demo panic requested");
            }
            _ => {}
        }
    }
}
