//! Port of `src/dsp/HitLevelMeter.{h,cpp}`.
//!
//! Measures a common stereo level from a bounded input history. `weighted_rms`
//! is the RMS of the analysis signal (the input after the analysis high-pass);
//! `rms` and `peak` use the unfiltered input. Output audio is never filtered.

use beat_event::OnsetEvent;

use crate::detection_source::{DetectionSource, combine_channels};
use crate::math::{max_f32, max_f64, round_f64, sqrt_f64};
use crate::zeroed::Zeroable;

/// The longest history: the analyzer asks for four detector windows, 15 360
/// samples at 192 kHz.
pub const METER_MAX_HISTORY: usize = 16384;
/// The most events that may wait for their window to fill.
pub const METER_MAX_PENDING: usize = 64;

/// The same fields and defaults as `HitLevelMeterConfig` in C++.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct MeterConfig {
    pub sample_rate: f64,
    pub window_ms: f64,
    pub history_samples: usize,
    pub max_pending_events: usize,
}

impl Default for MeterConfig {
    fn default() -> Self {
        Self {
            sample_rate: 48000.0,
            window_ms: 30.0,
            history_samples: 8192,
            max_pending_events: 64,
        }
    }
}

// SAFETY: floats and integers.
unsafe impl Zeroable for MeterConfig {}

/// The level of one hit over the window after its onset.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct HitMeasurement {
    pub event: OnsetEvent,
    pub peak: f32,
    pub rms: f32,
    pub weighted_rms: f32,
    pub window_samples: usize,
}

/// Why `prepare` refused a configuration.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MeterError {
    /// What C++ rejects too: a rate outside 8-192 kHz, a non-positive window,
    /// no history or no pending slots, a history shorter than the window.
    Invalid,
    /// Valid, but beyond [`METER_MAX_HISTORY`] or [`METER_MAX_PENDING`].
    Unsupported,
}

#[derive(Clone, Copy)]
struct Pending {
    event: OnsetEvent,
    active: bool,
}

/// 128 KB; create it in place with [`crate::zeroed_in`] and [`HitLevelMeter::initialize`].
pub struct HitLevelMeter {
    settings: MeterConfig,
    prepared: bool,
    window: usize,
    write: usize,
    filled: usize,
    next_sample: i64,
    dropped: u64,
    amplitude_history: [f32; METER_MAX_HISTORY],
    weighted_history: [f32; METER_MAX_HISTORY],
    pending: [Pending; METER_MAX_PENDING],
}

// SAFETY: integers, floats, bools, a zeroable config and `Pending`, whose event
// is integers, a float and `EventProvenance` (variant 0 is `Detector`).
unsafe impl Zeroable for HitLevelMeter {}

impl HitLevelMeter {
    /// Puts a zero-filled meter into the state of a new C++ one: not prepared.
    pub fn initialize(&mut self) {
        self.settings = MeterConfig::default();
        self.prepared = false;
        self.reset();
    }

    pub fn prepare(&mut self, config: &MeterConfig) -> Result<(), MeterError> {
        if config.sample_rate < 8000.0
            || config.sample_rate > 192000.0
            || config.window_ms <= 0.0
            || config.history_samples == 0
            || config.max_pending_events == 0
        {
            return Err(MeterError::Invalid);
        }
        let window = max_f64(
            1.0,
            round_f64(config.window_ms * config.sample_rate / 1000.0),
        ) as usize;
        if config.history_samples < window {
            return Err(MeterError::Invalid);
        }
        if config.history_samples > METER_MAX_HISTORY
            || config.max_pending_events > METER_MAX_PENDING
        {
            return Err(MeterError::Unsupported);
        }
        self.settings = *config;
        self.window = window;
        self.prepared = true;
        self.reset();
        Ok(())
    }

    pub fn reset(&mut self) {
        let used = self.settings.history_samples.min(METER_MAX_HISTORY);
        self.amplitude_history[..used].fill(0.0);
        self.weighted_history[..used].fill(0.0);
        for item in &mut self.pending {
            item.active = false;
            item.event = OnsetEvent::default();
        }
        self.write = 0;
        self.filled = 0;
        self.next_sample = 0;
        self.dropped = 0;
    }

    pub fn window_samples(&self) -> usize {
        self.window
    }

    pub fn dropped_events(&self) -> u64 {
        self.dropped
    }

    /// Measures `event` if its whole window is in the history. False if not
    /// yet (or no longer); true if measured or dropped for want of room.
    fn emit(
        &mut self,
        event: &OnsetEvent,
        measurements: &mut [HitMeasurement],
        count: &mut usize,
    ) -> bool {
        let capacity = self.settings.history_samples as i64;
        let start = event.onset_sample;
        let end = start + self.window as i64;
        if start < self.next_sample - capacity || end > self.next_sample {
            return false;
        }
        let Some(slot) = measurements.get_mut(*count) else {
            self.dropped += 1;
            return true;
        };
        let mut sum_squares = 0.0f64;
        let mut weighted_squares = 0.0f64;
        let mut peak = 0.0f32;
        for sample in start..end {
            // `rem_euclid` of a positive capacity lies in 0..capacity ≤ METER_MAX_HISTORY;
            // for the non-negative positions the detector gives it equals C++ `%`.
            let index = sample.rem_euclid(capacity) as usize;
            let amplitude = self.amplitude_history[index];
            peak = max_f32(peak, amplitude);
            sum_squares += f64::from(amplitude) * f64::from(amplitude);
            let weighted = self.weighted_history[index];
            weighted_squares += f64::from(weighted) * f64::from(weighted);
        }
        let divisor = self.window as f64;
        *slot = HitMeasurement {
            event: *event,
            peak,
            rms: sqrt_f64(sum_squares / divisor) as f32,
            weighted_rms: sqrt_f64(weighted_squares / divisor) as f32,
            window_samples: self.window,
        };
        *count += 1;
        true
    }

    /// Keeps one block of one or two channels (`weighted` may be absent: then
    /// the weighted RMS equals the RMS), then measures every waiting and new
    /// event whose window is complete. Returns how many measurements it wrote.
    pub fn process(
        &mut self,
        input: &[&[f32]],
        weighted: Option<&[&[f32]]>,
        new_events: &[OnsetEvent],
        measurements: &mut [HitMeasurement],
        source: DetectionSource,
    ) -> usize {
        let channels = input.len();
        if !self.prepared || !(1..=2).contains(&channels) {
            return 0;
        }
        let capacity = self.settings.history_samples;
        let samples = input[0].len();
        let read = |channels: &[&[f32]], channel: usize, sample: usize| {
            channels
                .get(channel)
                .and_then(|data| data.get(sample))
                .map_or(0.0, |&value| f64::from(value))
        };
        for sample in 0..samples {
            let raw = [read(input, 0, sample), read(input, 1, sample)];
            let filtered = match weighted {
                Some(weighted) => [read(weighted, 0, sample), read(weighted, 1, sample)],
                None => raw,
            };
            // `write` < capacity ≤ METER_MAX_HISTORY.
            self.amplitude_history[self.write] =
                combine_channels(source, channels, raw[0], raw[1]) as f32;
            self.weighted_history[self.write] =
                combine_channels(source, channels, filtered[0], filtered[1]) as f32;
            self.write = (self.write + 1) % capacity;
            self.filled = (self.filled + 1).min(capacity);
            self.next_sample += 1;
        }

        let mut count = 0;
        let pending_slots = self.settings.max_pending_events;
        for index in 0..pending_slots {
            let item = self.pending[index];
            if item.active && self.emit(&item.event, measurements, &mut count) {
                self.pending[index].active = false;
            }
        }
        for event in new_events {
            if self.emit(event, measurements, &mut count) {
                continue;
            }
            match self.pending[..pending_slots]
                .iter_mut()
                .find(|item| !item.active)
            {
                Some(slot) => {
                    *slot = Pending {
                        event: *event,
                        active: true,
                    }
                }
                None => self.dropped += 1,
            }
        }
        count
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;

    fn meter() -> Box<HitLevelMeter> {
        let mut slot = Box::<HitLevelMeter>::new_uninit();
        crate::zeroed_in(&mut slot).initialize();
        // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    #[test]
    fn measures_a_hit_once_its_window_has_passed() {
        let mut meter = meter();
        assert_eq!(meter.prepare(&MeterConfig::default()), Ok(()));
        let event = OnsetEvent {
            id: 1,
            onset_sample: 100,
            ..OnsetEvent::default()
        };
        let signal = vec![0.5f32; 4000];
        let mut measurements = [HitMeasurement::default(); 4];
        // The window (1440 samples) has not passed yet: the event waits.
        assert_eq!(
            meter.process(
                &[&signal[..1000]],
                None,
                &[event],
                &mut measurements,
                DetectionSource::Stereo
            ),
            0
        );
        assert_eq!(
            meter.process(
                &[&signal[1000..]],
                None,
                &[],
                &mut measurements,
                DetectionSource::Stereo
            ),
            1
        );
        assert_eq!(measurements[0].event.id, 1);
        assert_eq!(measurements[0].peak, 0.5);
        assert_eq!(measurements[0].rms, 0.5);
        assert_eq!(measurements[0].weighted_rms, 0.5);
        assert_eq!(measurements[0].window_samples, 1440);
    }

    #[test]
    fn refuses_what_it_cannot_hold() {
        let mut meter = meter();
        let long = MeterConfig {
            history_samples: METER_MAX_HISTORY + 1,
            ..MeterConfig::default()
        };
        assert_eq!(meter.prepare(&long), Err(MeterError::Unsupported));
        let short = MeterConfig {
            history_samples: 100,
            ..MeterConfig::default()
        };
        assert_eq!(meter.prepare(&short), Err(MeterError::Invalid));
    }
}
