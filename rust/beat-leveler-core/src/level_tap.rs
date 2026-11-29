//! Port of `src/plugin/LevelTap.h`.
//!
//! Peak and RMS of up to two channels for the editor meters. The audio thread
//! accumulates into atomics without allocation or locks; the editor takes the
//! values and resets them. A reading that races a block may split that block
//! between two frames, which changes a picture and never the audio.

use core::sync::atomic::{AtomicU32, AtomicU64, AtomicUsize, Ordering};

use crate::math::{max_f64, sqrt_f64};

/// Channels a tap measures; further channels are ignored.
pub const LEVEL_TAP_CHANNELS: usize = 2;

/// What the editor gets from [`LevelTap::take`].
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct LevelReading {
    pub peak: [f32; LEVEL_TAP_CHANNELS],
    pub rms: [f32; LEVEL_TAP_CHANNELS],
    pub channels: usize,
    /// False when nothing was noted since the last take.
    pub fresh: bool,
}

/// Peak and energy since the last [`LevelTap::take`]. All methods take `&self`:
/// one thread may note while another takes.
pub struct LevelTap {
    /// `f32` bits.
    peaks: [AtomicU32; LEVEL_TAP_CHANNELS],
    /// `f64` bits.
    energies: [AtomicU64; LEVEL_TAP_CHANNELS],
    samples: AtomicU64,
    channels_seen: AtomicUsize,
}

impl Default for LevelTap {
    fn default() -> Self {
        Self::new()
    }
}

impl LevelTap {
    pub const fn new() -> Self {
        Self {
            peaks: [AtomicU32::new(0), AtomicU32::new(0)],
            energies: [AtomicU64::new(0), AtomicU64::new(0)],
            samples: AtomicU64::new(0),
            channels_seen: AtomicUsize::new(0),
        }
    }

    pub fn reset(&self) {
        for (peak, energy) in self.peaks.iter().zip(&self.energies) {
            peak.store(0.0f32.to_bits(), Ordering::Relaxed);
            energy.store(0.0f64.to_bits(), Ordering::Relaxed);
        }
        self.samples.store(0, Ordering::Relaxed);
    }

    /// Notes one block. Every channel holds the same number of samples.
    pub fn note(&self, channels: &[&[f32]]) {
        let used = channels.len().min(LEVEL_TAP_CHANNELS);
        let sample_count = channels.first().map_or(0, |channel| channel.len());
        if used == 0 || sample_count == 0 {
            return;
        }
        for ((data, peak_slot), energy_slot) in channels
            .iter()
            .take(used)
            .zip(&self.peaks)
            .zip(&self.energies)
        {
            let mut peak = 0.0f32;
            let mut energy = 0.0f64;
            for &value in data.iter() {
                let magnitude = value.abs();
                if magnitude > peak {
                    peak = magnitude;
                }
                energy += f64::from(value) * f64::from(value);
            }
            raise_to(peak_slot, peak);
            add_to(energy_slot, energy);
        }
        self.channels_seen.store(used, Ordering::Relaxed);
        self.samples
            .fetch_add(sample_count as u64, Ordering::Relaxed);
    }

    /// Takes everything since the last take and starts again from zero.
    pub fn take(&self) -> LevelReading {
        let mut reading = LevelReading::default();
        let count = self.samples.swap(0, Ordering::Relaxed);
        reading.channels = self.channels_seen.load(Ordering::Relaxed);
        reading.fresh = count > 0;
        for (channel, (peak, energy)) in self.peaks.iter().zip(&self.energies).enumerate() {
            let peak = f32::from_bits(peak.swap(0.0f32.to_bits(), Ordering::Relaxed));
            let energy = f64::from_bits(energy.swap(0.0f64.to_bits(), Ordering::Relaxed));
            let rms = if count > 0 {
                sqrt_f64(max_f64(0.0, energy) / count as f64) as f32
            } else {
                0.0
            };
            // `channel` < LEVEL_TAP_CHANNELS: it enumerates arrays of that length.
            reading.peak[channel] = peak;
            reading.rms[channel] = rms;
        }
        reading
    }
}

fn raise_to(target: &AtomicU32, value: f32) {
    let mut current = target.load(Ordering::Relaxed);
    while value > f32::from_bits(current) {
        match target.compare_exchange_weak(
            current,
            value.to_bits(),
            Ordering::Relaxed,
            Ordering::Relaxed,
        ) {
            Ok(_) => break,
            Err(actual) => current = actual,
        }
    }
}

fn add_to(target: &AtomicU64, value: f64) {
    let mut current = target.load(Ordering::Relaxed);
    loop {
        let sum = f64::from_bits(current) + value;
        match target.compare_exchange_weak(
            current,
            sum.to_bits(),
            Ordering::Relaxed,
            Ordering::Relaxed,
        ) {
            Ok(_) => break,
            Err(actual) => current = actual,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::vec;

    #[test]
    fn reports_peak_and_rms_per_channel_and_resets_on_read() {
        let tap = LevelTap::new();
        let left = vec![0.5f32; 480];
        let mut right = vec![0.0f32; 480];
        right[100] = -0.9;
        tap.note(&[&left[..100], &right[..100]]);
        tap.note(&[&left[100..], &right[100..]]);

        let reading = tap.take();
        assert!(reading.fresh);
        assert_eq!(reading.channels, 2);
        assert_eq!(reading.peak, [0.5, 0.9]);
        assert!((reading.rms[0] - 0.5).abs() < 1.0e-6);
        assert!((reading.rms[1] - (0.81f32 / 480.0).sqrt()).abs() < 1.0e-6);

        let empty = tap.take();
        assert!(!empty.fresh);
        assert_eq!(empty.peak[0], 0.0);
        assert_eq!(empty.rms[1], 0.0);
    }

    #[test]
    fn ignores_channels_beyond_two_and_empty_blocks() {
        let tap = LevelTap::new();
        let block = [0.25f32; 8];
        tap.note(&[]);
        tap.note(&[&block[..0]]);
        assert!(!tap.take().fresh);
        tap.note(&[&block, &block, &[1.0; 8]]);
        let reading = tap.take();
        assert_eq!(reading.channels, 2);
        assert_eq!(reading.peak, [0.25, 0.25]);
    }
}
