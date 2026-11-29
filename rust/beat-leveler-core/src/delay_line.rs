//! Port of `src/dsp/DelayLine.{h,cpp}`.
//!
//! A fixed delay for one or two channels. The storage is a constant
//! [`MAX_DELAY_SAMPLES`] + 1 frames, enough for the 56 ms lookahead far beyond
//! 192 kHz; `prepare` only chooses how much of it is used, as C++ allocates.

use crate::zeroed::Zeroable;

/// The longest delay `prepare` accepts.
pub const MAX_DELAY_SAMPLES: usize = (1 << 15) - 1;
/// Channels a delay line can hold.
pub const DELAY_LINE_CHANNELS: usize = 2;
const STORAGE_FRAMES: usize = MAX_DELAY_SAMPLES + 1;

/// Why the delay line refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DelayLineError {
    /// Not one or two channels.
    Channels,
    /// More than the prepared or the supported maximum.
    TooLong,
}

/// 256 KB; create it in place with [`crate::zeroed_in`], which gives the state
/// of a new C++ delay line (no channels, no delay).
pub struct DelayLine {
    channels: usize,
    /// Prepared maximum + 1; 0 before `prepare`.
    capacity: usize,
    delay: usize,
    write_position: usize,
    /// Channel `c` uses `storage[c * capacity..(c + 1) * capacity]`.
    storage: [f32; DELAY_LINE_CHANNELS * STORAGE_FRAMES],
}

// SAFETY: integers and an array of floats; all zero is the unprepared state.
unsafe impl Zeroable for DelayLine {}

impl DelayLine {
    pub fn prepare(
        &mut self,
        channels: usize,
        max_delay_samples: usize,
    ) -> Result<(), DelayLineError> {
        if channels == 0 || channels > DELAY_LINE_CHANNELS {
            return Err(DelayLineError::Channels);
        }
        if max_delay_samples > MAX_DELAY_SAMPLES {
            return Err(DelayLineError::TooLong);
        }
        self.channels = channels;
        self.capacity = max_delay_samples + 1;
        self.delay = 0;
        self.reset();
        Ok(())
    }

    /// Below the prepared capacity; otherwise refused and the delay is kept.
    pub fn set_delay(&mut self, delay_samples: usize) -> Result<(), DelayLineError> {
        if delay_samples >= self.capacity {
            return Err(DelayLineError::TooLong);
        }
        self.delay = delay_samples;
        Ok(())
    }

    pub fn reset(&mut self) {
        // Only the prepared part, like C++, so a reset costs no more than there.
        let used = self.channels * self.capacity;
        if let Some(storage) = self.storage.get_mut(..used) {
            storage.fill(0.0);
        }
        self.write_position = 0;
    }

    pub fn delay_samples(&self) -> usize {
        self.delay
    }

    pub fn channel_count(&self) -> usize {
        self.channels
    }

    /// Delays the prepared channels of `channels` in place; nothing before `prepare`.
    pub fn process(&mut self, channels: &mut [&mut [f32]]) {
        if self.channels == 0 || channels.len() < self.channels {
            return;
        }
        let capacity = self.capacity;
        let sample_count = channels.first().map_or(0, |channel| channel.len());
        for sample in 0..sample_count {
            // `delay` < `capacity` and `write_position` < `capacity`, so the
            // sum does not wrap and both positions are below `capacity`.
            let read_position = (self.write_position + capacity - self.delay) % capacity;
            for (channel, samples) in channels.iter_mut().take(self.channels).enumerate() {
                // channel * capacity + position < DELAY_LINE_CHANNELS * STORAGE_FRAMES.
                let base = channel * capacity;
                let delayed = self.storage[base + read_position];
                let Some(slot) = samples.get_mut(sample) else {
                    continue;
                };
                let current = *slot;
                self.storage[base + self.write_position] = current;
                *slot = if self.delay == 0 { current } else { delayed };
            }
            self.write_position = (self.write_position + 1) % capacity;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;

    fn line() -> Box<DelayLine> {
        let mut slot = Box::<DelayLine>::new_uninit();
        crate::zeroed_in(&mut slot);
        // SAFETY: `zeroed_in` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    #[test]
    fn delays_an_impulse_by_exactly_the_delay() {
        let mut delay = line();
        assert_eq!(delay.prepare(2, 2688), Ok(()));
        assert_eq!(delay.set_delay(2688), Ok(()));
        let mut left = vec![0.0f32; 6000];
        let mut right = vec![0.0f32; 6000];
        left[10] = 1.0;
        right[11] = -1.0;
        for (left, right) in left.chunks_mut(127).zip(right.chunks_mut(127)) {
            delay.process(&mut [left, right]);
        }
        assert_eq!(left.iter().position(|&value| value == 1.0), Some(2698));
        assert_eq!(right.iter().position(|&value| value == -1.0), Some(2699));
    }

    #[test]
    fn refuses_what_it_cannot_hold() {
        let mut delay = line();
        assert_eq!(delay.prepare(0, 10), Err(DelayLineError::Channels));
        assert_eq!(delay.prepare(3, 10), Err(DelayLineError::Channels));
        assert_eq!(
            delay.prepare(1, MAX_DELAY_SAMPLES + 1),
            Err(DelayLineError::TooLong)
        );
        assert_eq!(delay.prepare(1, 10), Ok(()));
        assert_eq!(delay.set_delay(11), Err(DelayLineError::TooLong));
        assert_eq!(delay.set_delay(10), Ok(()));
        let mut untouched = [0.5f32; 4];
        let mut unprepared = line();
        unprepared.process(&mut [&mut untouched]);
        assert_eq!(untouched, [0.5; 4]);
    }
}
