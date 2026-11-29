//! Port of `src/dsp/StreamingDetector.{h,cpp}` (with the 0.15.2 reference
//! spectrum and threshold).
//!
//! Bounded, causal spectral-flux detector. `prepare` only checks and sets up
//! the fixed storage; `process` takes planar mono or stereo and emits
//! timestamps on the input sample timeline.

use beat_event::{EventProvenance, OnsetEvent, flux_increase};

use crate::detection_source::{DetectionSource, combine_channels};
use crate::math::{
    ceil_f64, clamp_f32, cos_f64, floor_f64, max_f32, max_f64, round_f64, sin_f64, sqrt_f32,
};
use crate::zeroed::Zeroable;

/// The largest FFT: a 20 ms window at 192 kHz is 3840 samples.
pub const DETECTOR_MAX_FFT: usize = 4096;
/// The most frames the reference spectrum spans (50 ms at 5 ms hops is 10).
pub const DETECTOR_MAX_REFERENCE_FRAMES: usize = 16;
/// The longest threshold history (the default is 63 frames).
pub const DETECTOR_MAX_HISTORY_FRAMES: usize = 128;
const MAX_BAND: usize = DETECTOR_MAX_FFT / 2 + 1;

/// The same fields and defaults as `StreamingDetectorConfig` in C++.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct DetectorConfig {
    pub sample_rate: f64,
    pub window_ms: f64,
    pub hop_ms: f64,
    pub low_band_hz: f64,
    pub high_band_hz: f64,
    pub threshold_multiplier: f64,
    pub threshold_mean_weight: f64,
    pub minimum_flux: f64,
    pub refractory_ms: f64,
    pub reference_ms: f64,
    pub threshold_history_frames: usize,
    pub max_events_per_block: usize,
}

impl Default for DetectorConfig {
    fn default() -> Self {
        Self {
            sample_rate: 48000.0,
            window_ms: 20.0,
            hop_ms: 5.0,
            low_band_hz: 250.0,
            high_band_hz: 12000.0,
            threshold_multiplier: 3.0,
            threshold_mean_weight: 1.5,
            minimum_flux: 0.1,
            refractory_ms: 100.0,
            reference_ms: 50.0,
            threshold_history_frames: 63,
            max_events_per_block: 32,
        }
    }
}

// SAFETY: floats and integers.
unsafe impl Zeroable for DetectorConfig {}

/// Why `prepare` refused a configuration.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DetectorError {
    /// What C++ rejects too: a rate outside 8-192 kHz, a non-positive window
    /// or hop, an empty band, negative weights.
    Invalid,
    /// Valid, but beyond the fixed storage: an FFT above
    /// [`DETECTOR_MAX_FFT`], more reference or history frames than this build holds.
    Unsupported,
}

fn ms_to_samples(milliseconds: f64, sample_rate: f64) -> usize {
    // At least 1, so the cast is of a positive value; `as` saturates.
    max_f64(1.0, round_f64(milliseconds * sample_rate / 1000.0)) as usize
}

/// About 200 KB; create it in place with [`crate::zeroed_in`] and
/// [`StreamingDetector::initialize`].
pub struct StreamingDetector {
    settings: DetectorConfig,
    prepared: bool,
    window: usize,
    hop: usize,
    fft_size: usize,
    first_bin: usize,
    last_bin: usize,
    low_last_bin: usize,
    write: usize,
    filled: usize,
    samples_since_frame: usize,
    history_count: usize,
    history_write: usize,
    reference_frames: usize,
    reference_write: usize,
    next_sample: i64,
    last_onset: i64,
    epoch: u64,
    next_id: u64,
    dropped: u64,
    last_flux: f32,
    input_ring: [f32; DETECTOR_MAX_FFT],
    hann: [f32; DETECTOR_MAX_FFT],
    real: [f32; DETECTOR_MAX_FFT],
    imaginary: [f32; DETECTOR_MAX_FFT],
    /// `reference_frames` past magnitude frames of the band, oldest at `reference_write`.
    band_history: [f32; DETECTOR_MAX_REFERENCE_FRAMES * MAX_BAND],
    flux_history: [f32; DETECTOR_MAX_HISTORY_FRAMES],
    median_scratch: [f32; DETECTOR_MAX_HISTORY_FRAMES],
}

// SAFETY: integers, floats, bools, arrays of floats and a zeroable config.
unsafe impl Zeroable for StreamingDetector {}

impl StreamingDetector {
    /// Puts a zero-filled detector into the state of a new C++ one: not prepared.
    pub fn initialize(&mut self) {
        self.settings = DetectorConfig::default();
        self.prepared = false;
        self.reference_frames = 1;
        self.first_bin = 1;
        self.last_bin = 1;
        self.low_last_bin = 1;
        self.reset(0);
    }

    pub fn prepare(&mut self, config: &DetectorConfig) -> Result<(), DetectorError> {
        if config.sample_rate < 8000.0
            || config.sample_rate > 192000.0
            || config.window_ms <= 0.0
            || config.hop_ms <= 0.0
            || config.low_band_hz <= 0.0
            || config.high_band_hz <= config.low_band_hz
            || config.threshold_multiplier < 0.0
            || config.threshold_mean_weight < 0.0
            || config.minimum_flux < 0.0
            || config.refractory_ms < 0.0
            || config.reference_ms < 0.0
            || config.threshold_history_frames == 0
            || config.max_events_per_block == 0
        {
            return Err(DetectorError::Invalid);
        }
        let window = ms_to_samples(config.window_ms, config.sample_rate);
        let hop = ms_to_samples(config.hop_ms, config.sample_rate);
        let fft_size = window.checked_next_power_of_two().unwrap_or(usize::MAX);
        if fft_size > DETECTOR_MAX_FFT
            || config.threshold_history_frames > DETECTOR_MAX_HISTORY_FRAMES
        {
            return Err(DetectorError::Unsupported);
        }
        let bin_hz = config.sample_rate / fft_size as f64;
        let first_bin = (floor_f64(config.low_band_hz / bin_hz) as usize).max(1);
        let last_bin = (fft_size / 2).min(ceil_f64(config.high_band_hz / bin_hz) as usize);
        if last_bin <= first_bin {
            return Err(DetectorError::Invalid);
        }
        let low_last_bin =
            (ceil_f64(config.low_band_hz / bin_hz) as usize).clamp(first_bin, last_bin);
        let reference_frames =
            (round_f64(config.reference_ms * config.sample_rate / 1000.0 / hop as f64) as usize)
                .max(1);
        if reference_frames > DETECTOR_MAX_REFERENCE_FRAMES {
            return Err(DetectorError::Unsupported);
        }

        self.settings = *config;
        self.window = window;
        self.hop = hop;
        self.fft_size = fft_size;
        self.first_bin = first_bin;
        self.last_bin = last_bin;
        self.low_last_bin = low_last_bin;
        self.reference_frames = reference_frames;
        let span = (window - 1).max(1) as f64;
        for (index, weight) in self.hann.iter_mut().take(window).enumerate() {
            let phase = 2.0 * core::f64::consts::PI * index as f64 / span;
            *weight = (0.5 - 0.5 * cos_f64(phase)) as f32;
        }
        self.prepared = true;
        self.reset(0);
        Ok(())
    }

    /// Forgets everything heard; events after it belong to `epoch` and start at id 1.
    pub fn reset(&mut self, epoch: u64) {
        self.input_ring.fill(0.0);
        self.band_history.fill(0.0);
        self.flux_history.fill(0.0);
        self.write = 0;
        self.filled = 0;
        self.samples_since_frame = 0;
        self.history_count = 0;
        self.history_write = 0;
        self.reference_write = 0;
        self.next_sample = 0;
        self.last_onset = -1;
        self.epoch = epoch;
        self.next_id = 1;
        self.dropped = 0;
        self.last_flux = 0.0;
    }

    pub fn window_samples(&self) -> usize {
        self.window
    }

    pub fn hop_samples(&self) -> usize {
        self.hop
    }

    pub fn dropped_events(&self) -> u64 {
        self.dropped
    }

    /// Spectral flux of the most recent frame, 0 before the first; for the
    /// contract vectors, not for decisions.
    pub fn last_flux(&self) -> f32 {
        self.last_flux
    }

    /// Hears one block of one or two channels and writes the events it found
    /// into `events`; returns how many. Events beyond `events.len()` are
    /// dropped and counted. Nothing before `prepare` or for another channel count.
    pub fn process(
        &mut self,
        channels: &[&[f32]],
        events: &mut [OnsetEvent],
        source: DetectionSource,
    ) -> usize {
        let count = channels.len();
        if !self.prepared || !(1..=2).contains(&count) {
            return 0;
        }
        let first = channels[0];
        let second = channels.get(1).copied();
        let mut found = 0;
        for (sample, &value) in first.iter().enumerate() {
            let other = second
                .and_then(|channel| channel.get(sample))
                .map_or(0.0, |&value| f64::from(value));
            // `write` < `window` ≤ DETECTOR_MAX_FFT.
            self.input_ring[self.write] =
                combine_channels(source, count, f64::from(value), other) as f32;
            self.write = (self.write + 1) % self.window;
            self.filled = self.window.min(self.filled + 1);
            self.samples_since_frame += 1;
            self.next_sample += 1;
            if self.filled == self.window && self.samples_since_frame >= self.hop {
                self.samples_since_frame = 0;
                self.analyze_frame(events, &mut found);
            }
        }
        found
    }

    /// In-place radix-2 FFT of `real` and `imaginary`, as in C++, twiddles by recurrence.
    fn fft(&mut self) {
        let size = self.fft_size;
        let (real, imaginary) = (&mut self.real[..size], &mut self.imaginary[..size]);
        let mut reversed = 0usize;
        for index in 1..size {
            let mut bit = size >> 1;
            while reversed & bit != 0 {
                reversed ^= bit;
                bit >>= 1;
            }
            reversed ^= bit;
            if index < reversed {
                real.swap(index, reversed);
                imaginary.swap(index, reversed);
            }
        }
        let mut length = 2;
        while length <= size {
            let angle = -2.0 * core::f64::consts::PI / length as f64;
            let unit_real = cos_f64(angle) as f32;
            let unit_imaginary = sin_f64(angle) as f32;
            let half = length / 2;
            for start in (0..size).step_by(length) {
                let mut twiddle_real = 1.0f32;
                let mut twiddle_imaginary = 0.0f32;
                for offset in 0..half {
                    // even < odd < start + length ≤ size.
                    let even = start + offset;
                    let odd = even + half;
                    let odd_real = real[odd] * twiddle_real - imaginary[odd] * twiddle_imaginary;
                    let odd_imaginary =
                        real[odd] * twiddle_imaginary + imaginary[odd] * twiddle_real;
                    let even_real = real[even];
                    let even_imaginary = imaginary[even];
                    real[even] = even_real + odd_real;
                    imaginary[even] = even_imaginary + odd_imaginary;
                    real[odd] = even_real - odd_real;
                    imaginary[odd] = even_imaginary - odd_imaginary;
                    let next_real = twiddle_real * unit_real - twiddle_imaginary * unit_imaginary;
                    twiddle_imaginary =
                        twiddle_real * unit_imaginary + twiddle_imaginary * unit_real;
                    twiddle_real = next_real;
                }
            }
            length <<= 1;
        }
    }

    fn adaptive_threshold(&mut self) -> f32 {
        let count = self.history_count;
        if count == 0 {
            return self.settings.minimum_flux as f32;
        }
        let mut sum = 0.0f32;
        for &flux in &self.flux_history[..count] {
            sum += flux;
        }
        let mean = sum / count as f32;
        let scratch = &mut self.median_scratch[..count];
        scratch.copy_from_slice(&self.flux_history[..count]);
        // The flux is a sum of non-negative finite terms, so the order is total;
        // the k-th value does not depend on the selection algorithm.
        let (_, &mut median, _) = scratch.select_nth_unstable_by(count / 2, f32::total_cmp);
        max_f32(
            self.settings.minimum_flux as f32,
            median * self.settings.threshold_multiplier as f32
                + mean * self.settings.threshold_mean_weight as f32,
        )
    }

    fn analyze_frame(&mut self, events: &mut [OnsetEvent], found: &mut usize) {
        let window = self.window;
        self.real[..self.fft_size].fill(0.0);
        self.imaginary[..self.fft_size].fill(0.0);
        for index in 0..window {
            // The remainder is below `window`.
            self.real[index] = self.input_ring[(self.write + index) % window] * self.hann[index];
        }
        self.fft();

        let mut flux = 0.0f32;
        let mut low_flux = 0.0f32;
        let bands = self.last_bin - self.first_bin + 1;
        // reference_write < reference_frames, so the frame lies inside band_history.
        let oldest = self.reference_write * bands;
        for bin in self.first_bin..=self.last_bin {
            let band = bin - self.first_bin;
            let magnitude = sqrt_f32(
                self.real[bin] * self.real[bin] + self.imaginary[bin] * self.imaginary[bin],
            );
            let mut reference = 0.0f32;
            for frame in 0..self.reference_frames {
                reference = max_f32(reference, self.band_history[frame * bands + band]);
            }
            let increase = flux_increase(magnitude, reference);
            flux += increase;
            if bin <= self.low_last_bin {
                low_flux += increase;
            }
            self.band_history[oldest + band] = magnitude;
        }
        self.reference_write = (self.reference_write + 1) % self.reference_frames;

        let threshold = self.adaptive_threshold();
        let mut peak_index = 0;
        for index in 1..window {
            if self.input_ring[(self.write + index) % window]
                > self.input_ring[(self.write + peak_index) % window]
            {
                peak_index = index;
            }
        }
        let onset = self.next_sample - window as i64 + peak_index as i64;
        let refractory =
            ms_to_samples(self.settings.refractory_ms, self.settings.sample_rate) as i64;
        if flux >= threshold && (self.last_onset < 0 || onset - self.last_onset >= refractory) {
            if let Some(slot) = events.get_mut(*found) {
                let excess = max_f32(0.0, flux - threshold);
                let confidence = clamp_f32(
                    excess / max_f32(flux, 1.0e-12) + 0.25 * low_flux / max_f32(flux, 1.0e-12),
                    0.0,
                    1.0,
                );
                *slot = OnsetEvent {
                    epoch: self.epoch,
                    id: self.next_id,
                    onset_sample: onset,
                    decision_ready_sample: self.next_sample,
                    confidence,
                    provenance: EventProvenance::Detector,
                };
                *found += 1;
                self.next_id += 1;
                self.last_onset = onset;
            } else {
                self.dropped += 1;
            }
        }
        let capacity = self.settings.threshold_history_frames;
        self.last_flux = flux;
        self.flux_history[self.history_write] = flux;
        self.history_write = (self.history_write + 1) % capacity;
        self.history_count = (self.history_count + 1).min(capacity);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;
    use std::vec::Vec;

    pub(crate) fn detector() -> Box<StreamingDetector> {
        let mut slot = Box::<StreamingDetector>::new_uninit();
        crate::zeroed_in(&mut slot).initialize();
        // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    #[test]
    fn finds_clicks_once_each_and_refuses_what_it_cannot_hold() {
        let mut detector = detector();
        let mut events = [OnsetEvent::default(); 8];
        assert_eq!(
            detector.process(&[&[1.0; 64]], &mut events, DetectionSource::Stereo),
            0
        );
        assert_eq!(detector.prepare(&DetectorConfig::default()), Ok(()));
        let mut signal = vec![0.0f32; 48000];
        for start in [4800, 19200, 33600] {
            for (index, sample) in signal[start..start + 400].iter_mut().enumerate() {
                *sample =
                    0.8 * (-(index as f32) / 80.0).exp() * if index % 2 == 0 { 1.0 } else { -1.0 };
            }
        }
        let mut onsets = Vec::new();
        for block in signal.chunks(256) {
            let found = detector.process(&[block], &mut events, DetectionSource::Stereo);
            onsets.extend(events[..found].iter().map(|event| event.onset_sample));
        }
        assert_eq!(onsets.len(), 3);
        assert!(
            onsets
                .iter()
                .zip([4800, 19200, 33600])
                .all(|(&onset, start)| (onset - start).abs() < 960)
        );

        let wide = DetectorConfig {
            window_ms: 30.0,
            sample_rate: 192000.0,
            ..DetectorConfig::default()
        };
        assert_eq!(detector.prepare(&wide), Err(DetectorError::Unsupported));
        let slow = DetectorConfig {
            sample_rate: 4000.0,
            ..DetectorConfig::default()
        };
        assert_eq!(detector.prepare(&slow), Err(DetectorError::Invalid));
    }
}
