#include "beat_leveler_ffi.h"
#include "dsp/Event.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>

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

// The event contract (rust/beat-event) has the layout of beat::leveler::OnsetEvent.
static_assert(sizeof(BeatOnsetEvent) == sizeof(beat::leveler::OnsetEvent));
static_assert(alignof(BeatOnsetEvent) == alignof(beat::leveler::OnsetEvent));
static_assert(offsetof(BeatOnsetEvent, epoch) == offsetof(beat::leveler::OnsetEvent, epoch));
static_assert(offsetof(BeatOnsetEvent, id) == offsetof(beat::leveler::OnsetEvent, id));
static_assert(offsetof(BeatOnsetEvent, onsetSample) == offsetof(beat::leveler::OnsetEvent, onsetSample));
static_assert(offsetof(BeatOnsetEvent, decisionReadySample)
              == offsetof(beat::leveler::OnsetEvent, decisionReadySample));
static_assert(offsetof(BeatOnsetEvent, confidence) == offsetof(beat::leveler::OnsetEvent, confidence));
static_assert(offsetof(BeatOnsetEvent, provenance) == offsetof(beat::leveler::OnsetEvent, provenance));
static_assert(sizeof(BeatEventProvenance) == sizeof(beat::leveler::EventProvenance));
static_assert(BEAT_EVENT_PROVENANCE_DETECTOR == static_cast<int>(beat::leveler::EventProvenance::detector));
static_assert(BEAT_EVENT_PROVENANCE_TEMPLATE_MATCH
              == static_cast<int>(beat::leveler::EventProvenance::templateMatch));
static_assert(BEAT_EVENT_PROVENANCE_MODEL == static_cast<int>(beat::leveler::EventProvenance::model));
static_assert(BEAT_EVENT_PROVENANCE_USER == static_cast<int>(beat::leveler::EventProvenance::user));

TEST_CASE("Rust delay line refuses what it cannot hold", "[rust]")
{
    auto* line = beat_leveler_delay_line_new();
    REQUIRE(line != nullptr);
    CHECK(beat_leveler_delay_line_prepare(line, 1, BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES + 1)
          == BEAT_LEVELER_STATUS_UNSUPPORTED);
    CHECK(beat_leveler_delay_line_prepare(line, 3, 16) == BEAT_LEVELER_STATUS_INVALID_ARGUMENT);
    CHECK(beat_leveler_delay_line_channel_count(line) == 0);
    CHECK(beat_leveler_delay_line_prepare(line, 2, BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES) == BEAT_LEVELER_STATUS_OK);
    CHECK(beat_leveler_delay_line_set_delay(line, BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES) == BEAT_LEVELER_STATUS_OK);
    beat_leveler_delay_line_free(line);
}
