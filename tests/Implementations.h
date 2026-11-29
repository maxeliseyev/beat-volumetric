#pragma once

// The implementations a templated test runs against: the C++ classes always,
// and their Rust ports through the C ABI when BEAT_LEVELER_RUST is on
// (docs/decisions/0002-rust-core.md).

#include "HitScope.h"
#include "HitTelemetry.h"
#include "LevelTap.h"
#include "dsp/AnalysisFilter.h"
#include "dsp/DelayLine.h"
#include "dsp/GainStage.h"
#include "dsp/LengthMacro.h"

#if BEAT_LEVELER_RUST
#include "RustTelemetry.h"
#include "rust/RustDsp.h"
#define BEAT_LEVELER_LEVEL_TAPS LevelTap, beat::leveler::rust::LevelTap
#define BEAT_LEVELER_HIT_TELEMETRIES HitTelemetry, beat::leveler::rust::HitTelemetry
#define BEAT_LEVELER_HIT_SCOPES HitScope, beat::leveler::rust::HitScope
#define BEAT_LEVELER_GAIN_STAGES beat::leveler::GainStage, beat::leveler::rust::GainStage
#define BEAT_LEVELER_ANALYSIS_FILTERS beat::leveler::AnalysisFilter, beat::leveler::rust::AnalysisFilter
#define BEAT_LEVELER_DELAY_LINES beat::leveler::DelayLine, beat::leveler::rust::DelayLine
#define BEAT_LEVELER_LENGTH_MACROS beat::leveler::LengthMacro, beat::leveler::rust::LengthMacro
#else
#define BEAT_LEVELER_LEVEL_TAPS LevelTap
#define BEAT_LEVELER_HIT_TELEMETRIES HitTelemetry
#define BEAT_LEVELER_HIT_SCOPES HitScope
#define BEAT_LEVELER_GAIN_STAGES beat::leveler::GainStage
#define BEAT_LEVELER_ANALYSIS_FILTERS beat::leveler::AnalysisFilter
#define BEAT_LEVELER_DELAY_LINES beat::leveler::DelayLine
#define BEAT_LEVELER_LENGTH_MACROS beat::leveler::LengthMacro
#endif
