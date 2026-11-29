//! Everything the audio thread calls runs without the allocator.
//!
//! The core is `no_std` without `alloc`, so the compiler already rules out
//! allocation there; this checks the C ABI on top of it. A counting global
//! allocator (our own, so no dependency) counts allocations and frees made on
//! this thread while armed. The test sits in its own binary so the allocator
//! sees nothing but it.

use std::alloc::{GlobalAlloc, Layout, System};
use std::cell::Cell;
use std::ptr;

use beat_leveler_core::{HitMeasurement, HitSample, ScopeClock, ScopeFrame, zeroed_in};
use beat_leveler_ffi::*;

struct Counting;

thread_local! {
    static ARMED: Cell<bool> = const { Cell::new(false) };
    static CALLS: Cell<usize> = const { Cell::new(0) };
}

fn count() {
    if ARMED.with(Cell::get) {
        CALLS.with(|calls| calls.set(calls.get() + 1));
    }
}

// SAFETY: forwards to the system allocator unchanged.
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        count();
        // SAFETY: forwarded as is.
        unsafe { System.alloc(layout) }
    }

    unsafe fn dealloc(&self, pointer: *mut u8, layout: Layout) {
        count();
        // SAFETY: forwarded as is.
        unsafe { System.dealloc(pointer, layout) }
    }

    unsafe fn realloc(&self, pointer: *mut u8, layout: Layout, size: usize) -> *mut u8 {
        count();
        // SAFETY: forwarded as is.
        unsafe { System.realloc(pointer, layout, size) }
    }
}

#[global_allocator]
static ALLOCATOR: Counting = Counting;

/// Allocator calls made by `work` on this thread.
fn allocations_in(work: impl FnOnce()) -> usize {
    CALLS.with(|calls| calls.set(0));
    ARMED.with(|armed| armed.set(true));
    work();
    ARMED.with(|armed| armed.set(false));
    CALLS.with(Cell::get)
}

#[test]
fn the_audio_thread_side_never_allocates() {
    let block = 512;
    let left: Vec<f32> = (0..block)
        .map(|index| (index as f32 * 0.01).sin())
        .collect();
    let right: Vec<f32> = left.iter().map(|value| -value).collect();
    let gains = vec![0.5f32; block];
    let channels = [left.as_ptr(), right.as_ptr()];
    let mut hits = [HitSample::default(); BEAT_LEVELER_HIT_TELEMETRY_SLOTS];
    let mut frame_slot = Box::<ScopeFrame>::new_uninit();
    let frame = zeroed_in(&mut frame_slot);
    let playing = ScopeClock {
        musical: true,
        playing: true,
        bpm: 120.0,
        ..ScopeClock::default()
    };

    // Creating is allowed to allocate; everything after it is not.
    let tap = beat_leveler_level_tap_new();
    let telemetry = beat_leveler_hit_telemetry_new();
    let scope = beat_leveler_scope_new();
    let gain = beat_leveler_gain_stage_new();
    let filter = beat_leveler_analysis_filter_new();
    let line = beat_leveler_delay_line_new();
    let detector = beat_leveler_detector_new();
    let meter = beat_leveler_meter_new();
    let detector_config = beat_leveler_detector_default_config();
    let meter_config = beat_leveler_meter_default_config();
    let analyzer = beat_leveler_analyzer_new();
    let leveler = beat_leveler_streaming_leveler_new();
    let mut parameters = beat_leveler_default_parameters();
    let mut leveled_left = left.clone();
    let mut leveled_right = right.clone();
    let mut passed_left = vec![0.0f32; block];
    let mut passed_right = vec![0.0f32; block];
    let mut applied = vec![0.0f32; block];
    let mut events = [OnsetEvent::default(); 8];
    let mut measurements = [HitMeasurement::default(); 8];
    let mut audio_left = left.clone();
    let mut audio_right = right.clone();
    let mut analysis_left = vec![0.0f32; block];
    let mut analysis_right = vec![0.0f32; block];

    // SAFETY: the handles are live and used from this thread only; every
    // buffer holds `block` samples.
    let calls = allocations_in(|| unsafe {
        assert_eq!(
            beat_leveler_scope_prepare(scope, 48000.0, 2688),
            BEAT_LEVELER_STATUS_OK
        );
        beat_leveler_level_tap_reset(tap);
        beat_leveler_hit_telemetry_clear(telemetry);
        beat_leveler_gain_stage_prepare(gain, 48000.0, 20.0);
        beat_leveler_analysis_filter_prepare(filter, 48000.0);
        assert_eq!(
            beat_leveler_delay_line_prepare(line, 2, 2688),
            BEAT_LEVELER_STATUS_OK
        );
        assert_eq!(
            beat_leveler_delay_line_set_delay(line, 2688),
            BEAT_LEVELER_STATUS_OK
        );
        assert_eq!(
            beat_leveler_detector_prepare(detector, &detector_config),
            BEAT_LEVELER_STATUS_OK
        );
        assert_eq!(
            beat_leveler_meter_prepare(meter, &meter_config),
            BEAT_LEVELER_STATUS_OK
        );
        assert_eq!(
            beat_leveler_analyzer_prepare(analyzer, 48000.0, 2),
            BEAT_LEVELER_STATUS_OK
        );
        assert_eq!(
            beat_leveler_streaming_leveler_prepare(leveler, 48000.0, 2),
            BEAT_LEVELER_STATUS_OK
        );
        let mut measured = 0;
        let mut analysed = 0;
        let mut leveled = 0;
        let mut decided = 0;
        for (index, lanes) in (0..400).zip(
            [
                BEAT_LEVELER_SCOPE_LANES_STEREO,
                BEAT_LEVELER_SCOPE_LANES_MIX,
                BEAT_LEVELER_SCOPE_LANES_LEFT,
                BEAT_LEVELER_SCOPE_LANES_RIGHT,
            ]
            .into_iter()
            .cycle(),
        ) {
            let start = index * block as i64;
            let clock: *const ScopeClock = if index % 2 == 0 {
                &playing
            } else {
                ptr::null()
            };
            let audio = [audio_left.as_mut_ptr(), audio_right.as_mut_ptr()];
            let analysis = [analysis_left.as_mut_ptr(), analysis_right.as_mut_ptr()];
            beat_leveler_gain_stage_process(
                gain,
                audio.as_ptr(),
                2,
                block,
                (index % 7) as f32 - 3.0,
            );
            beat_leveler_analysis_filter_set_cutoff(filter, (index % 5) as f32 * 100.0);
            beat_leveler_analysis_filter_process(
                filter,
                channels.as_ptr(),
                analysis.as_ptr(),
                2,
                block,
            );
            beat_leveler_delay_line_process(line, channels.as_ptr(), audio.as_ptr(), block);
            let found = beat_leveler_detector_process(
                detector,
                channels.as_ptr(),
                2,
                block,
                events.as_mut_ptr(),
                events.len(),
                (index % 5) as u32,
            );
            measured += beat_leveler_meter_process(
                meter,
                channels.as_ptr(),
                channels.as_ptr(),
                2,
                block,
                events.as_ptr(),
                found,
                measurements.as_mut_ptr(),
                measurements.len(),
                BEAT_LEVELER_SOURCE_STEREO,
            );
            let passed = [passed_left.as_mut_ptr(), passed_right.as_mut_ptr()];
            analysed += beat_leveler_analyzer_process(
                analyzer,
                channels.as_ptr(),
                passed.as_ptr(),
                block,
                events.as_mut_ptr(),
                events.len(),
                measurements.as_mut_ptr(),
                measurements.len(),
                (index % 5) as u32,
                (index % 5) as f32 * 100.0,
            );
            parameters.automatic_target = index % 3 != 0;
            parameters.release_curve = (index % 2) as u32;
            parameters.mode = (index % 3) as u32;
            parameters.source = (index % 5) as u32;
            leveled_left.copy_from_slice(&left);
            leveled_right.copy_from_slice(&right);
            let leveled_audio = [leveled_left.as_mut_ptr(), leveled_right.as_mut_ptr()];
            leveled += beat_leveler_streaming_leveler_process(
                leveler,
                leveled_audio.as_ptr().cast(),
                leveled_audio.as_ptr(),
                block,
                &parameters,
                events.as_mut_ptr(),
                events.len(),
                measurements.as_mut_ptr(),
                measurements.len(),
                applied.as_mut_ptr(),
                applied.len(),
            );
            let mut count = 0;
            beat_leveler_streaming_leveler_decisions(leveler, &mut count);
            decided += count;
            beat_leveler_streaming_leveler_latency_samples(leveler);
            beat_leveler_streaming_leveler_last_gain_db(leveler);
            beat_leveler_streaming_leveler_late_events(leveler);
            beat_leveler_streaming_leveler_dropped_schedules(leveler);
            beat_leveler_length_hold_ms(index as f32 / 400.0);
            beat_leveler_length_release_ms(index as f32 / 400.0);
            beat_leveler_scope_note_dry(scope, left.as_ptr(), right.as_ptr(), block, start);
            beat_leveler_level_tap_note(tap, channels.as_ptr(), 2, block);
            beat_leveler_hit_telemetry_push(telemetry, start, -12.0, 1.5, -10.0);
            beat_leveler_scope_note_wet(
                scope,
                left.as_ptr(),
                right.as_ptr(),
                block,
                start,
                clock,
                gains.as_ptr(),
                lanes,
            );
            beat_leveler_level_tap_note(tap, channels.as_ptr(), 2, block);
            // The editor side, here on the same thread.
            beat_leveler_level_tap_take(tap);
            beat_leveler_hit_telemetry_copy(telemetry, hits.as_mut_ptr(), hits.len());
            beat_leveler_scope_copy_frame(scope, frame);
        }
        beat_leveler_scope_reset(scope);
        beat_leveler_analysis_filter_reset(filter);
        beat_leveler_delay_line_reset(line);
        assert!(measured > 0, "the meter measured nothing");
        assert!(analysed > 0, "the analyzer measured nothing");
        assert!(leveled > 0 && decided > 0, "the leveler decided nothing");
        beat_leveler_analyzer_reset(analyzer, 1);
        beat_leveler_streaming_leveler_reset(leveler, 1);
        beat_leveler_detector_reset(detector, 1);
        beat_leveler_meter_reset(meter);
        beat_leveler_gain_stage_reset(gain, 0.0);
    });
    assert_eq!(calls, 0, "allocator calls on the audio-thread side");

    // The counter does count: creating and freeing allocate.
    let calls = allocations_in(|| {
        let tap = beat_leveler_level_tap_new();
        // SAFETY: `tap` is live and unused elsewhere.
        unsafe { beat_leveler_level_tap_free(tap) };
    });
    assert_eq!(calls, 2);

    // SAFETY: the handles are live and unused elsewhere.
    unsafe {
        beat_leveler_streaming_leveler_free(leveler);
        beat_leveler_analyzer_free(analyzer);
        beat_leveler_meter_free(meter);
        beat_leveler_detector_free(detector);
        beat_leveler_delay_line_free(line);
        beat_leveler_analysis_filter_free(filter);
        beat_leveler_gain_stage_free(gain);
        beat_leveler_scope_free(scope);
        beat_leveler_hit_telemetry_free(telemetry);
        beat_leveler_level_tap_free(tap);
    }
}
