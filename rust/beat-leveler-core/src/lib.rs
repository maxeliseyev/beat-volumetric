//! Streaming core of Beat Volumetric (docs/decisions/0002-rust-core.md).
//!
//! `no_std` without `alloc`: nothing here can allocate, take a `std` lock or do
//! I/O, so all of it may run on the audio thread. Capacities are constants; the
//! C ABI in `beat-leveler-ffi` owns the memory.
//!
//! Ported so far, with the same behaviour as C++:
//! - the audio-thread side of the editor telemetry from `src/plugin/`:
//!   [`SnapshotBuffer`], [`LevelTap`], [`HitTelemetry`], the scope writer [`ScopeWriter`];
//! - the leaf blocks of `src/dsp/`: [`GainStage`], [`AnalysisFilter`],
//!   [`DelayLine`] and [`length_macro`];
//! - detection and measurement: [`StreamingDetector`], [`HitLevelMeter`] and
//!   [`DetectionSource`]. The flux formula itself is in `beat-event`;
//! - the whole leveler: [`StreamingAnalyzer`] and [`StreamingLeveler`].

#![no_std]

#[cfg(test)]
extern crate std;

mod analysis_filter;
mod analyzer;
mod delay_line;
mod detection_source;
mod detector;
mod gain_stage;
mod hit_telemetry;
pub mod length_macro;
mod level_tap;
mod leveler;
mod math;
mod meter;
mod scope;
mod snapshot;
mod zeroed;

pub use analysis_filter::{ANALYSIS_FILTER_DEFAULT_HZ, ANALYSIS_FILTER_MAXIMUM_HZ, AnalysisFilter};
pub use analyzer::{ANALYZER_CHANNELS, ANALYZER_CHUNK, AnalyzerError, StreamingAnalyzer};
pub use delay_line::{DELAY_LINE_CHANNELS, DelayLine, DelayLineError, MAX_DELAY_SAMPLES};
pub use detection_source::{DetectionSource, combine_channels};
pub use detector::{
    DETECTOR_MAX_FFT, DETECTOR_MAX_HISTORY_FRAMES, DETECTOR_MAX_REFERENCE_FRAMES, DetectorConfig,
    DetectorError, StreamingDetector,
};
pub use gain_stage::{DEFAULT_RAMP_MS, GainStage};
pub use hit_telemetry::{HIT_TELEMETRY_SLOTS, HitSample, HitTelemetry};
pub use level_tap::{LEVEL_TAP_CHANNELS, LevelReading, LevelTap};
pub use leveler::{
    GainDecision, LEVELER_CHANNELS, LEVELER_DECISIONS, LEVELER_SCHEDULES, LEVELER_TARGET_HISTORY,
    LevelerError, LevelerParameters, LevelingMode, ReleaseCurve, StreamingLeveler,
    leveler_latency_samples,
};
pub use meter::{
    HitLevelMeter, HitMeasurement, METER_MAX_HISTORY, METER_MAX_PENDING, MeterConfig, MeterError,
};
pub use scope::{
    GainColumn, MAX_SCOPE_LATENCY, SCOPE_BARS, SCOPE_COLUMNS, ScopeClock, ScopeColumn, ScopeError,
    ScopeFrame, ScopeLanes, ScopeWriter,
};
pub use snapshot::{SnapshotBuffer, SnapshotPublisher, SnapshotReader};
pub use zeroed::{Zeroable, zeroed_in};
