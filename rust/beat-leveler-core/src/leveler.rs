//! Port of `src/dsp/StreamingLeveler.{h,cpp}` and the latency budget of
//! `src/dsp/Latency.h`.
//!
//! Causal beat leveler with a fixed lookahead. Detection and measurement happen
//! on the input timeline; the delay line keeps the corresponding attack in the
//! future long enough for its gain decision to be scheduled. One scalar gain
//! goes on every channel.

use beat_event::OnsetEvent;

use crate::analyzer::{AnalyzerError, StreamingAnalyzer};
use crate::delay_line::DelayLine;
use crate::detection_source::DetectionSource;
use crate::math::{clamp_f32, cos_f32, log10_f32, max_f32, max_f64, pow_f32, round_f64};
use crate::meter::HitMeasurement;
use crate::zeroed::Zeroable;

/// Gain schedules alive at once; a further hit replaces the oldest.
pub const LEVELER_SCHEDULES: usize = 64;
/// Gain decisions one `process` call reports.
pub const LEVELER_DECISIONS: usize = 32;
/// Measured hits the automatic target is the median of.
pub const LEVELER_TARGET_HISTORY: usize = 31;
/// Channels a leveler processes.
pub const LEVELER_CHANNELS: usize = 2;

const SILENCE_DB: f32 = -240.0;
const ATTACK_MS: f32 = 2.0;
/// `LatencyBudget { 4.0, 50.0, 2.0, rate }`: confirmation, measurement and
/// placement in ms.
const CONFIRMATION_MS: f64 = 4.0;
const MEASUREMENT_MS: f64 = 50.0;
const PLACEMENT_MS: f64 = 2.0;

/// The shape of the return to unity after the hold.
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum ReleaseCurve {
    #[default]
    Linear = 0,
    /// Raised-cosine knee: eases out of the plateau and into unity.
    Curved = 1,
}

impl ReleaseCurve {
    /// Anything unknown is [`ReleaseCurve::Linear`].
    pub fn from_raw(value: u32) -> Self {
        if value == 1 {
            Self::Curved
        } else {
            Self::Linear
        }
    }
}

/// Which way a hit may be moved.
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum LevelingMode {
    #[default]
    Both = 0,
    /// Only hits above the target are turned down.
    CutLoud = 1,
    /// Only hits below the target are turned up.
    LiftQuiet = 2,
}

impl LevelingMode {
    /// Anything unknown is [`LevelingMode::Both`].
    pub fn from_raw(value: u32) -> Self {
        match value {
            1 => Self::CutLoud,
            2 => Self::LiftQuiet,
            _ => Self::Both,
        }
    }
}

/// The same fields and defaults as `LevelerParameters` in C++.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct LevelerParameters {
    pub strength: f32,
    pub automatic_target: bool,
    pub target_dbfs: f32,
    pub mix: f32,
    pub max_boost_db: f32,
    pub max_cut_db: f32,
    /// How long the hit keeps its coefficient after the onset.
    pub hold_ms: f32,
    /// Length of the return to unity after the hold.
    pub release_ms: f32,
    pub release_curve: ReleaseCurve,
    pub mode: LevelingMode,
    pub source: DetectionSource,
    /// High-pass on what the detector and meter hear, 0-500 Hz (below 1 Hz: off).
    pub analysis_high_pass_hz: f32,
}

impl Default for LevelerParameters {
    fn default() -> Self {
        Self {
            strength: 0.5,
            automatic_target: true,
            target_dbfs: -12.0,
            mix: 1.0,
            max_boost_db: 6.0,
            max_cut_db: 12.0,
            hold_ms: 120.0,
            release_ms: 60.0,
            release_curve: ReleaseCurve::Curved,
            mode: LevelingMode::Both,
            source: DetectionSource::Stereo,
            analysis_high_pass_hz: 20.0,
        }
    }
}

/// What the leveler decided for one hit.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct GainDecision {
    pub onset_sample: i64,
    pub measured_db: f32,
    pub gain_db: f32,
    pub target_db: f32,
}

impl Default for GainDecision {
    fn default() -> Self {
        Self {
            onset_sample: -1,
            measured_db: SILENCE_DB,
            gain_db: 0.0,
            target_db: SILENCE_DB,
        }
    }
}

// SAFETY: an integer and floats.
unsafe impl Zeroable for GainDecision {}

/// Why `prepare` refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LevelerError {
    /// What C++ rejects too: a rate outside 8-192 kHz, not one or two channels.
    Invalid,
    /// Valid, but beyond the fixed storage.
    Unsupported,
}

impl From<AnalyzerError> for LevelerError {
    fn from(error: AnalyzerError) -> Self {
        match error {
            AnalyzerError::Invalid => Self::Invalid,
            AnalyzerError::Unsupported => Self::Unsupported,
        }
    }
}

#[derive(Clone, Copy)]
struct ScheduledGain {
    start: i64,
    onset: i64,
    hold_end: i64,
    end: i64,
    gain: f32,
    curve: ReleaseCurve,
    active: bool,
}

impl ScheduledGain {
    const IDLE: Self = Self {
        start: 0,
        onset: 0,
        hold_end: 0,
        end: 0,
        gain: 1.0,
        curve: ReleaseCurve::Linear,
        active: false,
    };
}

fn ms_to_samples(milliseconds: f64, sample_rate: f64) -> usize {
    // At least 1, so the cast is of a positive value.
    max_f64(1.0, round_f64(milliseconds * sample_rate / 1000.0)) as usize
}

fn to_db(amplitude: f32) -> f32 {
    // Not above the floor, NaN included.
    if amplitude.partial_cmp(&1.0e-12) != Some(core::cmp::Ordering::Greater) {
        return SILENCE_DB;
    }
    20.0 * log10_f32(amplitude)
}

fn to_linear(decibels: f32) -> f32 {
    pow_f32(10.0, decibels / 20.0)
}

/// The lookahead in samples: `LatencyBudget::requiredSamples` of C++.
pub fn leveler_latency_samples(sample_rate: f64) -> usize {
    let milliseconds = CONFIRMATION_MS + MEASUREMENT_MS + PLACEMENT_MS;
    (milliseconds * sample_rate / 1000.0 + 0.999999999) as i64 as usize
}

/// About 590 KB; create it in place with [`crate::zeroed_in`] and
/// [`StreamingLeveler::initialize`].
pub struct StreamingLeveler {
    channels: usize,
    rate: f64,
    latency: usize,
    attack_samples: usize,
    processed_samples: i64,
    analyzer: StreamingAnalyzer,
    delay_line: DelayLine,
    scheduled: [ScheduledGain; LEVELER_SCHEDULES],
    target_history: [f32; LEVELER_TARGET_HISTORY],
    target_scratch: [f32; LEVELER_TARGET_HISTORY],
    target_count: usize,
    target_write: usize,
    last_gain_db: f32,
    gain_decisions: [GainDecision; LEVELER_DECISIONS],
    gain_decision_count: usize,
    late: u64,
    dropped: u64,
}

// SAFETY: integers, floats, bools, a zeroable analyzer, delay line and
// decisions, and `ScheduledGain`, whose curve has the variant 0 `Linear`.
unsafe impl Zeroable for StreamingLeveler {}

impl StreamingLeveler {
    /// Puts a zero-filled leveler into the state of a new C++ one: not prepared.
    pub fn initialize(&mut self) {
        self.channels = 0;
        self.rate = 48000.0;
        self.latency = 0;
        self.attack_samples = 0;
        self.analyzer.initialize();
        self.scheduled = [ScheduledGain::IDLE; LEVELER_SCHEDULES];
        self.gain_decisions = [GainDecision::default(); LEVELER_DECISIONS];
        self.reset(0);
    }

    /// On an error nothing changes.
    pub fn prepare(&mut self, sample_rate: f64, channels: usize) -> Result<(), LevelerError> {
        if !(8000.0..=192000.0).contains(&sample_rate)
            || !(1..=LEVELER_CHANNELS).contains(&channels)
        {
            return Err(LevelerError::Invalid);
        }
        let latency = leveler_latency_samples(sample_rate);
        if latency + 1 > crate::delay_line::MAX_DELAY_SAMPLES {
            return Err(LevelerError::Unsupported);
        }
        self.analyzer.prepare(sample_rate, channels)?;
        if self.delay_line.prepare(channels, latency + 1).is_err()
            || self.delay_line.set_delay(latency).is_err()
        {
            return Err(LevelerError::Unsupported);
        }
        self.channels = channels;
        self.rate = sample_rate;
        self.latency = latency;
        self.attack_samples = ms_to_samples(f64::from(ATTACK_MS), sample_rate);
        self.reset(0);
        Ok(())
    }

    pub fn reset(&mut self, epoch: u64) {
        self.analyzer.reset(epoch);
        self.delay_line.reset();
        self.scheduled = [ScheduledGain::IDLE; LEVELER_SCHEDULES];
        self.target_history = [0.0; LEVELER_TARGET_HISTORY];
        self.target_scratch = [0.0; LEVELER_TARGET_HISTORY];
        self.target_count = 0;
        self.target_write = 0;
        self.processed_samples = 0;
        self.last_gain_db = 0.0;
        self.gain_decision_count = 0;
        self.late = 0;
        self.dropped = 0;
    }

    pub fn channel_count(&self) -> usize {
        self.channels
    }

    pub fn latency_samples(&self) -> usize {
        self.latency
    }

    pub fn last_gain_db(&self) -> f32 {
        self.last_gain_db
    }

    pub fn late_events(&self) -> u64 {
        self.late
    }

    pub fn dropped_schedules(&self) -> u64 {
        self.dropped
    }

    /// The decisions of the last `process` call.
    pub fn decisions(&self) -> &[GainDecision] {
        self.gain_decisions
            .get(..self.gain_decision_count)
            .unwrap_or(&[])
    }

    fn automatic_target(&mut self) -> f32 {
        let count = self.target_count;
        if count == 0 {
            return -12.0;
        }
        let scratch = &mut self.target_scratch[..count];
        scratch.copy_from_slice(&self.target_history[..count]);
        // The values are finite levels or +inf, never NaN, so this is the
        // element `std::nth_element` puts in the middle.
        let (_, middle, _) = scratch.select_nth_unstable_by(count / 2, f32::total_cmp);
        *middle
    }

    fn find_schedule_slot(&mut self) -> usize {
        if let Some(index) = self.scheduled.iter().position(|item| !item.active) {
            return index;
        }
        let mut oldest = 0;
        for index in 1..LEVELER_SCHEDULES {
            if self.scheduled[index].onset < self.scheduled[oldest].onset {
                oldest = index;
            }
        }
        self.dropped += 1;
        oldest
    }

    fn schedule(&mut self, measurement: &HitMeasurement, parameters: &LevelerParameters) {
        let measured = if measurement.weighted_rms > 1.0e-12 {
            measurement.weighted_rms
        } else {
            measurement.rms
        };
        let measured_db = to_db(measured);
        if measured_db <= SILENCE_DB {
            return;
        }

        let target = if parameters.automatic_target {
            self.automatic_target()
        } else {
            parameters.target_dbfs
        };
        let strength = clamp_f32(parameters.strength, 0.0, 1.0);
        let requested_db = (target - measured_db) * strength;
        let max_cut = if parameters.mode == LevelingMode::LiftQuiet {
            0.0
        } else {
            max_f32(0.0, parameters.max_cut_db)
        };
        let max_boost = if parameters.mode == LevelingMode::CutLoud {
            0.0
        } else {
            max_f32(0.0, parameters.max_boost_db)
        };
        let limited_db = clamp_f32(requested_db, -max_cut, max_boost);
        let slot = self.find_schedule_slot();
        let onset = measurement.event.onset_sample;
        let hold_length = ms_to_samples(
            f64::from(clamp_f32(parameters.hold_ms, 1.0, 2000.0)),
            self.rate,
        ) as i64;
        let release_length = ms_to_samples(
            f64::from(clamp_f32(parameters.release_ms, 1.0, 2000.0)),
            self.rate,
        ) as i64;
        self.scheduled[slot] = ScheduledGain {
            start: 0i64.max(onset - self.attack_samples as i64),
            onset,
            hold_end: onset + hold_length,
            end: onset + hold_length + release_length,
            gain: to_linear(limited_db),
            curve: parameters.release_curve,
            active: true,
        };
        self.last_gain_db = limited_db;
        if let Some(decision) = self.gain_decisions.get_mut(self.gain_decision_count) {
            *decision = GainDecision {
                onset_sample: onset,
                measured_db,
                gain_db: limited_db,
                target_db: target,
            };
            self.gain_decision_count += 1;
        }

        if parameters.automatic_target && measured_db > SILENCE_DB {
            self.target_history[self.target_write] = measured_db;
            self.target_write = (self.target_write + 1) % LEVELER_TARGET_HISTORY;
            self.target_count = (self.target_count + 1).min(LEVELER_TARGET_HISTORY);
        }
    }

    /// The gain of `item` at `source_sample` when, without it, the gain would
    /// be `beneath`: the attack ramps from there and the release returns to it.
    fn envelope(item: &ScheduledGain, source_sample: i64, beneath: f32) -> f32 {
        if source_sample < item.onset {
            let duration = 1i64.max(item.onset - item.start);
            let position = (source_sample - item.start) as f32 / duration as f32;
            return beneath + (item.gain - beneath) * clamp_f32(position, 0.0, 1.0);
        }
        if source_sample <= item.hold_end {
            return item.gain;
        }
        let duration = 1i64.max(item.end - item.hold_end);
        let position = (source_sample - item.hold_end) as f32 / duration as f32;
        let mut shaped = clamp_f32(position, 0.0, 1.0);
        if item.curve == ReleaseCurve::Curved {
            // C++ writes 3.14159265f, which rounds to this same float.
            shaped = 0.5 - 0.5 * cos_f32(core::f32::consts::PI * shaped);
        }
        item.gain + (beneath - item.gain) * shaped
    }

    fn gain_at(&mut self, source_sample: i64) -> f32 {
        let mut selected = None;
        let mut selected_onset = i64::MIN;
        for (index, item) in self.scheduled.iter_mut().enumerate() {
            if !item.active {
                continue;
            }
            if source_sample > item.end {
                item.active = false;
                continue;
            }
            if source_sample >= item.start && item.onset >= selected_onset {
                selected = Some(index);
                selected_onset = item.onset;
            }
        }
        let Some(selected) = selected else {
            return 1.0;
        };

        // A hit that arrives while an earlier one still holds its gain takes
        // over from that gain, not from unity, so the hand-over is continuous.
        // The refractory interval keeps hits further apart than an attack
        // ramp, so the earlier hit is past its attack and one level is enough.
        let mut beneath = None;
        let mut beneath_onset = i64::MIN;
        for (index, item) in self.scheduled.iter().enumerate() {
            if index != selected
                && item.active
                && source_sample >= item.start
                && item.onset >= beneath_onset
            {
                beneath = Some(index);
                beneath_onset = item.onset;
            }
        }
        let under = beneath
            .and_then(|index| self.scheduled.get(index))
            .map_or(1.0, |item| Self::envelope(item, source_sample, 1.0));
        self.scheduled
            .get(selected)
            .map_or(1.0, |item| Self::envelope(item, source_sample, under))
    }

    /// Levels one block of the prepared channels in place (further channels
    /// are left as they are). Events found go to the start of `events`, the
    /// completed measurements to `measurements`; returns how many measurements.
    /// `applied_gain`, when not empty, receives the gain of each output sample.
    /// Nothing before `prepare` or with fewer channels.
    pub fn process(
        &mut self,
        channels: &mut [&mut [f32]],
        parameters: &LevelerParameters,
        events: &mut [OnsetEvent],
        measurements: &mut [HitMeasurement],
        applied_gain: &mut [f32],
    ) -> usize {
        let used = self.channels;
        if used == 0 || channels.len() < used {
            return 0;
        }
        self.gain_decision_count = 0;
        let written = {
            let mut input: [&[f32]; LEVELER_CHANNELS] = [&[], &[]];
            for (slot, channel) in input.iter_mut().zip(channels.iter()).take(used) {
                *slot = channel;
            }
            self.analyzer.process(
                &input[..used],
                events,
                measurements,
                parameters.source,
                parameters.analysis_high_pass_hz,
            )
        };
        let latency = self.latency as i64;
        for measurement in measurements.iter().take(written) {
            let event = &measurement.event;
            if event.decision_ready_sample > event.onset_sample + latency {
                self.late += 1;
                continue;
            }
            self.schedule(measurement, parameters);
        }

        let block_start = self.processed_samples;
        let channels = &mut channels[..used];
        self.delay_line.process(channels);
        let samples = channels.first().map_or(0, |channel| channel.len());
        let mix = clamp_f32(parameters.mix, 0.0, 1.0);
        for sample in 0..samples {
            let source_sample = block_start + sample as i64 - latency;
            let gain = if source_sample >= 0 {
                self.gain_at(source_sample)
            } else {
                1.0
            };
            let wet_amount = mix * (gain - 1.0);
            for channel in channels.iter_mut() {
                if let Some(value) = channel.get_mut(sample) {
                    *value *= 1.0 + wet_amount;
                }
            }
            // The gain each output sample received, for display.
            if let Some(slot) = applied_gain.get_mut(sample) {
                *slot = 1.0 + wet_amount;
            }
        }
        self.processed_samples += samples as i64;
        written
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;
    use std::vec::Vec;

    fn leveler() -> Box<StreamingLeveler> {
        let mut slot = Box::<StreamingLeveler>::new_uninit();
        crate::zeroed_in(&mut slot).initialize();
        // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    /// Four 140 Hz hits at -24, -12, -30 and -6 dB, as `harness::makeSynthetic`.
    fn hits(rate: usize) -> Vec<f32> {
        let mut signal = vec![0.0f32; rate * 2];
        let length = (rate as f64 * 0.08).round() as usize;
        for (hit, level) in [-24.0f64, -12.0, -30.0, -6.0].into_iter().enumerate() {
            let onset = (rate as f64 * (0.1 + 0.4 * hit as f64)).round() as usize;
            let amplitude = 10f64.powf(level / 20.0);
            for index in 0..length {
                let time = index as f64 / rate as f64;
                let taper = 1.0 - index as f64 / (length - 1) as f64;
                signal[onset + index] = (amplitude
                    * (-time / 0.018).exp()
                    * taper
                    * (2.0 * core::f64::consts::PI * 140.0 * time).cos())
                    as f32;
            }
        }
        signal
    }

    fn render(input: &[f32], parameters: &LevelerParameters, block: usize) -> (Vec<f32>, usize) {
        let mut leveler = leveler();
        assert_eq!(leveler.prepare(48000.0, 1), Ok(()));
        let mut output = input.to_vec();
        let mut measured = 0;
        for chunk in output.chunks_mut(block) {
            let mut events = [OnsetEvent::default(); 8];
            let mut measurements = [HitMeasurement::default(); 8];
            measured += leveler.process(
                &mut [chunk],
                parameters,
                &mut events,
                &mut measurements,
                &mut [],
            );
        }
        (output, measured)
    }

    #[test]
    fn the_latency_matches_the_cpp_budget() {
        assert_eq!(leveler_latency_samples(48000.0), 2688);
        assert_eq!(leveler_latency_samples(44100.0), 2470);
        assert_eq!(leveler_latency_samples(192000.0), 10752);
    }

    #[test]
    fn unity_strength_only_delays() {
        let input = hits(48000);
        let parameters = LevelerParameters {
            strength: 0.0,
            automatic_target: false,
            ..LevelerParameters::default()
        };
        let (output, measured) = render(&input, &parameters, 127);
        assert_eq!(measured, 4);
        assert!(output[..2688].iter().all(|&value| value == 0.0));
        assert_eq!(&output[2688..], &input[..input.len() - 2688]);
    }

    #[test]
    fn the_result_does_not_depend_on_the_block_size() {
        let input = hits(48000);
        let parameters = LevelerParameters {
            strength: 1.0,
            automatic_target: false,
            release_curve: ReleaseCurve::Curved,
            ..LevelerParameters::default()
        };
        let (single, measured) = render(&input, &parameters, 1);
        assert_eq!(measured, 4);
        let (varied, _) = render(&input, &parameters, 511);
        assert_eq!(single, varied);
        assert_ne!(single[2688..], input[..input.len() - 2688]);
    }

    #[test]
    fn a_hit_within_the_hold_of_another_takes_over_its_gain_smoothly() {
        // Hits 400 ms apart at -24, -12, -30 and -6 dB, each held for 2 s:
        // every later hit arrives while the gain of the one before still holds.
        let input = hits(48000);
        let parameters = LevelerParameters {
            strength: 1.0,
            automatic_target: false,
            max_boost_db: 24.0,
            max_cut_db: 24.0,
            hold_ms: 2000.0,
            ..LevelerParameters::default()
        };
        let mut leveler = leveler();
        assert_eq!(leveler.prepare(48000.0, 1), Ok(()));
        let mut output = input.clone();
        let mut gain = vec![0.0f32; input.len()];
        let (mut lowest, mut highest) = (f32::MAX, f32::MIN);
        for (chunk, gains) in output.chunks_mut(256).zip(gain.chunks_mut(256)) {
            let mut events = [OnsetEvent::default(); 8];
            let mut measurements = [HitMeasurement::default(); 8];
            leveler.process(
                &mut [chunk],
                &parameters,
                &mut events,
                &mut measurements,
                gains,
            );
            for decision in leveler.decisions() {
                lowest = lowest.min(to_linear(decision.gain_db));
                highest = highest.max(to_linear(decision.gain_db));
            }
        }
        // The attack ramp (2 ms, 96 samples) is the steepest move allowed.
        let allowed = (highest - lowest) / 96.0 * 1.001;
        let steepest = gain
            .windows(2)
            .map(|pair| (pair[1] - pair[0]).abs())
            .fold(0.0f32, f32::max);
        assert!(highest - lowest > 1.0, "the hits must get different gains");
        assert!(
            steepest <= allowed,
            "gain jumps by {steepest}, allowed {allowed}"
        );
    }

    #[test]
    fn refuses_bad_rates_and_channels() {
        let mut leveler = leveler();
        assert_eq!(leveler.prepare(7999.0, 1), Err(LevelerError::Invalid));
        assert_eq!(leveler.prepare(48000.0, 3), Err(LevelerError::Invalid));
        assert_eq!(leveler.prepare(f64::NAN, 1), Err(LevelerError::Invalid));
        assert_eq!(leveler.latency_samples(), 0);
        let mut untouched = [0.5f32; 16];
        let parameters = LevelerParameters::default();
        leveler.process(
            &mut [&mut untouched],
            &parameters,
            &mut [],
            &mut [],
            &mut [],
        );
        assert_eq!(untouched, [0.5; 16]);
    }
}
