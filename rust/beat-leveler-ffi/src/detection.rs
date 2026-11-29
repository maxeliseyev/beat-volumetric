//! C ABI of detection and measurement: the streaming detector, the hit level
//! meter, the channel combination and the flux formula. Each object belongs to
//! one thread at a time: no two calls on the same handle may overlap.

use core::slice;

use beat_event::OnsetEvent;
use beat_leveler_core::{
    DetectionSource, DetectorConfig, DetectorError, HitLevelMeter, HitMeasurement, MeterConfig,
    MeterError, StreamingDetector, combine_channels, zeroed_in,
};

use crate::{
    BEAT_LEVELER_STATUS_INVALID_ARGUMENT, BEAT_LEVELER_STATUS_OK, BEAT_LEVELER_STATUS_UNSUPPORTED,
};

/// Detection source: power sum of both channels.
pub const BEAT_LEVELER_SOURCE_STEREO: u32 = 0;
/// Detection source: (L+R)/2.
pub const BEAT_LEVELER_SOURCE_MID: u32 = 1;
/// Detection source: the louder channel at each sample.
pub const BEAT_LEVELER_SOURCE_PEAK: u32 = 2;
/// Detection source: the left channel.
pub const BEAT_LEVELER_SOURCE_LEFT: u32 = 3;
/// Detection source: the right channel.
pub const BEAT_LEVELER_SOURCE_RIGHT: u32 = 4;

const _: () = {
    assert!(BEAT_LEVELER_SOURCE_STEREO == DetectionSource::Stereo as u32);
    assert!(BEAT_LEVELER_SOURCE_MID == DetectionSource::Mid as u32);
    assert!(BEAT_LEVELER_SOURCE_PEAK == DetectionSource::Peak as u32);
    assert!(BEAT_LEVELER_SOURCE_LEFT == DetectionSource::Left as u32);
    assert!(BEAT_LEVELER_SOURCE_RIGHT == DetectionSource::Right as u32);
};

/// One or two read-only channels of `samples` samples; `None` if a pointer is
/// null or there are not one or two channels.
///
/// # Safety
///
/// `channels` is null or holds `count` pointers, each null or to `samples`
/// samples that nothing writes during the call.
unsafe fn channels<'a>(
    channels: *const *const f32,
    count: usize,
    samples: usize,
) -> Option<([&'a [f32]; 2], usize)> {
    if channels.is_null() || !(1..=2).contains(&count) {
        return None;
    }
    let mut result: [&'a [f32]; 2] = [&[], &[]];
    for (index, channel) in result.iter_mut().enumerate().take(count) {
        // SAFETY: by the caller, `channels` holds `count` pointers.
        let data = unsafe { *channels.add(index) };
        if data.is_null() {
            return None;
        }
        // SAFETY: by the caller, `data` points to `samples` samples.
        *channel = unsafe { slice::from_raw_parts(data, samples) };
    }
    Some((result, count))
}

/// `capacity` items at `data` as a mutable slice; empty for null.
///
/// # Safety
///
/// `data` is null or points to `capacity` initialised items that nothing else
/// touches during the call.
pub(crate) unsafe fn output<'a, T>(data: *mut T, capacity: usize) -> &'a mut [T] {
    if data.is_null() {
        &mut []
    } else {
        // SAFETY: by the caller.
        unsafe { slice::from_raw_parts_mut(data, capacity) }
    }
}

// ---------------------------------------------------------------------------
// Detector.

/// The default detector configuration (the one the plugin uses at 48 kHz).
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_detector_default_config() -> DetectorConfig {
    DetectorConfig::default()
}

/// A new detector, not prepared: it finds nothing until `beat_leveler_detector_prepare`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_detector_new() -> *mut StreamingDetector {
    // About 200 KB: built in place on the heap, never on the stack.
    let mut slot = Box::<StreamingDetector>::new_uninit();
    zeroed_in(&mut slot).initialize();
    // SAFETY: `zeroed_in` and `initialize` made every byte a valid detector.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees a detector; null does nothing.
///
/// # Safety
///
/// `detector` is null or from `beat_leveler_detector_new`, not freed yet, and
/// not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_free(detector: *mut StreamingDetector) {
    if !detector.is_null() {
        // SAFETY: by the caller.
        drop(unsafe { Box::from_raw(detector) });
    }
}

/// Prepares for `config` and resets to epoch 0. What C++ rejects gives
/// `BEAT_LEVELER_STATUS_INVALID_ARGUMENT`; a valid configuration beyond the
/// fixed storage (an FFT above 4096, more than 16 reference or 128 history
/// frames) gives `BEAT_LEVELER_STATUS_UNSUPPORTED`. Either way the detector
/// keeps its previous state.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now;
/// `config` is null or points to a configuration.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_prepare(
    detector: *mut StreamingDetector,
    config: *const DetectorConfig,
) -> i32 {
    // SAFETY: by the caller.
    let (Some(detector), Some(config)) = (unsafe { detector.as_mut() }, unsafe { config.as_ref() })
    else {
        return BEAT_LEVELER_STATUS_INVALID_ARGUMENT;
    };
    match detector.prepare(config) {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(DetectorError::Invalid) => BEAT_LEVELER_STATUS_INVALID_ARGUMENT,
        Err(DetectorError::Unsupported) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

/// Forgets everything heard; later events belong to `epoch` and start at id 1.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_reset(detector: *mut StreamingDetector, epoch: u64) {
    // SAFETY: by the caller.
    if let Some(detector) = unsafe { detector.as_mut() } {
        detector.reset(epoch);
    }
}

/// Hears one block of one or two channels and writes up to `capacity` events;
/// returns how many. Events beyond `capacity` are dropped and counted.
/// `source` is one of `BEAT_LEVELER_SOURCE_*` (anything else counts as stereo).
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
/// `input` is null or holds `channel_count` pointers, each to `sample_count`
/// samples. `events` is null or holds `capacity` initialised events.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_process(
    detector: *mut StreamingDetector,
    input: *const *const f32,
    channel_count: usize,
    sample_count: usize,
    events: *mut OnsetEvent,
    capacity: usize,
    source: u32,
) -> usize {
    // SAFETY: by the caller.
    let (Some(detector), Some((input, used))) = (unsafe { detector.as_mut() }, unsafe {
        channels(input, channel_count, sample_count)
    }) else {
        return 0;
    };
    // SAFETY: by the caller.
    let events = unsafe { output(events, capacity) };
    detector.process(&input[..used], events, DetectionSource::from_raw(source))
}

/// The analysis window in samples; 0 before prepare and for a null detector.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_window_samples(
    detector: *mut StreamingDetector,
) -> usize {
    // SAFETY: by the caller.
    unsafe { detector.as_ref() }.map_or(0, StreamingDetector::window_samples)
}

/// The hop between frames in samples; 0 before prepare and for a null detector.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_hop_samples(
    detector: *mut StreamingDetector,
) -> usize {
    // SAFETY: by the caller.
    unsafe { detector.as_ref() }.map_or(0, StreamingDetector::hop_samples)
}

/// Events dropped since the last reset for want of room.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_dropped_events(
    detector: *mut StreamingDetector,
) -> u64 {
    // SAFETY: by the caller.
    unsafe { detector.as_ref() }.map_or(0, StreamingDetector::dropped_events)
}

/// Spectral flux of the most recent frame, 0 before the first and for a null detector.
///
/// # Safety
///
/// `detector` is null or a live detector that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_detector_last_flux(detector: *mut StreamingDetector) -> f32 {
    // SAFETY: by the caller.
    unsafe { detector.as_ref() }.map_or(0.0, StreamingDetector::last_flux)
}

// ---------------------------------------------------------------------------
// Hit level meter.

/// The default meter configuration.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_meter_default_config() -> MeterConfig {
    MeterConfig::default()
}

/// A new meter, not prepared: it measures nothing until `beat_leveler_meter_prepare`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_meter_new() -> *mut HitLevelMeter {
    // 128 KB: built in place on the heap, never on the stack.
    let mut slot = Box::<HitLevelMeter>::new_uninit();
    zeroed_in(&mut slot).initialize();
    // SAFETY: `zeroed_in` and `initialize` made every byte a valid meter.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees a meter; null does nothing.
///
/// # Safety
///
/// `meter` is null or from `beat_leveler_meter_new`, not freed yet, and not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_free(meter: *mut HitLevelMeter) {
    if !meter.is_null() {
        // SAFETY: by the caller.
        drop(unsafe { Box::from_raw(meter) });
    }
}

/// Prepares for `config` and resets. What C++ rejects gives
/// `BEAT_LEVELER_STATUS_INVALID_ARGUMENT`; a history above 16 384 samples or
/// more than 64 pending events gives `BEAT_LEVELER_STATUS_UNSUPPORTED`.
/// Either way the meter keeps its previous state.
///
/// # Safety
///
/// `meter` is null or a live meter that no other call uses now; `config` is
/// null or points to a configuration.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_prepare(
    meter: *mut HitLevelMeter,
    config: *const MeterConfig,
) -> i32 {
    // SAFETY: by the caller.
    let (Some(meter), Some(config)) = (unsafe { meter.as_mut() }, unsafe { config.as_ref() })
    else {
        return BEAT_LEVELER_STATUS_INVALID_ARGUMENT;
    };
    match meter.prepare(config) {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(MeterError::Invalid) => BEAT_LEVELER_STATUS_INVALID_ARGUMENT,
        Err(MeterError::Unsupported) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

/// Clears the history and the waiting events.
///
/// # Safety
///
/// `meter` is null or a live meter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_reset(meter: *mut HitLevelMeter) {
    // SAFETY: by the caller.
    if let Some(meter) = unsafe { meter.as_mut() } {
        meter.reset();
    }
}

/// Keeps one block, then measures every waiting and new event whose window is
/// complete; writes up to `capacity` measurements and returns how many.
/// `weighted` is null when the analysis signal is the input itself.
///
/// # Safety
///
/// `meter` is null or a live meter that no other call uses now. `input` and
/// `weighted` are null or hold `channel_count` pointers, each to
/// `sample_count` samples. `new_events` is null or holds `event_count` events
/// with a valid provenance. `measurements` is null or holds `capacity`
/// initialised measurements.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_process(
    meter: *mut HitLevelMeter,
    input: *const *const f32,
    weighted: *const *const f32,
    channel_count: usize,
    sample_count: usize,
    new_events: *const OnsetEvent,
    event_count: usize,
    measurements: *mut HitMeasurement,
    capacity: usize,
    source: u32,
) -> usize {
    // SAFETY: by the caller.
    let (Some(meter), Some((input, used))) = (unsafe { meter.as_mut() }, unsafe {
        channels(input, channel_count, sample_count)
    }) else {
        return 0;
    };
    // SAFETY: by the caller.
    let weighted = unsafe { channels(weighted, channel_count, sample_count) };
    let new_events: &[OnsetEvent] = if new_events.is_null() {
        &[]
    } else {
        // SAFETY: by the caller.
        unsafe { slice::from_raw_parts(new_events, event_count) }
    };
    // SAFETY: by the caller.
    let measurements = unsafe { output(measurements, capacity) };
    meter.process(
        &input[..used],
        weighted.as_ref().map(|(weighted, used)| &weighted[..*used]),
        new_events,
        measurements,
        DetectionSource::from_raw(source),
    )
}

/// The measurement window in samples; 0 before prepare and for a null meter.
///
/// # Safety
///
/// `meter` is null or a live meter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_window_samples(meter: *mut HitLevelMeter) -> usize {
    // SAFETY: by the caller.
    unsafe { meter.as_ref() }.map_or(0, HitLevelMeter::window_samples)
}

/// Events dropped since the last reset for want of room.
///
/// # Safety
///
/// `meter` is null or a live meter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_meter_dropped_events(meter: *mut HitLevelMeter) -> u64 {
    // SAFETY: by the caller.
    unsafe { meter.as_ref() }.map_or(0, HitLevelMeter::dropped_events)
}

// ---------------------------------------------------------------------------
// Pure functions.

/// The amplitude of one sample frame under `source` (`BEAT_LEVELER_SOURCE_*`).
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_combine_channels(
    source: u32,
    channel_count: usize,
    first: f64,
    second: f64,
) -> f64 {
    combine_channels(
        DetectionSource::from_raw(source),
        channel_count,
        first,
        second,
    )
}

/// The flux of one bin (contract, `beat-event`): how much
/// `log1p(1000·magnitude)` rose above `log1p(1000·reference)`, or 0.
#[unsafe(no_mangle)]
pub extern "C" fn beat_event_flux_increase(magnitude: f32, reference: f32) -> f32 {
    beat_event::flux_increase(magnitude, reference)
}
