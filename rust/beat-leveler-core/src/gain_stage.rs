//! Port of `src/dsp/GainStage.{h,cpp}`.
//!
//! A trim in dB for the whole signal, one scalar on every channel. A new target
//! glides in linearly over a fixed ramp so a moved knob does not click. The ramp
//! is counted in samples, so the result does not depend on the host block size.

use crate::math::{clamp_f32, max_f32, pow_f32, round_f64};

pub const DEFAULT_RAMP_MS: f32 = 20.0;

#[derive(Clone, Debug)]
pub struct GainStage {
    ramp_samples: usize,
    target_db: f32,
    target: f32,
    current: f32,
    step: f32,
    remaining: usize,
}

impl Default for GainStage {
    fn default() -> Self {
        Self::new()
    }
}

impl GainStage {
    pub const fn new() -> Self {
        Self {
            ramp_samples: 1,
            target_db: 0.0,
            target: 1.0,
            current: 1.0,
            step: 0.0,
            remaining: 0,
        }
    }

    /// A rate that is not positive counts as 48 kHz; a negative or NaN ramp as 0 ms.
    pub fn prepare(&mut self, sample_rate: f64, ramp_ms: f32) {
        let rate = if sample_rate > 0.0 {
            sample_rate
        } else {
            48000.0
        };
        // `as` saturates: an absurd ramp gives usize::MAX, not undefined behaviour.
        let samples = round_f64(rate * f64::from(max_f32(0.0, ramp_ms)) / 1000.0) as usize;
        self.ramp_samples = samples.max(1);
        self.reset(self.target_db);
    }

    /// Jump to a gain without a ramp, for prepare, reset and transport breaks.
    pub fn reset(&mut self, gain_db: f32) {
        self.target_db = gain_db;
        self.target = to_gain(gain_db);
        self.current = self.target;
        self.step = 0.0;
        self.remaining = 0;
    }

    pub fn current_gain(&self) -> f32 {
        self.current
    }

    /// Applies the gain in place; every channel holds the same number of samples.
    pub fn process(&mut self, channels: &mut [&mut [f32]], target_db: f32) {
        if target_db != self.target_db {
            self.target_db = target_db;
            self.target = to_gain(target_db);
            self.remaining = self.ramp_samples;
            self.step = (self.target - self.current) / self.ramp_samples as f32;
        }

        if self.remaining == 0 && self.current == 1.0 {
            return;
        }

        let sample_count = channels.first().map_or(0, |channel| channel.len());
        for index in 0..sample_count {
            if self.remaining > 0 {
                self.remaining -= 1;
                self.current = if self.remaining == 0 {
                    self.target
                } else {
                    self.current + self.step
                };
            }
            for channel in channels.iter_mut() {
                if let Some(sample) = channel.get_mut(index) {
                    *sample *= self.current;
                }
            }
        }
    }
}

fn to_gain(decibels: f32) -> f32 {
    if !decibels.is_finite() {
        return 1.0;
    }
    pow_f32(10.0, clamp_f32(decibels, -96.0, 48.0) / 20.0)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reaches_the_target_after_the_ramp_and_keeps_unity_exact() {
        let mut stage = GainStage::new();
        stage.prepare(48000.0, DEFAULT_RAMP_MS);
        let mut left = [0.5f32; 2000];
        stage.process(&mut [&mut left], 0.0);
        assert!(left.iter().all(|&value| value == 0.5));

        let mut block = [1.0f32; 960];
        stage.process(&mut [&mut block], -6.0);
        assert_eq!(block[959], to_gain(-6.0));
        assert!(block.windows(2).all(|pair| pair[1] <= pair[0]));
        assert_eq!(stage.current_gain(), to_gain(-6.0));
    }

    #[test]
    fn a_target_that_is_not_finite_means_unity() {
        assert_eq!(to_gain(f32::NAN), 1.0);
        assert_eq!(to_gain(f32::NEG_INFINITY), 1.0);
        assert_eq!(to_gain(-200.0), to_gain(-96.0));
    }
}
