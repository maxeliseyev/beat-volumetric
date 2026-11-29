#pragma once

// The telemetry implementations a templated test runs against: the C++ classes
// always, and their Rust ports through the C ABI when BEAT_LEVELER_RUST is on.

#include "HitScope.h"
#include "HitTelemetry.h"
#include "LevelTap.h"

#if BEAT_LEVELER_RUST
#include "RustTelemetry.h"
#define BEAT_LEVELER_LEVEL_TAPS LevelTap, beat::leveler::rust::LevelTap
#define BEAT_LEVELER_HIT_TELEMETRIES HitTelemetry, beat::leveler::rust::HitTelemetry
#define BEAT_LEVELER_HIT_SCOPES HitScope, beat::leveler::rust::HitScope
#else
#define BEAT_LEVELER_LEVEL_TAPS LevelTap
#define BEAT_LEVELER_HIT_TELEMETRIES HitTelemetry
#define BEAT_LEVELER_HIT_SCOPES HitScope
#endif
