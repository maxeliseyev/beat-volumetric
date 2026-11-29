//! Port of `src/dsp/AnalysisFilter.{h,cpp}`.
//!
//! Second-order Butterworth high-pass for the analysis path only: the detector
//! and the level meter hear the filtered signal, the output audio never does.
//! A cutoff below 1 Hz bypasses the filter. Changing the cutoff recomputes the
//! coefficients without allocation; the state carries over.

use core::f64::consts::{PI, SQRT_2};

use crate::math::{clamp_f32, cos_f64, sin_f64};

pub const ANALYSIS_FILTER_MAXIMUM_HZ: f32 = 500.0;
pub const ANALYSIS_FILTER_DEFAULT_HZ: f32 = 20.0;
/// Channels filtered; further channels are left as they are.
const CHANNELS: usize = 2;

#[derive(Clone, Debug)]
pub struct AnalysisFilter {
    rate: f64,
    cutoff_hz: f32,
    bypass: bool,
    b0: f64,
    b1: f64,
    b2: f64,
    a1: f64,
    a2: f64,
    z1: [f64; CHANNELS],
    z2: [f64; CHANNELS],
}

impl Default for AnalysisFilter {
    fn default() -> Self {
        Self::new()
    }
}

impl AnalysisFilter {
    /// Like a new C++ filter: 20 Hz, but pass-through coefficients until `prepare`.
    pub const fn new() -> Self {
        Self {
            rate: 48000.0,
            cutoff_hz: ANALYSIS_FILTER_DEFAULT_HZ,
            bypass: false,
            b0: 1.0,
            b1: 0.0,
            b2: 0.0,
            a1: 0.0,
            a2: 0.0,
            z1: [0.0; CHANNELS],
            z2: [0.0; CHANNELS],
        }
    }

    /// A rate that is not positive counts as 48 kHz.
    pub fn prepare(&mut self, sample_rate: f64) {
        self.rate = if sample_rate > 0.0 {
            sample_rate
        } else {
            48000.0
        };
        self.update();
        self.reset();
    }

    pub fn reset(&mut self) {
        self.z1 = [0.0; CHANNELS];
        self.z2 = [0.0; CHANNELS];
    }

    /// 0 to [`ANALYSIS_FILTER_MAXIMUM_HZ`]; NaN and infinity give the default.
    pub fn set_cutoff(&mut self, hz: f32) {
        let next = if hz.is_finite() {
            clamp_f32(hz, 0.0, ANALYSIS_FILTER_MAXIMUM_HZ)
        } else {
            ANALYSIS_FILTER_DEFAULT_HZ
        };
        if next == self.cutoff_hz {
            return;
        }
        self.cutoff_hz = next;
        self.update();
    }

    pub fn cutoff(&self) -> f32 {
        self.cutoff_hz
    }

    pub fn bypassed(&self) -> bool {
        self.bypass
    }

    fn update(&mut self) {
        self.bypass = self.cutoff_hz < 1.0;
        if self.bypass {
            return;
        }
        // RBJ high-pass with Q = 1/sqrt(2): maximally flat Butterworth.
        let omega = 2.0 * PI * f64::from(self.cutoff_hz) / self.rate;
        let cosine = cos_f64(omega);
        let alpha = sin_f64(omega) / SQRT_2;
        let a0 = 1.0 + alpha;
        self.b0 = (1.0 + cosine) * 0.5 / a0;
        self.b1 = -(1.0 + cosine) / a0;
        self.b2 = self.b0;
        self.a1 = -2.0 * cosine / a0;
        self.a2 = (1.0 - alpha) / a0;
    }

    /// Filters the first two channels in place.
    pub fn process(&mut self, channels: &mut [&mut [f32]]) {
        if self.bypass {
            return;
        }
        for ((samples, z1), z2) in channels.iter_mut().zip(&mut self.z1).zip(&mut self.z2) {
            let (mut s1, mut s2) = (*z1, *z2);
            for sample in samples.iter_mut() {
                // The same expressions as C++, which is built with
                // -ffp-contract=off so it does not fuse them into FMA either.
                let x = f64::from(*sample);
                let y = self.b0 * x + s1;
                s1 = self.b1 * x - self.a1 * y + s2;
                s2 = self.b2 * x - self.a2 * y;
                *sample = y as f32;
            }
            *z1 = s1;
            *z2 = s2;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::vec::Vec;

    #[test]
    fn removes_dc_and_bypasses_below_one_hz() {
        let mut filter = AnalysisFilter::new();
        filter.prepare(48000.0);
        let mut dc = [1.0f32; 48000];
        filter.process(&mut [&mut dc]);
        assert!(dc[47999].abs() < 1.0e-4);

        filter.set_cutoff(0.5);
        assert!(filter.bypassed());
        let mut signal: Vec<f32> = (0..64).map(|index| index as f32).collect();
        filter.process(&mut [&mut signal]);
        assert!(
            signal
                .iter()
                .enumerate()
                .all(|(index, &value)| value == index as f32)
        );

        filter.set_cutoff(f32::NAN);
        assert_eq!(filter.cutoff(), ANALYSIS_FILTER_DEFAULT_HZ);
        filter.set_cutoff(900.0);
        assert_eq!(filter.cutoff(), ANALYSIS_FILTER_MAXIMUM_HZ);
    }
}
