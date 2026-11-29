//! Port of `src/plugin/HitTelemetry.h`.
//!
//! Bounded hit decisions for the editor. The audio thread overwrites the oldest
//! slot; a torn read can drop or mix one visual point and does not affect audio.

use core::sync::atomic::{AtomicI64, AtomicU32, Ordering};

/// Decisions kept; a seventeenth overwrites the oldest.
pub const HIT_TELEMETRY_SLOTS: usize = 16;

/// One hit decision as the editor sees it.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct HitSample {
    pub onset_sample: i64,
    pub measured_db: f32,
    pub gain_db: f32,
    pub target_db: f32,
}

impl Default for HitSample {
    fn default() -> Self {
        Self {
            onset_sample: -1,
            measured_db: -240.0,
            gain_db: 0.0,
            target_db: -240.0,
        }
    }
}

struct Slot {
    /// Negative: empty. Stored last with release, so a reader that sees it
    /// also sees the values written before it.
    onset: AtomicI64,
    measured_bits: AtomicU32,
    gain_bits: AtomicU32,
    target_bits: AtomicU32,
}

impl Slot {
    const fn empty() -> Self {
        Self {
            onset: AtomicI64::new(-1),
            measured_bits: AtomicU32::new(0),
            gain_bits: AtomicU32::new(0),
            target_bits: AtomicU32::new(0),
        }
    }
}

/// A ring of the last [`HIT_TELEMETRY_SLOTS`] decisions. All methods take
/// `&self`: one thread may push while another copies.
pub struct HitTelemetry {
    slots: [Slot; HIT_TELEMETRY_SLOTS],
    write: AtomicU32,
}

impl Default for HitTelemetry {
    fn default() -> Self {
        Self::new()
    }
}

impl HitTelemetry {
    pub const fn new() -> Self {
        Self {
            slots: [const { Slot::empty() }; HIT_TELEMETRY_SLOTS],
            write: AtomicU32::new(0),
        }
    }

    pub fn clear(&self) {
        for slot in &self.slots {
            slot.measured_bits.store(0, Ordering::Relaxed);
            slot.gain_bits.store(0, Ordering::Relaxed);
            slot.target_bits.store(0, Ordering::Relaxed);
            slot.onset.store(-1, Ordering::Relaxed);
        }
        self.write.store(0, Ordering::Relaxed);
    }

    pub fn push(&self, onset_sample: i64, measured_db: f32, gain_db: f32, target_db: f32) {
        // The modulo keeps the index below the slot count. 2^32 is a multiple
        // of 16, so the ring stays in order when `write` wraps.
        let index = self.write.fetch_add(1, Ordering::Relaxed) as usize % HIT_TELEMETRY_SLOTS;
        let slot = &self.slots[index];
        slot.measured_bits
            .store(measured_db.to_bits(), Ordering::Relaxed);
        slot.gain_bits.store(gain_db.to_bits(), Ordering::Relaxed);
        slot.target_bits
            .store(target_db.to_bits(), Ordering::Relaxed);
        slot.onset.store(onset_sample, Ordering::Release);
    }

    /// Copies the filled slots in slot order, at most `destination.len()`;
    /// returns how many.
    pub fn copy(&self, destination: &mut [HitSample]) -> usize {
        let mut written = 0;
        for (slot, target) in self
            .slots
            .iter()
            .filter_map(|slot| {
                let onset = slot.onset.load(Ordering::Acquire);
                (onset >= 0).then_some((slot, onset))
            })
            .zip(destination.iter_mut())
        {
            let (slot, onset) = slot;
            *target = HitSample {
                onset_sample: onset,
                measured_db: f32::from_bits(slot.measured_bits.load(Ordering::Relaxed)),
                gain_db: f32::from_bits(slot.gain_bits.load(Ordering::Relaxed)),
                target_db: f32::from_bits(slot.target_bits.load(Ordering::Relaxed)),
            };
            written += 1;
        }
        written
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn keeps_the_last_sixteen_and_respects_the_capacity() {
        let telemetry = HitTelemetry::new();
        let mut copied = [HitSample::default(); 32];
        assert_eq!(telemetry.copy(&mut copied), 0);

        for hit in 0..20 {
            telemetry.push(hit * 100, -10.0, hit as f32, -12.0);
        }
        assert_eq!(telemetry.copy(&mut copied), HIT_TELEMETRY_SLOTS);
        // Slots 0..4 hold hits 16..19, slots 4..16 hold hits 4..15.
        assert_eq!(copied[0].onset_sample, 1600);
        assert_eq!(copied[3].gain_db, 19.0);
        assert_eq!(copied[4].onset_sample, 400);
        assert_eq!(telemetry.copy(&mut copied[..3]), 3);

        telemetry.clear();
        assert_eq!(telemetry.copy(&mut copied), 0);
    }
}
