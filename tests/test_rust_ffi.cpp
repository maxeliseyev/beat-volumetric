#include "beat_leveler_ffi.h"

#include <catch2/catch_test_macros.hpp>

// Built only with BEAT_LEVELER_RUST=ON: the C++ side links the cargo-built
// library and calls through the cbindgen header.
TEST_CASE("The Rust library speaks the ABI of the header it was built with", "[rust]")
{
    CHECK(beat_leveler_ffi_abi_version() == BEAT_LEVELER_FFI_ABI_VERSION);
}
