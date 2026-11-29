//! Port of `src/dsp/StreamingAnalyzer.{h,cpp}`.
//!
//! The analysis half of the leveler: the analysis high-pass, the detector and
//! the level meter on the input timeline. The audio passes through untouched;
//! the C ABI copies it to the output, as the C++ passthrough does.

use beat_event::OnsetEvent;

use crate::analysis_filter::AnalysisFilter;
use crate::detection_source::DetectionSource;
use crate::detector::{DetectorConfig, DetectorError, StreamingDetector};
use crate::meter::{HitLevelMeter, HitMeasurement, MeterConfig, MeterError};
use crate::zeroed::Zeroable;

/// The analysis signal is built in chunks of this many samples, so any host
/// block size works without allocation.
pub const ANALYZER_CHUNK: usize = 256;
/// Channels an analyzer hears.
pub const ANALYZER_CHANNELS: usize = 2;

/// Why `prepare` refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AnalyzerError {
    /// What C++ rejects too: not one or two channels, or a rate the detector refuses.
    Invalid,
    /// Valid, but beyond the fixed storage of the detector or the meter.
    Unsupported,
}

impl From<DetectorError> for AnalyzerError {
    fn from(error: DetectorError) -> Self {
        match error {
            DetectorError::Invalid => Self::Invalid,
            DetectorError::Unsupported => Self::Unsupported,
        }
    }
}

impl From<MeterError> for AnalyzerError {
    fn from(error: MeterError) -> Self {
        match error {
            MeterError::Invalid => Self::Invalid,
            MeterError::Unsupported => Self::Unsupported,
        }
    }
}

/// About 330 KB; create it in place with [`crate::zeroed_in`] and
/// [`StreamingAnalyzer::initialize`].
pub struct StreamingAnalyzer {
    /// 0 before `prepare`.
    channels: usize,
    detector: StreamingDetector,
    meter: HitLevelMeter,
    filter: AnalysisFilter,
    filtered: [[f32; ANALYZER_CHUNK]; ANALYZER_CHANNELS],
}

// SAFETY: an integer, zeroable detector and meter, the filter's floats and
// bool, and arrays of floats.
unsafe impl Zeroable for StreamingAnalyzer {}

impl StreamingAnalyzer {
    /// Puts a zero-filled analyzer into the state of a new C++ one: not prepared.
    pub fn initialize(&mut self) {
        self.channels = 0;
        self.detector.initialize();
        self.meter.initialize();
        self.filter = AnalysisFilter::new();
    }

    /// Prepares the detector, the meter (a history of four detector windows,
    /// at least 8192 samples) and the filter. On an error nothing changes.
    pub fn prepare(&mut self, sample_rate: f64, channels: usize) -> Result<(), AnalyzerError> {
        if !(1..=ANALYZER_CHANNELS).contains(&channels) {
            return Err(AnalyzerError::Invalid);
        }
        let detector_config = DetectorConfig {
            sample_rate,
            ..DetectorConfig::default()
        };
        self.detector.prepare(&detector_config)?;
        let meter_config = MeterConfig {
            sample_rate,
            history_samples: 8192usize.max(self.detector.window_samples() * 4),
            ..MeterConfig::default()
        };
        self.meter.prepare(&meter_config)?;
        self.filter.prepare(sample_rate);
        self.channels = channels;
        Ok(())
    }

    pub fn reset(&mut self, epoch: u64) {
        self.detector.reset(epoch);
        self.meter.reset();
        self.filter.reset();
    }

    pub fn channel_count(&self) -> usize {
        self.channels
    }

    pub fn detector(&self) -> &StreamingDetector {
        &self.detector
    }

    /// Hears one block of the prepared channels (further channels of `input`
    /// are ignored). Writes the events it found to the start of `events` and
    /// the completed measurements to `measurements`; returns how many
    /// measurements. Nothing before `prepare` or with fewer channels.
    pub fn process(
        &mut self,
        input: &[&[f32]],
        events: &mut [OnsetEvent],
        measurements: &mut [HitMeasurement],
        source: DetectionSource,
        analysis_high_pass_hz: f32,
    ) -> usize {
        let channels = self.channels;
        if channels == 0 || input.len() < channels {
            return 0;
        }
        self.filter.set_cutoff(analysis_high_pass_hz);
        let samples = input[0].len();
        let mut event_count = 0;
        let mut measurement_count = 0;
        let mut offset = 0;
        while offset < samples {
            let count = ANALYZER_CHUNK.min(samples - offset);
            let mut raw: [&[f32]; ANALYZER_CHANNELS] = [&[], &[]];
            for (channel, slot) in raw.iter_mut().enumerate().take(channels) {
                *slot = input[channel].get(offset..offset + count).unwrap_or(&[]);
            }
            // The filter works in place on a copy, as C++ filters into its own buffers.
            {
                let [first, second] = &mut self.filtered;
                let mut analysis: [&mut [f32]; ANALYZER_CHANNELS] =
                    [&mut first[..count], &mut second[..count]];
                for (destination, source) in analysis.iter_mut().zip(&raw).take(channels) {
                    if destination.len() == source.len() {
                        destination.copy_from_slice(source);
                    }
                }
                self.filter.process(&mut analysis[..channels]);
            }
            let analysed: [&[f32]; ANALYZER_CHANNELS] =
                [&self.filtered[0][..count], &self.filtered[1][..count]];
            let found = self.detector.process(
                &analysed[..channels],
                events.get_mut(event_count..).unwrap_or(&mut []),
                source,
            );
            measurement_count += self.meter.process(
                &raw[..channels],
                Some(&analysed[..channels]),
                events.get(event_count..event_count + found).unwrap_or(&[]),
                measurements.get_mut(measurement_count..).unwrap_or(&mut []),
                source,
            );
            event_count += found;
            offset += count;
        }
        measurement_count
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;

    fn analyzer() -> Box<StreamingAnalyzer> {
        let mut slot = Box::<StreamingAnalyzer>::new_uninit();
        crate::zeroed_in(&mut slot).initialize();
        // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    #[test]
    fn finds_and_measures_a_hit_in_any_block_size() {
        let mut signal = vec![0.0f32; 48000];
        for (index, sample) in signal[12000..16000].iter_mut().enumerate() {
            let time = index as f32 / 48000.0;
            *sample =
                0.5 * (2.0 * core::f32::consts::PI * 180.0 * time).sin() * (-time / 0.02).exp();
        }
        for block in [1usize, 64, 1000, 48000] {
            let mut analyzer = analyzer();
            assert_eq!(analyzer.prepare(48000.0, 1), Ok(()));
            let mut found = 0;
            let mut measured = 0;
            for chunk in signal.chunks(block) {
                let mut events = [OnsetEvent::default(); 8];
                let mut measurements = [HitMeasurement::default(); 8];
                measured += analyzer.process(
                    &[chunk],
                    &mut events,
                    &mut measurements,
                    DetectionSource::Stereo,
                    20.0,
                );
                found += events.iter().filter(|event| event.id != 0).count();
            }
            assert_eq!((found, measured), (1, 1), "block {block}");
        }
    }

    #[test]
    fn refuses_bad_channels_and_rates() {
        let mut analyzer = analyzer();
        assert_eq!(analyzer.prepare(48000.0, 0), Err(AnalyzerError::Invalid));
        assert_eq!(analyzer.prepare(48000.0, 3), Err(AnalyzerError::Invalid));
        assert_eq!(analyzer.prepare(4000.0, 1), Err(AnalyzerError::Invalid));
        assert_eq!(analyzer.channel_count(), 0);
        assert_eq!(analyzer.prepare(192000.0, 2), Ok(()));
    }
}
