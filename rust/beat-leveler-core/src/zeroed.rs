//! Building large values in place.
//!
//! `ScopeWriter` is about a megabyte. `Box::new(ScopeWriter::new())` would
//! build it on the stack first, and a host may create the plugin on a thread
//! with a 512 KB stack. Instead the caller zero-fills uninitialised memory and
//! the type sets its few non-zero fields with a plain `initialize`.

use core::mem::MaybeUninit;

/// A type for which all-zero bytes are a valid value.
///
/// # Safety
///
/// Every field, recursively, must accept all-zero bytes: integers, floats,
/// `bool`, atomics, `UnsafeCell` of such a type, arrays of them, and
/// `#[repr(u32)]` enums with a variant equal to 0. No references, `NonNull`,
/// `NonZero*` or enums without a zero variant.
pub unsafe trait Zeroable {}

/// Zero-fills `slot` and returns it as a valid `T`.
pub fn zeroed_in<T: Zeroable>(slot: &mut MaybeUninit<T>) -> &mut T {
    // SAFETY: `T: Zeroable`, so the zero-filled bytes are a valid `T`.
    unsafe {
        slot.as_mut_ptr().write_bytes(0, 1);
        slot.assume_init_mut()
    }
}

macro_rules! zeroable_primitives {
    ($($type:ty),*) => {
        // SAFETY: zero is a valid value of every integer and float type and of `bool`.
        $(unsafe impl Zeroable for $type {})*
    };
}

zeroable_primitives!(
    u8, u16, u32, u64, usize, i8, i16, i32, i64, isize, f32, f64, bool
);
