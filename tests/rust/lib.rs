// A small no_std library for tests/rust/run.sh: Rust goes through isadiff as
// bitcode (rustc --emit=llvm-bc), one file per target.
#![no_std]

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    loop {}
}

#[no_mangle]
pub extern "C" fn shift_fold(a: u32, b: u32) -> u32 {
    a ^ (b >> 3)
}

#[no_mangle]
pub extern "C" fn checksum(data: *const u8, len: usize) -> u32 {
    let bytes = unsafe { core::slice::from_raw_parts(data, len) };
    let mut sum: u32 = 0;
    for &b in bytes {
        sum = sum.rotate_left(5) ^ u32::from(b);
    }
    sum
}
