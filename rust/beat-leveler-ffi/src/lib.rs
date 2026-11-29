//! C ABI of the Beat Volumetric streaming core (docs/decisions/0002-rust-core.md).
//!
//! The plugin, the C++ tests and `tools/` reach Rust only through the functions
//! here. The C header `include/beat_leveler_ffi.h` is generated from this file
//! by cbindgen (`make rust-header`) and checked by ctest.
//!
//! The event contract (`OnsetEvent`, `EventProvenance`) comes from the
//! `beat-event` crate; the detector writes it and the meter reads it, and C++
//! checks its own `OnsetEvent` has the same layout.
//!
//! Memory is allocated only by the `*_new` functions and freed only by the
//! `*_free` functions; nothing else allocates, locks or waits, so everything
//! else may run on the audio thread. Handles are opaque and never null after a
//! successful `*_new`; every function accepts a null handle and does nothing.

use core::cell::UnsafeCell;
use core::slice;

mod detection;
mod dsp;
mod leveler;
pub use beat_event::{EventProvenance, OnsetEvent};
pub use detection::*;
pub use dsp::*;
pub use leveler::*;

use beat_leveler_core::{
    HitSample, HitTelemetry, LevelReading, LevelTap, MAX_SCOPE_LATENCY, ScopeClock, ScopeFrame,
    ScopeLanes, ScopeWriter, SnapshotBuffer, Zeroable, zeroed_in,
};

/// Version of this C ABI. Bump it on any incompatible change to the functions
/// or types below; C++ compares it with the value in the header it was built with.
pub const BEAT_LEVELER_FFI_ABI_VERSION: u32 = 5;

/// The call did what was asked.
pub const BEAT_LEVELER_STATUS_OK: i32 = 0;
/// The handle or an argument was null.
pub const BEAT_LEVELER_STATUS_INVALID_ARGUMENT: i32 = 1;
/// The value is outside what this build supports, for example a scope latency
/// above `BEAT_LEVELER_SCOPE_MAX_LATENCY`.
pub const BEAT_LEVELER_STATUS_UNSUPPORTED: i32 = 2;

/// Channels a level tap measures.
pub const BEAT_LEVELER_LEVEL_TAP_CHANNELS: usize = 2;
/// Hit decisions a hit telemetry keeps.
pub const BEAT_LEVELER_HIT_TELEMETRY_SLOTS: usize = 16;
/// Columns across a scope frame.
pub const BEAT_LEVELER_SCOPE_COLUMNS: usize = 512;
/// Bars across a scope frame when the host plays.
pub const BEAT_LEVELER_SCOPE_BARS: i32 = 2;
/// The longest latency `beat_leveler_scope_prepare` accepts, in samples.
pub const BEAT_LEVELER_SCOPE_MAX_LATENCY: usize = 65536;

/// Scope lanes for `beat_leveler_scope_note_wet`: one line of (L+R)/2.
pub const BEAT_LEVELER_SCOPE_LANES_MIX: u32 = 0;
/// Scope lanes: one line of the left channel.
pub const BEAT_LEVELER_SCOPE_LANES_LEFT: u32 = 1;
/// Scope lanes: one line of the right channel.
pub const BEAT_LEVELER_SCOPE_LANES_RIGHT: u32 = 2;
/// Scope lanes: left over right.
pub const BEAT_LEVELER_SCOPE_LANES_STEREO: u32 = 3;

// The header spells the constants out; keep them equal to the core's.
const _: () = {
    assert!(BEAT_LEVELER_LEVEL_TAP_CHANNELS == beat_leveler_core::LEVEL_TAP_CHANNELS);
    assert!(BEAT_LEVELER_HIT_TELEMETRY_SLOTS == beat_leveler_core::HIT_TELEMETRY_SLOTS);
    assert!(BEAT_LEVELER_SCOPE_COLUMNS == beat_leveler_core::SCOPE_COLUMNS);
    assert!(BEAT_LEVELER_SCOPE_BARS == beat_leveler_core::SCOPE_BARS);
    assert!(BEAT_LEVELER_SCOPE_MAX_LATENCY == MAX_SCOPE_LATENCY);
    assert!(BEAT_LEVELER_SCOPE_LANES_MIX == ScopeLanes::Mix as u32);
    assert!(BEAT_LEVELER_SCOPE_LANES_LEFT == ScopeLanes::Left as u32);
    assert!(BEAT_LEVELER_SCOPE_LANES_RIGHT == ScopeLanes::Right as u32);
    assert!(BEAT_LEVELER_SCOPE_LANES_STEREO == ScopeLanes::Stereo as u32);
};

/// The ABI version compiled into the library.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_ffi_abi_version() -> u32 {
    BEAT_LEVELER_FFI_ABI_VERSION
}

/// Turns a handle into a shared reference; `None` for null.
///
/// # Safety
///
/// `handle` is null or came from the matching `*_new` and was not freed.
unsafe fn shared<'a, T>(handle: *mut T) -> Option<&'a T> {
    // SAFETY: by the caller, a non-null handle points to a live `T`. Only
    // shared references are made, because two threads may hold the handle.
    unsafe { handle.as_ref() }
}

/// `count` samples at `data`, or `None` for null.
///
/// # Safety
///
/// `data` is null or points to `count` readable samples that stay unchanged
/// during the call.
unsafe fn samples<'a>(data: *const f32, count: usize) -> Option<&'a [f32]> {
    if data.is_null() {
        None
    } else {
        // SAFETY: by the caller.
        Some(unsafe { slice::from_raw_parts(data, count) })
    }
}

// ---------------------------------------------------------------------------
// Level tap: peak and RMS for the meters. Any thread may call any function.

/// A new level tap. Free it with `beat_leveler_level_tap_free`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_level_tap_new() -> *mut LevelTap {
    Box::into_raw(Box::new(LevelTap::new()))
}

/// Frees a level tap; null does nothing.
///
/// # Safety
///
/// `tap` is null or from `beat_leveler_level_tap_new`, not freed yet,
/// and no other call on it runs or follows.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_level_tap_free(tap: *mut LevelTap) {
    if !tap.is_null() {
        // SAFETY: by the caller, `tap` came from `Box::into_raw` and is unused.
        drop(unsafe { Box::from_raw(tap) });
    }
}

/// Forgets everything noted so far.
///
/// # Safety
///
/// `tap` is null or a live level tap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_level_tap_reset(tap: *mut LevelTap) {
    // SAFETY: by the caller.
    if let Some(tap) = unsafe { shared(tap) } {
        tap.reset();
    }
}

/// Notes one block of `channel_count` channels of `sample_count` samples.
/// Channels beyond `BEAT_LEVELER_LEVEL_TAP_CHANNELS` are ignored.
///
/// # Safety
///
/// `tap` is null or a live level tap. `channels` is null or holds
/// `channel_count` pointers, each to `sample_count` readable samples.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_level_tap_note(
    tap: *mut LevelTap,
    channels: *const *const f32,
    channel_count: usize,
    sample_count: usize,
) {
    // SAFETY: by the caller.
    let Some(tap) = (unsafe { shared(tap) }) else {
        return;
    };
    if channels.is_null() {
        return;
    }
    let mut blocks: [&[f32]; BEAT_LEVELER_LEVEL_TAP_CHANNELS] =
        [&[]; BEAT_LEVELER_LEVEL_TAP_CHANNELS];
    let used = channel_count.min(BEAT_LEVELER_LEVEL_TAP_CHANNELS);
    for (index, block) in blocks.iter_mut().enumerate().take(used) {
        // SAFETY: by the caller, `channels` holds at least `used` pointers,
        // each null or to `sample_count` samples.
        match unsafe { samples(*channels.add(index), sample_count) } {
            Some(data) => *block = data,
            None => return,
        }
    }
    tap.note(&blocks[..used]);
}

/// Everything noted since the last take; starts again from zero. A null tap
/// gives an empty reading.
///
/// # Safety
///
/// `tap` is null or a live level tap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_level_tap_take(tap: *mut LevelTap) -> LevelReading {
    // SAFETY: by the caller.
    unsafe { shared(tap) }.map_or_else(LevelReading::default, LevelTap::take)
}

// ---------------------------------------------------------------------------
// Hit telemetry: the last hit decisions for the editor. Any thread may call
// any function.

/// A new, empty hit telemetry. Free it with `beat_leveler_hit_telemetry_free`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_hit_telemetry_new() -> *mut HitTelemetry {
    Box::into_raw(Box::new(HitTelemetry::new()))
}

/// Frees a hit telemetry; null does nothing.
///
/// # Safety
///
/// `telemetry` is null or from `beat_leveler_hit_telemetry_new`, not
/// freed yet, and no other call on it runs or follows.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_hit_telemetry_free(telemetry: *mut HitTelemetry) {
    if !telemetry.is_null() {
        // SAFETY: by the caller, `telemetry` came from `Box::into_raw` and is unused.
        drop(unsafe { Box::from_raw(telemetry) });
    }
}

/// Empties every slot.
///
/// # Safety
///
/// `telemetry` is null or a live hit telemetry.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_hit_telemetry_clear(telemetry: *mut HitTelemetry) {
    // SAFETY: by the caller.
    if let Some(telemetry) = unsafe { shared(telemetry) } {
        telemetry.clear();
    }
}

/// Adds one decision, overwriting the oldest when all slots are full.
///
/// # Safety
///
/// `telemetry` is null or a live hit telemetry.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_hit_telemetry_push(
    telemetry: *mut HitTelemetry,
    onset_sample: i64,
    measured_db: f32,
    gain_db: f32,
    target_db: f32,
) {
    // SAFETY: by the caller.
    if let Some(telemetry) = unsafe { shared(telemetry) } {
        telemetry.push(onset_sample, measured_db, gain_db, target_db);
    }
}

/// Copies up to `capacity` filled slots, in slot order, into `destination`;
/// returns how many.
///
/// # Safety
///
/// `telemetry` is null or a live hit telemetry; `destination` is null
/// or has room for `capacity` samples.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_hit_telemetry_copy(
    telemetry: *mut HitTelemetry,
    destination: *mut HitSample,
    capacity: usize,
) -> usize {
    // SAFETY: by the caller.
    let Some(telemetry) = (unsafe { shared(telemetry) }) else {
        return 0;
    };
    if destination.is_null() {
        return 0;
    }
    // SAFETY: by the caller, `destination` has room for `capacity` samples.
    // `HitSample` is plain data, so writing over whatever is there is fine.
    let destination = unsafe { slice::from_raw_parts_mut(destination, capacity) };
    telemetry.copy(destination)
}

// ---------------------------------------------------------------------------
// Scope: two bars of input and output for the editor.
//
// Two sides, each on one thread at a time:
// - writer: prepare, reset, note_dry, note_wet (the audio thread, or the host
//   thread that prepares while audio is stopped);
// - reader: copy_frame (the editor).
// The two sides may run at the same time.

/// The scope behind a handle: the writer and the buffer between the sides.
pub struct BeatLevelerScope {
    /// Writer side only.
    writer: UnsafeCell<ScopeWriter>,
    frames: SnapshotBuffer<ScopeFrame>,
}

// SAFETY: an `UnsafeCell` of a zeroable writer and a zeroable snapshot buffer.
unsafe impl Zeroable for BeatLevelerScope {}

impl BeatLevelerScope {
    /// The writer, for writer-side functions.
    ///
    /// # Safety
    ///
    /// Only on the writer side, never from two calls at once.
    #[allow(clippy::mut_from_ref)] // The writer side is exclusive by the ABI contract.
    unsafe fn writer(&self) -> &mut ScopeWriter {
        // SAFETY: by the caller, no other reference to the writer exists now.
        unsafe { &mut *self.writer.get() }
    }

    /// Hands the writer's frame to the reader side.
    ///
    /// # Safety
    ///
    /// Only on the writer side, never from two calls at once.
    unsafe fn publish(&self) {
        // SAFETY: by the caller, this is the one writer; the reader side only
        // touches `frames` through `copy_latest`.
        unsafe { self.frames.publish(self.writer().frame()) }
    }
}

/// A new scope, not prepared: it paints nothing until
/// `beat_leveler_scope_prepare`. Free it with `beat_leveler_scope_free`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_scope_new() -> *mut BeatLevelerScope {
    // About a megabyte: built in place on the heap, never on the stack.
    let mut slot = Box::<BeatLevelerScope>::new_uninit();
    let scope = zeroed_in(&mut slot);
    scope.writer.get_mut().initialize();
    scope.frames.initialize();
    // SAFETY: `zeroed_in` made every byte a valid `BeatLevelerScope`.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees a scope; null does nothing.
///
/// # Safety
///
/// `scope` is null or from `beat_leveler_scope_new`, not freed yet,
/// and no other call on it runs or follows.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_free(scope: *mut BeatLevelerScope) {
    if !scope.is_null() {
        // SAFETY: by the caller, `scope` came from `Box::into_raw` and is unused.
        drop(unsafe { Box::from_raw(scope) });
    }
}

/// Starts again at `sample_rate` with input and output `latency_samples`
/// apart, and publishes an empty frame. A rate that is not positive counts as
/// 48 kHz. A latency above `BEAT_LEVELER_SCOPE_MAX_LATENCY` returns
/// `BEAT_LEVELER_STATUS_UNSUPPORTED` and leaves the scope unprepared.
///
/// # Safety
///
/// `scope` is null or a live scope; writer side.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_prepare(
    scope: *mut BeatLevelerScope,
    sample_rate: f64,
    latency_samples: usize,
) -> i32 {
    // SAFETY: by the caller.
    let Some(scope) = (unsafe { shared(scope) }) else {
        return BEAT_LEVELER_STATUS_INVALID_ARGUMENT;
    };
    // SAFETY: by the caller, this is the writer side.
    let prepared = unsafe { scope.writer() }.prepare(sample_rate, latency_samples);
    // SAFETY: as above.
    unsafe { scope.publish() };
    match prepared {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(_) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

/// Clears the picture and the kept input, and publishes the empty frame.
///
/// # Safety
///
/// `scope` is null or a live scope; writer side.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_reset(scope: *mut BeatLevelerScope) {
    // SAFETY: by the caller.
    if let Some(scope) = unsafe { shared(scope) } {
        // SAFETY: by the caller, this is the writer side.
        unsafe {
            scope.writer().reset();
            scope.publish();
        }
    }
}

/// Keeps the dry input of one block. `right` is null on a mono track.
///
/// # Safety
///
/// `scope` is null or a live scope; writer side. `left` is null or
/// points to `sample_count` samples, and so does `right`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_note_dry(
    scope: *mut BeatLevelerScope,
    left: *const f32,
    right: *const f32,
    sample_count: usize,
    input_sample_start: i64,
) {
    // SAFETY: by the caller.
    let (Some(scope), Some(left)) = (unsafe { shared(scope) }, unsafe {
        samples(left, sample_count)
    }) else {
        return;
    };
    // SAFETY: by the caller.
    let right = unsafe { samples(right, sample_count) };
    // SAFETY: by the caller, this is the writer side.
    unsafe { scope.writer() }.note_dry(left, right, input_sample_start);
}

/// Paints the output of one block and publishes the frame. `right` is null on
/// a mono track, `gains` is null when the applied gain is unknown, `clock` is
/// null outside a host transport, and `lanes` is one of
/// `BEAT_LEVELER_SCOPE_LANES_*` (anything else counts as mix).
///
/// # Safety
///
/// `scope` is null or a live scope; writer side. `left`, `right` and
/// `gains` are each null or point to `sample_count` samples; `clock` is null
/// or points to a clock.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_note_wet(
    scope: *mut BeatLevelerScope,
    left: *const f32,
    right: *const f32,
    sample_count: usize,
    output_sample_start: i64,
    clock: *const ScopeClock,
    gains: *const f32,
    lanes: u32,
) {
    // SAFETY: by the caller.
    let (Some(scope), Some(left)) = (unsafe { shared(scope) }, unsafe {
        samples(left, sample_count)
    }) else {
        return;
    };
    // SAFETY: by the caller.
    let (right, gains) = unsafe { (samples(right, sample_count), samples(gains, sample_count)) };
    // SAFETY: by the caller, `clock` is null or points to a clock.
    let clock = unsafe { clock.as_ref() }.copied().unwrap_or_default();
    // SAFETY: by the caller, this is the writer side.
    let publish = unsafe { scope.writer() }.note_wet(
        left,
        right,
        output_sample_start,
        &clock,
        gains,
        ScopeLanes::from_raw(lanes),
    );
    if publish {
        // SAFETY: as above.
        unsafe { scope.publish() };
    }
}

/// Copies the newest published frame into `destination`. False, with
/// `destination` untouched, until the first publish; afterwards it may be the
/// frame copied last time.
///
/// # Safety
///
/// `scope` is null or a live scope; reader side. `destination` is null
/// or points to room for one frame.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_scope_copy_frame(
    scope: *mut BeatLevelerScope,
    destination: *mut ScopeFrame,
) -> bool {
    // SAFETY: by the caller.
    let Some(scope) = (unsafe { shared(scope) }) else {
        return false;
    };
    if destination.is_null() {
        return false;
    }
    // SAFETY: by the caller, `destination` has room for one frame. The frame
    // is plain data that C++ initialised, so overwriting it is fine.
    let destination = unsafe { &mut *destination };
    // SAFETY: by the caller, this is the one reader.
    unsafe { scope.frames.copy_latest(destination) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::ptr;

    #[test]
    fn reports_the_abi_version_of_its_header() {
        assert_eq!(beat_leveler_ffi_abi_version(), BEAT_LEVELER_FFI_ABI_VERSION);
    }

    #[test]
    fn null_handles_do_nothing() {
        // SAFETY: null handles are allowed everywhere.
        unsafe {
            beat_leveler_level_tap_note(ptr::null_mut(), ptr::null(), 2, 64);
            assert!(!beat_leveler_level_tap_take(ptr::null_mut()).fresh);
            assert_eq!(
                beat_leveler_hit_telemetry_copy(ptr::null_mut(), ptr::null_mut(), 4),
                0
            );
            assert_eq!(
                beat_leveler_scope_prepare(ptr::null_mut(), 48000.0, 0),
                BEAT_LEVELER_STATUS_INVALID_ARGUMENT
            );
            assert!(!beat_leveler_scope_copy_frame(
                ptr::null_mut(),
                ptr::null_mut()
            ));
        }
    }

    #[test]
    fn a_new_scope_publishes_after_prepare() {
        let scope = beat_leveler_scope_new();
        let mut frame = Box::<ScopeFrame>::new_uninit();
        let frame = zeroed_in(&mut frame);
        // SAFETY: `scope` is live and used from this thread only.
        unsafe {
            assert!(!beat_leveler_scope_copy_frame(scope, frame));
            assert_eq!(
                beat_leveler_scope_prepare(scope, 48000.0, BEAT_LEVELER_SCOPE_MAX_LATENCY + 1),
                BEAT_LEVELER_STATUS_UNSUPPORTED
            );
            assert_eq!(
                beat_leveler_scope_prepare(scope, 48000.0, 2688),
                BEAT_LEVELER_STATUS_OK
            );
            assert!(beat_leveler_scope_copy_frame(scope, frame));
            assert_eq!(frame.write_column, -1);
            assert!(!frame.has_signal);
            beat_leveler_scope_free(scope);
        }
    }
}
