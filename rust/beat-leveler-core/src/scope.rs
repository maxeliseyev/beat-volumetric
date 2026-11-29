//! Port of the audio-thread side of `src/plugin/HitScope.h`.
//!
//! Two bars of input and output, painted in place like a scroll-locked
//! oscilloscope. In stereo each lane holds left and right separately; in mono
//! it holds (L+R)/2, or one channel, in the first channel. [`ScopeWriter`] only
//! writes its own frame; the caller hands a finished frame to the editor
//! through a [`crate::SnapshotBuffer`] whenever a method says so.

use crate::math::{log10_f32, max_f32, max_f64, min_f32};
use crate::zeroed::Zeroable;

/// Columns across the picture.
pub const SCOPE_COLUMNS: usize = 512;
/// Bars across the picture when the host plays.
pub const SCOPE_BARS: i32 = 2;

/// Dry input samples kept for the output side: the latency plus one host block.
const RING_FRAMES: usize = 1 << 17;
/// The largest host block the ring holds on top of the latency.
const RING_BLOCK: usize = 1 << 16;
/// The longest latency [`ScopeWriter::prepare`] accepts.
pub const MAX_SCOPE_LATENCY: usize = RING_FRAMES - RING_BLOCK;
// The ring index is `position & (RING_FRAMES - 1)`.
const _: () = assert!(RING_FRAMES.is_power_of_two());

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct ScopeColumn {
    pub minimum: f32,
    pub maximum: f32,
    pub touched: bool,
}

/// Applied gain in dB over one column: the deepest cut and the largest lift.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct GainColumn {
    pub lowest_db: f32,
    pub highest_db: f32,
    pub touched: bool,
}

/// What each lane shows: left over right, or one line from both or one channel.
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum ScopeLanes {
    #[default]
    Mix = 0,
    Left = 1,
    Right = 2,
    Stereo = 3,
}

impl ScopeLanes {
    /// The lanes for a value from the C ABI; anything unknown is [`ScopeLanes::Mix`].
    pub fn from_raw(value: u32) -> Self {
        match value {
            1 => Self::Left,
            2 => Self::Right,
            3 => Self::Stereo,
            _ => Self::Mix,
        }
    }
}

/// The host transport for one block.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ScopeClock {
    pub musical: bool,
    pub playing: bool,
    pub ppq: f64,
    pub bpm: f64,
    pub quarters_per_bar: f64,
}

impl Default for ScopeClock {
    fn default() -> Self {
        Self {
            musical: false,
            playing: false,
            ppq: 0.0,
            bpm: 120.0,
            quarters_per_bar: 4.0,
        }
    }
}

/// One picture for the editor.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ScopeFrame {
    /// `[channel][column]`; channel 1 is used only when `stereo` is set.
    pub input: [[ScopeColumn; SCOPE_COLUMNS]; 2],
    pub output: [[ScopeColumn; SCOPE_COLUMNS]; 2],
    pub gain: [GainColumn; SCOPE_COLUMNS],
    pub write_column: i32,
    pub musical: bool,
    pub has_signal: bool,
    pub stereo: bool,
    pub span_seconds: f32,
}

// SAFETY: floats, bools and an `i32`, in arrays and plain structs.
unsafe impl Zeroable for ScopeFrame {}

impl ScopeFrame {
    /// Clears the frame in place; the same as a new `HitScope::Frame` in C++.
    fn clear(&mut self) {
        for lane in self.input.iter_mut().chain(self.output.iter_mut()) {
            lane.fill(ScopeColumn::default());
        }
        self.gain.fill(GainColumn::default());
        self.write_column = -1;
        self.musical = false;
        self.has_signal = false;
        self.stereo = false;
        self.span_seconds = 2.0;
    }
}

/// [`ScopeWriter::prepare`] refused the latency.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ScopeError {
    /// More than [`MAX_SCOPE_LATENCY`] samples.
    LatencyTooLong,
}

/// The audio-thread side of the scope: keeps the dry input until the matching
/// output arrives and paints both into its frame.
///
/// About a megabyte, mostly the dry ring; create it in place with
/// [`crate::zeroed_in`] and [`ScopeWriter::initialize`].
pub struct ScopeWriter {
    rate: f64,
    latency: i64,
    /// Interleaved left and right.
    ring: [f32; RING_FRAMES * 2],
    /// False until a successful `prepare`; the C++ version has an empty ring then.
    prepared: bool,
    write_column: i32,
    last_lanes: ScopeLanes,
    have_clock: bool,
    last_musical: bool,
    block_origin: i64,
    expected_ppq: f64,
    building: ScopeFrame,
}

// SAFETY: floats, integers, bools, a zeroable frame and `ScopeLanes`, whose
// variant `Mix` is 0.
unsafe impl Zeroable for ScopeWriter {}

impl ScopeWriter {
    /// Puts a zero-filled writer into the state of a new C++ `HitScope`:
    /// not prepared, empty frame.
    pub fn initialize(&mut self) {
        self.rate = 48000.0;
        self.latency = 0;
        self.prepared = false;
        self.last_lanes = ScopeLanes::Mix;
        self.last_musical = false;
        self.reset();
    }

    /// The frame to publish after a method that asks for it.
    pub fn frame(&self) -> &ScopeFrame {
        &self.building
    }

    /// Starts again at `sample_rate` with dry and wet `latency` samples apart.
    /// Afterwards [`ScopeWriter::frame`] is empty and should be published.
    pub fn prepare(&mut self, sample_rate: f64, latency: usize) -> Result<(), ScopeError> {
        if latency > MAX_SCOPE_LATENCY {
            self.prepared = false;
            self.reset();
            return Err(ScopeError::LatencyTooLong);
        }
        self.rate = if sample_rate > 0.0 {
            sample_rate
        } else {
            48000.0
        };
        // Below MAX_SCOPE_LATENCY, so it fits in i64.
        self.latency = latency as i64;
        self.prepared = true;
        self.reset();
        Ok(())
    }

    /// Clears the picture and the dry ring. Afterwards [`ScopeWriter::frame`]
    /// is empty and should be published: the editor may be copying while the
    /// host prepares, so the empty picture goes through the buffer like any other.
    pub fn reset(&mut self) {
        self.building.clear();
        self.write_column = -1;
        self.have_clock = false;
        self.block_origin = 0;
        self.expected_ppq = 0.0;
        if self.prepared {
            self.ring.fill(0.0);
        }
    }

    /// Keeps the dry input of one block, `right` absent on a mono track.
    pub fn note_dry(&mut self, left: &[f32], right: Option<&[f32]>, input_sample_start: i64) {
        if !self.prepared {
            return;
        }
        for (index, &first) in left.iter().enumerate() {
            let second = right
                .and_then(|right| right.get(index))
                .copied()
                .unwrap_or(first);
            let slot = ring_slot(input_sample_start.wrapping_add(index as i64));
            // `ring_slot` is below RING_FRAMES * 2 - 1.
            self.ring[slot] = first;
            self.ring[slot + 1] = second;
        }
    }

    /// Paints the output of one block against the dry input `latency` samples
    /// earlier. `gains` holds the applied gain per sample, if known. Returns
    /// true when [`ScopeWriter::frame`] should be published.
    pub fn note_wet(
        &mut self,
        left: &[f32],
        right: Option<&[f32]>,
        output_sample_start: i64,
        clock: &ScopeClock,
        gains: Option<&[f32]>,
        lanes: ScopeLanes,
    ) -> bool {
        if !self.prepared || left.is_empty() {
            return false;
        }
        if clock.musical && !clock.playing {
            self.finish(clock);
            return true;
        }

        // Switching between one and two channels per lane starts a new picture.
        let split = lanes == ScopeLanes::Stereo && right.is_some();
        let shown = if right.is_none() {
            ScopeLanes::Mix
        } else {
            lanes
        };
        if split != self.building.stereo || shown != self.last_lanes {
            self.clear_columns();
            self.building.stereo = split;
            self.last_lanes = shown;
        }
        self.follow_clock(output_sample_start, left.len(), clock);
        let has_gain = gains.is_some();
        for (index, &first) in left.iter().enumerate() {
            let output_index = output_sample_start.wrapping_add(index as i64);
            let source = output_index.wrapping_sub(self.latency);
            let (dry_left, dry_right) = if source >= 0 {
                let slot = ring_slot(source);
                (self.ring[slot], self.ring[slot + 1])
            } else {
                (0.0, 0.0)
            };
            let second = right
                .and_then(|right| right.get(index))
                .copied()
                .unwrap_or(first);
            let gain = gains
                .and_then(|gains| gains.get(index))
                .copied()
                .unwrap_or(0.0);
            let gain_db = if has_gain && gain > 1.0e-6 {
                20.0 * log10_f32(gain)
            } else {
                0.0
            };
            let column = self.column_for(output_index, clock);
            match (split, shown) {
                (true, _) => self.plot(
                    column,
                    [dry_left, dry_right],
                    [first, second],
                    2,
                    has_gain,
                    gain_db,
                ),
                (false, ScopeLanes::Left) => {
                    self.plot(column, [dry_left, 0.0], [first, 0.0], 1, has_gain, gain_db)
                }
                (false, ScopeLanes::Right) => self.plot(
                    column,
                    [dry_right, 0.0],
                    [second, 0.0],
                    1,
                    has_gain,
                    gain_db,
                ),
                (false, _) => self.plot(
                    column,
                    [0.5 * (dry_left + dry_right), 0.0],
                    [0.5 * (first + second), 0.0],
                    1,
                    has_gain,
                    gain_db,
                ),
            }
        }
        self.finish(clock);
        true
    }

    fn window_quarters(clock: &ScopeClock) -> f64 {
        f64::from(SCOPE_BARS) * max_f64(1.0, clock.quarters_per_bar)
    }

    /// Always below SCOPE_COLUMNS.
    fn column_for(&self, output_index: i64, clock: &ScopeClock) -> usize {
        let phase = if clock.musical && clock.bpm > 1.0 {
            let window = Self::window_quarters(clock);
            let ppq = clock.ppq
                + output_index.wrapping_sub(self.block_origin) as f64 * clock.bpm
                    / (60.0 * self.rate);
            let mut wrapped = ppq % window;
            if wrapped < 0.0 {
                wrapped += window;
            }
            if window > 0.0 { wrapped / window } else { 0.0 }
        } else {
            let window_samples = 2.0 * self.rate;
            let mut wrapped = output_index as f64 % window_samples;
            if wrapped < 0.0 {
                wrapped += window_samples;
            }
            wrapped / window_samples
        };
        // `as` saturates, and NaN becomes 0.
        let column = (phase * SCOPE_COLUMNS as f64) as i32;
        column.clamp(0, SCOPE_COLUMNS as i32 - 1) as usize
    }

    fn follow_clock(&mut self, output_sample_start: i64, sample_count: usize, clock: &ScopeClock) {
        if clock.musical && self.have_clock && self.last_musical {
            if (clock.ppq - self.expected_ppq).abs() > 1.0 {
                self.clear_columns();
            }
        } else if self.have_clock && clock.musical != self.last_musical {
            self.clear_columns();
        }
        self.block_origin = output_sample_start;
        self.expected_ppq = clock.ppq + sample_count as f64 * clock.bpm / (60.0 * self.rate);
        self.last_musical = clock.musical;
        self.have_clock = true;
    }

    fn clear_columns(&mut self) {
        for lane in self
            .building
            .input
            .iter_mut()
            .chain(self.building.output.iter_mut())
        {
            lane.fill(ScopeColumn::default());
        }
        self.building.gain.fill(GainColumn::default());
        self.building.has_signal = false;
        self.write_column = -1;
    }

    /// `column` < SCOPE_COLUMNS.
    fn reset_column(&mut self, column: usize) {
        for channel in 0..2 {
            self.building.input[channel][column] = ScopeColumn::default();
            self.building.output[channel][column] = ScopeColumn::default();
        }
        self.building.gain[column] = GainColumn::default();
    }

    /// `column` < SCOPE_COLUMNS, `channels` ≤ 2.
    fn plot(
        &mut self,
        column: usize,
        dry: [f32; 2],
        wet: [f32; 2],
        channels: usize,
        has_gain: bool,
        gain_db: f32,
    ) {
        // Below SCOPE_COLUMNS, so it fits in i32.
        let column_index = column as i32;
        if column_index != self.write_column {
            if self.write_column < 0 {
                self.reset_column(column);
            } else {
                let mut distance = column_index - self.write_column;
                if distance < 0 {
                    distance += SCOPE_COLUMNS as i32;
                }
                if distance > 64 {
                    self.clear_columns();
                } else {
                    for step in 1..=distance {
                        // Both terms are non-negative, and the remainder is below SCOPE_COLUMNS.
                        let next = (self.write_column + step) % SCOPE_COLUMNS as i32;
                        self.reset_column(next as usize);
                    }
                }
            }
            self.write_column = column_index;
        }

        for channel in 0..channels {
            accumulate(&mut self.building.input[channel][column], dry[channel]);
            accumulate(&mut self.building.output[channel][column], wet[channel]);
        }
        if has_gain {
            let slot = &mut self.building.gain[column];
            if !slot.touched {
                slot.lowest_db = gain_db;
                slot.highest_db = gain_db;
                slot.touched = true;
            } else {
                slot.lowest_db = min_f32(slot.lowest_db, gain_db);
                slot.highest_db = max_f32(slot.highest_db, gain_db);
            }
        }
        self.building.has_signal = true;
        self.building.write_column = column_index;
    }

    fn finish(&mut self, clock: &ScopeClock) {
        self.building.musical = clock.musical;
        self.building.span_seconds = if clock.musical && clock.bpm > 1.0 {
            (Self::window_quarters(clock) * 60.0 / clock.bpm) as f32
        } else {
            2.0
        };
    }
}

/// Index of the left sample of `position` in the interleaved ring; the right
/// one follows. Below `RING_FRAMES * 2 - 1` for any position.
fn ring_slot(position: i64) -> usize {
    (position as usize & (RING_FRAMES - 1)) * 2
}

fn accumulate(slot: &mut ScopeColumn, sample: f32) {
    if !slot.touched {
        slot.minimum = sample;
        slot.maximum = sample;
        slot.touched = true;
    } else {
        slot.minimum = min_f32(slot.minimum, sample);
        slot.maximum = max_f32(slot.maximum, sample);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::vec;

    fn writer() -> Box<ScopeWriter> {
        let mut slot = Box::<ScopeWriter>::new_uninit();
        crate::zeroed_in(&mut slot).initialize();
        // SAFETY: `zeroed_in` and `initialize` filled every byte of the slot.
        unsafe { slot.assume_init() }
    }

    #[test]
    fn a_new_writer_paints_nothing_until_prepared() {
        let mut scope = writer();
        assert_eq!(scope.frame().write_column, -1);
        assert_eq!(scope.frame().span_seconds, 2.0);
        let signal = [0.3f32; 64];
        scope.note_dry(&signal, None, 0);
        assert!(!scope.note_wet(
            &signal,
            None,
            0,
            &ScopeClock::default(),
            None,
            ScopeLanes::Mix
        ));
        assert!(!scope.frame().has_signal);
    }

    #[test]
    fn keeps_two_seconds_in_place() {
        let rate = 48000.0;
        let at = 24000usize;
        let mut dry = vec![0.0f32; 48000];
        let mut wet = dry.clone();
        dry[at] = 0.5;
        wet[at] = -0.25;
        let mut scope = writer();
        assert_eq!(scope.prepare(rate, 0), Ok(()));
        for (offset, (dry, wet)) in dry.chunks(256).zip(wet.chunks(256)).enumerate() {
            let position = (offset * 256) as i64;
            scope.note_dry(dry, None, position);
            assert!(scope.note_wet(
                wet,
                None,
                position,
                &ScopeClock::default(),
                None,
                ScopeLanes::Mix
            ));
        }
        let column = (at as f64 / (2.0 * rate) * SCOPE_COLUMNS as f64) as usize;
        assert_eq!(scope.frame().input[0][column].maximum, 0.5);
        assert_eq!(scope.frame().output[0][column].minimum, -0.25);
        assert!(scope.frame().has_signal);
    }

    #[test]
    fn refuses_a_latency_beyond_the_ring() {
        let mut scope = writer();
        assert_eq!(scope.prepare(48000.0, MAX_SCOPE_LATENCY), Ok(()));
        assert_eq!(
            scope.prepare(48000.0, MAX_SCOPE_LATENCY + 1),
            Err(ScopeError::LatencyTooLong)
        );
        let signal = [0.3f32; 64];
        assert!(!scope.note_wet(
            &signal,
            None,
            0,
            &ScopeClock::default(),
            None,
            ScopeLanes::Mix
        ));
    }
}
