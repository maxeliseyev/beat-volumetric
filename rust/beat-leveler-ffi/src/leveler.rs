//! C ABI of the whole leveler: the streaming analyzer (filter, detector and
//! meter on the input timeline) and the streaming leveler (the analyzer, the
//! lookahead delay and the gain schedule). Each object belongs to one thread
//! at a time: no two calls on the same handle may overlap.

use beat_event::OnsetEvent;
use beat_leveler_core::{
    AnalyzerError, DetectionSource, GainDecision, HitMeasurement, LevelerError, LevelerParameters,
    LevelingMode, ReleaseCurve, StreamingAnalyzer, StreamingLeveler, zeroed_in,
};

use crate::detection::output as items;
use crate::dsp::{exclusive, free, in_place};
use crate::{
    BEAT_LEVELER_STATUS_INVALID_ARGUMENT, BEAT_LEVELER_STATUS_OK, BEAT_LEVELER_STATUS_UNSUPPORTED,
};

/// Release curve: a straight line back to unity.
pub const BEAT_LEVELER_RELEASE_CURVE_LINEAR: u32 = 0;
/// Release curve: a raised-cosine knee.
pub const BEAT_LEVELER_RELEASE_CURVE_CURVED: u32 = 1;
/// Leveling mode: hits move both ways.
pub const BEAT_LEVELER_MODE_BOTH: u32 = 0;
/// Leveling mode: only hits above the target are turned down.
pub const BEAT_LEVELER_MODE_CUT_LOUD: u32 = 1;
/// Leveling mode: only hits below the target are turned up.
pub const BEAT_LEVELER_MODE_LIFT_QUIET: u32 = 2;
/// Gain decisions one process call reports.
pub const BEAT_LEVELER_DECISIONS: usize = 32;

const _: () = {
    assert!(BEAT_LEVELER_RELEASE_CURVE_LINEAR == ReleaseCurve::Linear as u32);
    assert!(BEAT_LEVELER_RELEASE_CURVE_CURVED == ReleaseCurve::Curved as u32);
    assert!(BEAT_LEVELER_MODE_BOTH == LevelingMode::Both as u32);
    assert!(BEAT_LEVELER_MODE_CUT_LOUD == LevelingMode::CutLoud as u32);
    assert!(BEAT_LEVELER_MODE_LIFT_QUIET == LevelingMode::LiftQuiet as u32);
    assert!(BEAT_LEVELER_DECISIONS == beat_leveler_core::LEVELER_DECISIONS);
};

/// The leveler parameters of one block, with the fields and defaults of
/// `LevelerParameters` in C++. The choices are `BEAT_LEVELER_RELEASE_CURVE_*`,
/// `BEAT_LEVELER_MODE_*` and `BEAT_LEVELER_SOURCE_*`; an unknown value counts
/// as the first one.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct BeatLevelerParameters {
    pub strength: f32,
    pub automatic_target: bool,
    pub target_dbfs: f32,
    pub mix: f32,
    pub max_boost_db: f32,
    pub max_cut_db: f32,
    pub hold_ms: f32,
    pub release_ms: f32,
    pub release_curve: u32,
    pub mode: u32,
    pub source: u32,
    pub analysis_high_pass_hz: f32,
}

impl From<&BeatLevelerParameters> for LevelerParameters {
    fn from(parameters: &BeatLevelerParameters) -> Self {
        Self {
            strength: parameters.strength,
            automatic_target: parameters.automatic_target,
            target_dbfs: parameters.target_dbfs,
            mix: parameters.mix,
            max_boost_db: parameters.max_boost_db,
            max_cut_db: parameters.max_cut_db,
            hold_ms: parameters.hold_ms,
            release_ms: parameters.release_ms,
            release_curve: ReleaseCurve::from_raw(parameters.release_curve),
            mode: LevelingMode::from_raw(parameters.mode),
            source: DetectionSource::from_raw(parameters.source),
            analysis_high_pass_hz: parameters.analysis_high_pass_hz,
        }
    }
}

fn status(result: Result<(), LevelerError>) -> i32 {
    match result {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(LevelerError::Invalid) => BEAT_LEVELER_STATUS_INVALID_ARGUMENT,
        Err(LevelerError::Unsupported) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

// ---------------------------------------------------------------------------
// Analyzer.

/// A new analyzer, not prepared: it hears nothing until `beat_leveler_analyzer_prepare`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_analyzer_new() -> *mut StreamingAnalyzer {
    // About 330 KB: built in place on the heap, never on the stack.
    let mut slot = Box::<StreamingAnalyzer>::new_uninit();
    zeroed_in(&mut slot).initialize();
    // SAFETY: `zeroed_in` and `initialize` made every byte a valid analyzer.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees an analyzer; null does nothing.
///
/// # Safety
///
/// `analyzer` is null or from `beat_leveler_analyzer_new`, not freed yet, and
/// not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analyzer_free(analyzer: *mut StreamingAnalyzer) {
    // SAFETY: by the caller.
    unsafe { free(analyzer) }
}

/// Prepares for one or two channels at `sample_rate`. What C++ rejects gives
/// `BEAT_LEVELER_STATUS_INVALID_ARGUMENT`; on an error nothing changes.
///
/// # Safety
///
/// `analyzer` is null or a live analyzer that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analyzer_prepare(
    analyzer: *mut StreamingAnalyzer,
    sample_rate: f64,
    channel_count: usize,
) -> i32 {
    // SAFETY: by the caller.
    let Some(analyzer) = (unsafe { exclusive(analyzer) }) else {
        return BEAT_LEVELER_STATUS_INVALID_ARGUMENT;
    };
    match analyzer.prepare(sample_rate, channel_count) {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(AnalyzerError::Invalid) => BEAT_LEVELER_STATUS_INVALID_ARGUMENT,
        Err(AnalyzerError::Unsupported) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

/// Forgets everything heard; later events belong to `epoch` and start at id 1.
///
/// # Safety
///
/// `analyzer` is null or a live analyzer that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analyzer_reset(analyzer: *mut StreamingAnalyzer, epoch: u64) {
    // SAFETY: by the caller.
    if let Some(analyzer) = unsafe { exclusive(analyzer) } {
        analyzer.reset(epoch);
    }
}

/// Copies the prepared channels of `input` to `output` (they may be the same
/// buffers) and hears them: up to `event_capacity` events from the start of
/// `events`, up to `measurement_capacity` measurements; returns how many
/// measurements. `source` is one of `BEAT_LEVELER_SOURCE_*`.
///
/// # Safety
///
/// `analyzer` is null or a live analyzer that no other call uses now.
/// `input` and `output` are null or hold as many pointers as channels were
/// prepared, each to `sample_count` samples; an input channel is the same
/// buffer as its output channel or does not overlap it. `events` and
/// `measurements` are null or hold `*_capacity` initialised items.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn beat_leveler_analyzer_process(
    analyzer: *mut StreamingAnalyzer,
    input: *const *const f32,
    output: *const *mut f32,
    sample_count: usize,
    events: *mut OnsetEvent,
    event_capacity: usize,
    measurements: *mut HitMeasurement,
    measurement_capacity: usize,
    source: u32,
    analysis_high_pass_hz: f32,
) -> usize {
    // SAFETY: by the caller.
    let Some(analyzer) = (unsafe { exclusive(analyzer) }) else {
        return 0;
    };
    let channels = analyzer.channel_count();
    if input.is_null() || channels == 0 {
        return 0;
    }
    // SAFETY: by the caller.
    let Some((buffers, used)) = (unsafe { in_place(input, output, channels, sample_count) }) else {
        return 0;
    };
    // After the copy the output holds the input; the analyzer only reads it.
    let heard: [&[f32]; 2] = [&*buffers[0], &*buffers[1]];
    // SAFETY: by the caller.
    let (events, measurements) = unsafe {
        (
            items(events, event_capacity),
            items(measurements, measurement_capacity),
        )
    };
    analyzer.process(
        &heard[..used],
        events,
        measurements,
        DetectionSource::from_raw(source),
        analysis_high_pass_hz,
    )
}

// ---------------------------------------------------------------------------
// Leveler.

/// The default parameters (those of a new C++ `LevelerParameters`).
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_default_parameters() -> BeatLevelerParameters {
    let parameters = LevelerParameters::default();
    BeatLevelerParameters {
        strength: parameters.strength,
        automatic_target: parameters.automatic_target,
        target_dbfs: parameters.target_dbfs,
        mix: parameters.mix,
        max_boost_db: parameters.max_boost_db,
        max_cut_db: parameters.max_cut_db,
        hold_ms: parameters.hold_ms,
        release_ms: parameters.release_ms,
        release_curve: parameters.release_curve as u32,
        mode: parameters.mode as u32,
        source: parameters.source as u32,
        analysis_high_pass_hz: parameters.analysis_high_pass_hz,
    }
}

/// A new leveler, not prepared: it leaves audio as it is until prepared.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_streaming_leveler_new() -> *mut StreamingLeveler {
    // About 590 KB: built in place on the heap, never on the stack.
    let mut slot = Box::<StreamingLeveler>::new_uninit();
    zeroed_in(&mut slot).initialize();
    // SAFETY: `zeroed_in` and `initialize` made every byte a valid leveler.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees a leveler; null does nothing.
///
/// # Safety
///
/// `leveler` is null or from `beat_leveler_streaming_leveler_new`, not freed
/// yet, and not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_free(leveler: *mut StreamingLeveler) {
    // SAFETY: by the caller.
    unsafe { free(leveler) }
}

/// Prepares for one or two channels at 8-192 kHz and resets to epoch 0.
/// Anything else gives `BEAT_LEVELER_STATUS_INVALID_ARGUMENT` and changes nothing.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_prepare(
    leveler: *mut StreamingLeveler,
    sample_rate: f64,
    channel_count: usize,
) -> i32 {
    // SAFETY: by the caller.
    let Some(leveler) = (unsafe { exclusive(leveler) }) else {
        return BEAT_LEVELER_STATUS_INVALID_ARGUMENT;
    };
    status(leveler.prepare(sample_rate, channel_count))
}

/// Forgets every hit, the delayed audio and the automatic target; later
/// events belong to `epoch`.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_reset(
    leveler: *mut StreamingLeveler,
    epoch: u64,
) {
    // SAFETY: by the caller.
    if let Some(leveler) = unsafe { exclusive(leveler) } {
        leveler.reset(epoch);
    }
}

/// Levels one block of the prepared channels from `input` into `output`
/// (they may be the same buffers). Events found go to the start of `events`,
/// completed measurements to `measurements`; returns how many measurements.
/// `applied_gain`, when not null, receives the gain of the first
/// `gain_capacity` output samples. Nothing for a null `parameters`.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now. `input`
/// and `output` are null or hold as many pointers as channels were prepared,
/// each to `sample_count` samples; an input channel is the same buffer as its
/// output channel or does not overlap it. `parameters` is null or points to
/// parameters. `events`, `measurements` and `applied_gain` are null or hold
/// their capacity in initialised items and do not overlap the audio.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_process(
    leveler: *mut StreamingLeveler,
    input: *const *const f32,
    output: *const *mut f32,
    sample_count: usize,
    parameters: *const BeatLevelerParameters,
    events: *mut OnsetEvent,
    event_capacity: usize,
    measurements: *mut HitMeasurement,
    measurement_capacity: usize,
    applied_gain: *mut f32,
    gain_capacity: usize,
) -> usize {
    // SAFETY: by the caller.
    let (Some(leveler), Some(parameters)) = (unsafe { exclusive(leveler) }, unsafe {
        parameters.as_ref()
    }) else {
        return 0;
    };
    let channels = leveler.channel_count();
    if input.is_null() || channels == 0 {
        return 0;
    }
    // SAFETY: by the caller.
    let Some((mut buffers, used)) = (unsafe { in_place(input, output, channels, sample_count) })
    else {
        return 0;
    };
    // SAFETY: by the caller.
    let (events, measurements, applied_gain) = unsafe {
        (
            items(events, event_capacity),
            items(measurements, measurement_capacity),
            items(applied_gain, gain_capacity),
        )
    };
    leveler.process(
        &mut buffers[..used],
        &LevelerParameters::from(parameters),
        events,
        measurements,
        applied_gain,
    )
}

/// The lookahead in samples: 56 ms rounded up; 0 before prepare.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_latency_samples(
    leveler: *mut StreamingLeveler,
) -> usize {
    // SAFETY: by the caller.
    unsafe { leveler.as_ref() }.map_or(0, StreamingLeveler::latency_samples)
}

/// The gain in dB of the most recent scheduled hit.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_last_gain_db(
    leveler: *mut StreamingLeveler,
) -> f32 {
    // SAFETY: by the caller.
    unsafe { leveler.as_ref() }.map_or(0.0, StreamingLeveler::last_gain_db)
}

/// Hits measured too late for their attack, since the last reset.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_late_events(
    leveler: *mut StreamingLeveler,
) -> u64 {
    // SAFETY: by the caller.
    unsafe { leveler.as_ref() }.map_or(0, StreamingLeveler::late_events)
}

/// Gain schedules replaced before they ended, since the last reset.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_dropped_schedules(
    leveler: *mut StreamingLeveler,
) -> u64 {
    // SAFETY: by the caller.
    unsafe { leveler.as_ref() }.map_or(0, StreamingLeveler::dropped_schedules)
}

/// The gain decisions of the last process call: writes their number to
/// `count` and returns the first, valid until the next call on the leveler.
/// Null and 0 for a null leveler.
///
/// # Safety
///
/// `leveler` is null or a live leveler that no other call uses now; `count`
/// is null or points to a `size_t`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_streaming_leveler_decisions(
    leveler: *mut StreamingLeveler,
    count: *mut usize,
) -> *const GainDecision {
    // SAFETY: by the caller.
    let decisions = unsafe { leveler.as_ref() }.map_or(&[][..], StreamingLeveler::decisions);
    // SAFETY: by the caller.
    if let Some(count) = unsafe { count.as_mut() } {
        *count = decisions.len();
    }
    if decisions.is_empty() {
        core::ptr::null()
    } else {
        decisions.as_ptr()
    }
}
