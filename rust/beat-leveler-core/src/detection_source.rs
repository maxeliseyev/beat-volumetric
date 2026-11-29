//! Port of `src/dsp/DetectionSource.h`.
//!
//! Which signal the detector and the level meter look at. The applied gain is
//! always one scalar on every channel; this only chooses what it is measured on.
//! It is the leveler's choice of channel, not part of the event contract.

use crate::math::{max_f64, sqrt_f64};

#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum DetectionSource {
    /// Power sum of both channels. An out-of-phase hit does not cancel.
    #[default]
    Stereo = 0,
    /// (L+R)/2. Picks out centred hits and ignores wide cymbals and room, but
    /// an out-of-phase hit cancels.
    Mid = 1,
    /// Louder channel at each sample.
    Peak = 2,
    /// One channel only, for a stereo source where only one side carries the hits.
    Left = 3,
    Right = 4,
}

impl DetectionSource {
    /// The source for a value from the C ABI; anything unknown is [`DetectionSource::Stereo`].
    pub fn from_raw(value: u32) -> Self {
        match value {
            1 => Self::Mid,
            2 => Self::Peak,
            3 => Self::Left,
            4 => Self::Right,
            _ => Self::Stereo,
        }
    }
}

/// Amplitude of one sample frame under `source`. `second` is unused for mono.
pub fn combine_channels(source: DetectionSource, channels: usize, first: f64, second: f64) -> f64 {
    if channels == 1 {
        return first.abs();
    }
    match source {
        DetectionSource::Mid => (0.5 * (first + second)).abs(),
        DetectionSource::Peak => max_f64(first.abs(), second.abs()),
        DetectionSource::Left => first.abs(),
        DetectionSource::Right => second.abs(),
        DetectionSource::Stereo => sqrt_f64(0.5 * (first * first + second * second)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_out_of_phase_hit_cancels_only_in_mid() {
        assert_eq!(combine_channels(DetectionSource::Stereo, 2, 0.5, -0.5), 0.5);
        assert_eq!(combine_channels(DetectionSource::Mid, 2, 0.5, -0.5), 0.0);
        assert_eq!(combine_channels(DetectionSource::Peak, 2, 0.25, -0.5), 0.5);
        assert_eq!(combine_channels(DetectionSource::Right, 2, 0.25, -0.5), 0.5);
        assert_eq!(combine_channels(DetectionSource::Mid, 1, -0.25, 0.9), 0.25);
    }
}
