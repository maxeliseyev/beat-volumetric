#include "beat_leveler_ffi.h"

#include <catch2/catch_test_macros.hpp>

// Built only with BEAT_LEVELER_RUST=ON: the C++ side links the cargo-built
// library and calls through the cbindgen header. The behaviour of the Rust
// telemetry is checked by the templated telemetry tests
// (TelemetryImplementations.h); here only what the C++ classes do not have.
TEST_CASE("The Rust library speaks the ABI of the header it was built with", "[rust]")
{
    CHECK(beat_leveler_ffi_abi_version() == BEAT_LEVELER_FFI_ABI_VERSION);
}

TEST_CASE("Rust refuses a scope latency it cannot hold and accepts null handles", "[rust]")
{
    auto* scope = beat_leveler_scope_new();
    REQUIRE(scope != nullptr);
    CHECK(beat_leveler_scope_prepare(scope, 48000.0, BEAT_LEVELER_SCOPE_MAX_LATENCY + 1)
          == BEAT_LEVELER_STATUS_UNSUPPORTED);
    CHECK(beat_leveler_scope_prepare(scope, 192000.0, BEAT_LEVELER_SCOPE_MAX_LATENCY) == BEAT_LEVELER_STATUS_OK);
    beat_leveler_scope_free(scope);

    CHECK(beat_leveler_scope_prepare(nullptr, 48000.0, 0) == BEAT_LEVELER_STATUS_INVALID_ARGUMENT);
    CHECK_FALSE(beat_leveler_level_tap_take(nullptr).fresh);
    beat_leveler_scope_free(nullptr);
    beat_leveler_level_tap_free(nullptr);
    beat_leveler_hit_telemetry_free(nullptr);
}
