//! Streaming core of Beat Volumetric (docs/decisions/0002-rust-core.md).
//!
//! `no_std` without `alloc`: nothing here can allocate, take a `std` lock or do
//! I/O, so all of it may run on the audio thread. Capacities are constants; the
//! C ABI in `beat-leveler-ffi` owns the memory.
//!
//! So far this holds the audio-thread side of the editor telemetry, ported from
//! `src/plugin/` with the same behaviour: [`SnapshotBuffer`], [`LevelTap`],
//! [`HitTelemetry`] and the scope writer [`ScopeWriter`].

#![no_std]

#[cfg(test)]
extern crate std;

mod hit_telemetry;
mod level_tap;
mod math;
mod scope;
mod snapshot;
mod zeroed;

pub use hit_telemetry::{HIT_TELEMETRY_SLOTS, HitSample, HitTelemetry};
pub use level_tap::{LEVEL_TAP_CHANNELS, LevelReading, LevelTap};
pub use scope::{
    GainColumn, MAX_SCOPE_LATENCY, SCOPE_BARS, SCOPE_COLUMNS, ScopeClock, ScopeColumn, ScopeError,
    ScopeFrame, ScopeLanes, ScopeWriter,
};
pub use snapshot::{SnapshotBuffer, SnapshotPublisher, SnapshotReader};
pub use zeroed::{Zeroable, zeroed_in};
