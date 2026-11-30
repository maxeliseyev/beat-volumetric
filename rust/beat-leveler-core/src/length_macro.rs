//! Port of `src/dsp/LengthMacro.h`.
//!
//! One Length control in place of separate Hold and Release. Length 0 keeps
//! the corrected level on the attack only (30 ms), 1 on the whole hit and its
//! early tail (300 ms). Hold is spread logarithmically so each step of the
//! knob is heard about as much as the next; Release follows at half of Hold,
//! so a tail still loud at the end of Hold glides back instead of jumping up.
//! The default 0.602 gives 120 ms Hold and 60 ms Release.

use crate::math::{clamp_f32, pow_f32};

pub const SHORTEST_HOLD_MS: f32 = 30.0;
pub const LONGEST_HOLD_MS: f32 = 300.0;
pub const RELEASE_RATIO: f32 = 0.5;
pub const DEFAULT_LENGTH: f32 = 0.60206;

/// Hold in ms for a Length from 0 to 1; outside is clamped, NaN and infinity
/// give the default.
pub fn hold_ms(length: f32) -> f32 {
    let amount = if length.is_finite() {
        clamp_f32(length, 0.0, 1.0)
    } else {
        DEFAULT_LENGTH
    };
    SHORTEST_HOLD_MS * pow_f32(LONGEST_HOLD_MS / SHORTEST_HOLD_MS, amount)
}

/// Release in ms for a Length from 0 to 1.
pub fn release_ms(length: f32) -> f32 {
    hold_ms(length) * RELEASE_RATIO
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn spans_the_range_and_keeps_the_old_defaults() {
        assert_eq!(hold_ms(0.0), SHORTEST_HOLD_MS);
        assert!((hold_ms(1.0) - LONGEST_HOLD_MS).abs() < 1.0e-3);
        assert!((hold_ms(DEFAULT_LENGTH) - 120.0).abs() < 0.01);
        assert!((release_ms(DEFAULT_LENGTH) - 60.0).abs() < 0.01);
        assert_eq!(hold_ms(-1.0), hold_ms(0.0));
        assert_eq!(hold_ms(f32::NAN), hold_ms(DEFAULT_LENGTH));
        assert_eq!(hold_ms(f32::INFINITY), hold_ms(DEFAULT_LENGTH));
    }
}
