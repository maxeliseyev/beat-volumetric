//! C ABI of the Beat Volumetric streaming core (docs/decisions/0002-rust-core.md).
//!
//! The plugin, the C++ tests and `tools/` reach Rust only through the functions
//! here. The C header `include/beat_leveler_ffi.h` is generated from this file
//! by cbindgen (`make rust-header`) and checked by ctest.

/// Version of this C ABI. Bump it on any incompatible change to the functions
/// or types below; C++ compares it with the value in the header it was built with.
pub const BEAT_LEVELER_FFI_ABI_VERSION: u32 = 1;

/// The ABI version compiled into the library.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_ffi_abi_version() -> u32 {
    BEAT_LEVELER_FFI_ABI_VERSION
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reports_the_abi_version_of_its_header() {
        assert_eq!(beat_leveler_ffi_abi_version(), BEAT_LEVELER_FFI_ABI_VERSION);
    }
}
