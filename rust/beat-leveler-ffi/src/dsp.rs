//! C ABI of the DSP leaf blocks: gain stage, analysis filter, delay line and
//! the Length macro. Unlike the telemetry, each object here belongs to one
//! thread at a time: no two calls on the same handle may overlap.

use core::ptr;
use core::slice;

use beat_leveler_core::{
    AnalysisFilter, DELAY_LINE_CHANNELS, DelayLine, DelayLineError, GainStage, length_macro,
    zeroed_in,
};

use crate::{
    BEAT_LEVELER_STATUS_INVALID_ARGUMENT, BEAT_LEVELER_STATUS_OK, BEAT_LEVELER_STATUS_UNSUPPORTED,
};

/// Channels the DSP blocks process; the plugin is mono or stereo.
pub const BEAT_LEVELER_DSP_CHANNELS: usize = 2;
/// The longest delay `beat_leveler_delay_line_prepare` accepts, in samples.
pub const BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES: usize = 32767;
/// Length macro: Hold at Length 0, in ms.
pub const BEAT_LEVELER_LENGTH_SHORTEST_HOLD_MS: f32 = 30.0;
/// Length macro: Hold at Length 1, in ms.
pub const BEAT_LEVELER_LENGTH_LONGEST_HOLD_MS: f32 = 300.0;
/// Length macro: the Length that gives 120 ms Hold and 8 ms Release.
pub const BEAT_LEVELER_LENGTH_DEFAULT: f32 = 0.60206;

const _: () = {
    assert!(BEAT_LEVELER_DSP_CHANNELS == DELAY_LINE_CHANNELS);
    assert!(BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES == beat_leveler_core::MAX_DELAY_SAMPLES);
    assert!(BEAT_LEVELER_LENGTH_SHORTEST_HOLD_MS == length_macro::SHORTEST_HOLD_MS);
    assert!(BEAT_LEVELER_LENGTH_LONGEST_HOLD_MS == length_macro::LONGEST_HOLD_MS);
    assert!(BEAT_LEVELER_LENGTH_DEFAULT == length_macro::DEFAULT_LENGTH);
};

/// Turns a handle into the only reference to its object; `None` for null.
///
/// # Safety
///
/// `handle` is null or came from the matching `*_new`, was not freed, and no
/// other call on it runs now.
pub(crate) unsafe fn exclusive<'a, T>(handle: *mut T) -> Option<&'a mut T> {
    // SAFETY: by the caller.
    unsafe { handle.as_mut() }
}

/// Frees a boxed handle; null does nothing.
///
/// # Safety
///
/// `handle` is null or came from `Box::into_raw` and is not used again.
pub(crate) unsafe fn free<T>(handle: *mut T) {
    if !handle.is_null() {
        // SAFETY: by the caller.
        drop(unsafe { Box::from_raw(handle) });
    }
}

/// The first `count` (at most two) channels of `output`, each `samples` long,
/// after copying `input` into them where the two are different buffers. All
/// blocks here read each sample before writing it, so filtering the copy in
/// place gives what C++ gives with separate buffers. `None` if a pointer is null.
///
/// # Safety
///
/// `input` is null or holds `count` pointers and `output` holds `count`
/// pointers, each to `samples` samples. An input channel is either the same
/// buffer as its output channel or does not overlap it; output channels do
/// not overlap each other. Nothing else touches them during the call.
pub(crate) unsafe fn in_place<'a>(
    input: *const *const f32,
    output: *const *mut f32,
    count: usize,
    samples: usize,
) -> Option<([&'a mut [f32]; BEAT_LEVELER_DSP_CHANNELS], usize)> {
    if output.is_null() {
        return None;
    }
    let used = count.min(BEAT_LEVELER_DSP_CHANNELS);
    let mut channels: [&'a mut [f32]; BEAT_LEVELER_DSP_CHANNELS] = [&mut [], &mut []];
    for (index, channel) in channels.iter_mut().enumerate().take(used) {
        // SAFETY: by the caller, both arrays hold at least `used` pointers.
        let (source, destination) = unsafe {
            (
                if input.is_null() {
                    ptr::null()
                } else {
                    *input.add(index)
                },
                *output.add(index),
            )
        };
        if destination.is_null() {
            return None;
        }
        if !source.is_null() && source != destination.cast_const() {
            // SAFETY: by the caller, both hold `samples` samples and do not overlap.
            unsafe { ptr::copy_nonoverlapping(source, destination, samples) };
        }
        // SAFETY: by the caller, `destination` holds `samples` samples that
        // nothing else touches, and no other channel overlaps it.
        *channel = unsafe { slice::from_raw_parts_mut(destination, samples) };
    }
    Some((channels, used))
}

// ---------------------------------------------------------------------------
// Gain stage: a trim in dB with a linear ramp.

/// A new gain stage at unity with a one-sample ramp until prepared.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_gain_stage_new() -> *mut GainStage {
    Box::into_raw(Box::new(GainStage::new()))
}

/// Frees a gain stage; null does nothing.
///
/// # Safety
///
/// `stage` is null or from `beat_leveler_gain_stage_new`, not freed yet, and
/// not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_gain_stage_free(stage: *mut GainStage) {
    // SAFETY: by the caller.
    unsafe { free(stage) }
}

/// Sets the ramp and jumps to the current target. A rate that is not positive
/// counts as 48 kHz; a negative or NaN ramp as 0 ms.
///
/// # Safety
///
/// `stage` is null or a live gain stage that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_gain_stage_prepare(
    stage: *mut GainStage,
    sample_rate: f64,
    ramp_ms: f32,
) {
    // SAFETY: by the caller.
    if let Some(stage) = unsafe { exclusive(stage) } {
        stage.prepare(sample_rate, ramp_ms);
    }
}

/// Jumps to `gain_db` without a ramp.
///
/// # Safety
///
/// `stage` is null or a live gain stage that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_gain_stage_reset(stage: *mut GainStage, gain_db: f32) {
    // SAFETY: by the caller.
    if let Some(stage) = unsafe { exclusive(stage) } {
        stage.reset(gain_db);
    }
}

/// Applies the gain in place to the first two of `channel_count` channels,
/// gliding to `target_db`. A target that is not finite means unity.
///
/// # Safety
///
/// `stage` is null or a live gain stage that no other call uses now.
/// `channels` is null or holds `channel_count` pointers, each to
/// `sample_count` samples; the channels do not overlap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_gain_stage_process(
    stage: *mut GainStage,
    channels: *const *mut f32,
    channel_count: usize,
    sample_count: usize,
    target_db: f32,
) {
    // SAFETY: by the caller.
    let Some(stage) = (unsafe { exclusive(stage) }) else {
        return;
    };
    // SAFETY: by the caller; the channels are their own input.
    let Some((mut buffers, used)) =
        (unsafe { in_place(ptr::null(), channels, channel_count, sample_count) })
    else {
        return;
    };
    stage.process(&mut buffers[..used], target_db);
}

/// The gain applied to the last sample; 0 for a null stage.
///
/// # Safety
///
/// `stage` is null or a live gain stage that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_gain_stage_current_gain(stage: *mut GainStage) -> f32 {
    // SAFETY: by the caller.
    unsafe { exclusive(stage) }.map_or(0.0, |stage| stage.current_gain())
}

// ---------------------------------------------------------------------------
// Analysis filter: the Butterworth high-pass of the analysis path.

/// A new analysis filter at 20 Hz; it passes the signal through until prepared.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_analysis_filter_new() -> *mut AnalysisFilter {
    Box::into_raw(Box::new(AnalysisFilter::new()))
}

/// Frees an analysis filter; null does nothing.
///
/// # Safety
///
/// `filter` is null or from `beat_leveler_analysis_filter_new`, not freed
/// yet, and not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_free(filter: *mut AnalysisFilter) {
    // SAFETY: by the caller.
    unsafe { free(filter) }
}

/// Recomputes the coefficients for `sample_rate` and clears the state. A rate
/// that is not positive counts as 48 kHz.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_prepare(
    filter: *mut AnalysisFilter,
    sample_rate: f64,
) {
    // SAFETY: by the caller.
    if let Some(filter) = unsafe { exclusive(filter) } {
        filter.prepare(sample_rate);
    }
}

/// Clears the state.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_reset(filter: *mut AnalysisFilter) {
    // SAFETY: by the caller.
    if let Some(filter) = unsafe { exclusive(filter) } {
        filter.reset();
    }
}

/// 0 to 500 Hz, below 1 Hz bypasses; NaN and infinity give 20 Hz. The state
/// carries over.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_set_cutoff(
    filter: *mut AnalysisFilter,
    hz: f32,
) {
    // SAFETY: by the caller.
    if let Some(filter) = unsafe { exclusive(filter) } {
        filter.set_cutoff(hz);
    }
}

/// The cutoff in use; 0 for a null filter.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_cutoff(filter: *mut AnalysisFilter) -> f32 {
    // SAFETY: by the caller.
    unsafe { exclusive(filter) }.map_or(0.0, |filter| filter.cutoff())
}

/// True below 1 Hz; true for a null filter.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_bypassed(
    filter: *mut AnalysisFilter,
) -> bool {
    // SAFETY: by the caller.
    unsafe { exclusive(filter) }.is_none_or(|filter| filter.bypassed())
}

/// Filters the first two of `channel_count` channels from `input` into
/// `output`; the two may be the same buffers.
///
/// # Safety
///
/// `filter` is null or a live analysis filter that no other call uses now.
/// `input` and `output` are null or hold `channel_count` pointers, each to
/// `sample_count` samples. An input channel is the same buffer as its output
/// channel or does not overlap it; output channels do not overlap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_analysis_filter_process(
    filter: *mut AnalysisFilter,
    input: *const *const f32,
    output: *const *mut f32,
    channel_count: usize,
    sample_count: usize,
) {
    // SAFETY: by the caller.
    let Some(filter) = (unsafe { exclusive(filter) }) else {
        return;
    };
    if input.is_null() {
        return;
    }
    // SAFETY: by the caller.
    let Some((mut buffers, used)) =
        (unsafe { in_place(input, output, channel_count, sample_count) })
    else {
        return;
    };
    filter.process(&mut buffers[..used]);
}

// ---------------------------------------------------------------------------
// Delay line: a fixed delay of one or two channels.

/// A new delay line, not prepared: it leaves the output untouched until
/// `beat_leveler_delay_line_prepare`.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_delay_line_new() -> *mut DelayLine {
    // 256 KB: built in place on the heap, never on the stack.
    let mut slot = Box::<DelayLine>::new_uninit();
    zeroed_in(&mut slot);
    // SAFETY: `zeroed_in` made every byte a valid, unprepared `DelayLine`.
    Box::into_raw(unsafe { slot.assume_init() })
}

/// Frees a delay line; null does nothing.
///
/// # Safety
///
/// `line` is null or from `beat_leveler_delay_line_new`, not freed yet, and
/// not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_free(line: *mut DelayLine) {
    // SAFETY: by the caller.
    unsafe { free(line) }
}

fn status(result: Result<(), DelayLineError>) -> i32 {
    match result {
        Ok(()) => BEAT_LEVELER_STATUS_OK,
        Err(DelayLineError::Channels) => BEAT_LEVELER_STATUS_INVALID_ARGUMENT,
        Err(DelayLineError::TooLong) => BEAT_LEVELER_STATUS_UNSUPPORTED,
    }
}

/// Prepares one or two channels for delays up to `max_delay_samples`, with
/// delay 0 and silent history. Not one or two channels:
/// `BEAT_LEVELER_STATUS_INVALID_ARGUMENT`; above
/// `BEAT_LEVELER_DELAY_LINE_MAX_SAMPLES`: `BEAT_LEVELER_STATUS_UNSUPPORTED`.
/// Either way the line keeps its previous state.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_prepare(
    line: *mut DelayLine,
    channel_count: usize,
    max_delay_samples: usize,
) -> i32 {
    // SAFETY: by the caller.
    unsafe { exclusive(line) }.map_or(BEAT_LEVELER_STATUS_INVALID_ARGUMENT, |line| {
        status(line.prepare(channel_count, max_delay_samples))
    })
}

/// Sets the delay; at or above the prepared maximum + 1 it returns
/// `BEAT_LEVELER_STATUS_UNSUPPORTED` and keeps the delay.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_set_delay(
    line: *mut DelayLine,
    delay_samples: usize,
) -> i32 {
    // SAFETY: by the caller.
    unsafe { exclusive(line) }.map_or(BEAT_LEVELER_STATUS_INVALID_ARGUMENT, |line| {
        status(line.set_delay(delay_samples))
    })
}

/// Silences the history; the delay stays.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_reset(line: *mut DelayLine) {
    // SAFETY: by the caller.
    if let Some(line) = unsafe { exclusive(line) } {
        line.reset();
    }
}

/// The delay in use; 0 for a null line.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_delay_samples(line: *mut DelayLine) -> usize {
    // SAFETY: by the caller.
    unsafe { exclusive(line) }.map_or(0, |line| line.delay_samples())
}

/// The prepared channels; 0 before prepare and for a null line.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_channel_count(line: *mut DelayLine) -> usize {
    // SAFETY: by the caller.
    unsafe { exclusive(line) }.map_or(0, |line| line.channel_count())
}

/// Delays the prepared channels from `input` into `output`; the two may be the
/// same buffers.
///
/// # Safety
///
/// `line` is null or a live delay line that no other call uses now. `input`
/// and `output` are null or hold as many pointers as the line has channels,
/// each to `sample_count` samples. An input channel is the same buffer as its
/// output channel or does not overlap it; output channels do not overlap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn beat_leveler_delay_line_process(
    line: *mut DelayLine,
    input: *const *const f32,
    output: *const *mut f32,
    sample_count: usize,
) {
    // SAFETY: by the caller.
    let Some(line) = (unsafe { exclusive(line) }) else {
        return;
    };
    let channels = line.channel_count();
    if input.is_null() || channels == 0 {
        return;
    }
    // SAFETY: by the caller.
    let Some((mut buffers, used)) = (unsafe { in_place(input, output, channels, sample_count) })
    else {
        return;
    };
    line.process(&mut buffers[..used]);
}

// ---------------------------------------------------------------------------
// Length macro: Hold and Release from one Length control.

/// Hold in ms for a Length from 0 to 1; outside is clamped, NaN and infinity
/// give the default.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_length_hold_ms(length: f32) -> f32 {
    length_macro::hold_ms(length)
}

/// Release in ms for a Length from 0 to 1: a fifteenth of Hold.
#[unsafe(no_mangle)]
pub extern "C" fn beat_leveler_length_release_ms(length: f32) -> f32 {
    length_macro::release_ms(length)
}
