//! Math that `core` does not have. It goes through the system libm, like the
//! C++ build, so both give the same bits (decision 0002, "Тест-оракул").
//!
//! C++ semantics of `std::min`, `std::max` and `std::clamp` are kept on
//! purpose: they differ from `f32::min`, `f32::max` and `f32::clamp` for NaN
//! and signed zero.

#[link(name = "m")]
unsafe extern "C" {
    safe fn sqrt(x: f64) -> f64;
    safe fn log10f(x: f32) -> f32;
    safe fn powf(x: f32, y: f32) -> f32;
    safe fn cos(x: f64) -> f64;
    safe fn cosf(x: f32) -> f32;
    safe fn sin(x: f64) -> f64;
    safe fn round(x: f64) -> f64;
    safe fn floor(x: f64) -> f64;
    safe fn ceil(x: f64) -> f64;
    safe fn sqrtf(x: f32) -> f32;
}

pub(crate) fn floor_f64(x: f64) -> f64 {
    floor(x)
}

pub(crate) fn ceil_f64(x: f64) -> f64 {
    ceil(x)
}

/// `std::sqrt(float)`.
pub(crate) fn sqrt_f32(x: f32) -> f32 {
    sqrtf(x)
}

pub(crate) fn pow_f32(x: f32, y: f32) -> f32 {
    powf(x, y)
}

pub(crate) fn cos_f64(x: f64) -> f64 {
    cos(x)
}

/// `std::cos(float)`.
pub(crate) fn cos_f32(x: f32) -> f32 {
    cosf(x)
}

pub(crate) fn sin_f64(x: f64) -> f64 {
    sin(x)
}

/// `std::round`/`std::lround`: halves away from zero.
pub(crate) fn round_f64(x: f64) -> f64 {
    round(x)
}

/// `std::clamp(value, low, high)`: `low` if below it, `high` if above it,
/// otherwise `value` (so NaN stays NaN).
pub(crate) fn clamp_f32(value: f32, low: f32, high: f32) -> f32 {
    if value < low {
        low
    } else if high < value {
        high
    } else {
        value
    }
}

pub(crate) fn sqrt_f64(x: f64) -> f64 {
    sqrt(x)
}

pub(crate) fn log10_f32(x: f32) -> f32 {
    log10f(x)
}

/// `std::min(a, b)`: `b` only when it is strictly smaller.
pub(crate) fn min_f32(a: f32, b: f32) -> f32 {
    if b < a { b } else { a }
}

/// `std::max(a, b)`: `b` only when it is strictly larger.
pub(crate) fn max_f32(a: f32, b: f32) -> f32 {
    if a < b { b } else { a }
}

/// `std::max(a, b)` for doubles.
pub(crate) fn max_f64(a: f64, b: f64) -> f64 {
    if a < b { b } else { a }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn keeps_the_cpp_order_for_nan_and_signed_zero() {
        assert!(max_f64(0.0, f64::NAN) == 0.0);
        assert!(max_f32(f32::NAN, 1.0).is_nan());
        assert!(min_f32(0.0, -0.0).is_sign_positive());
        assert!(max_f32(-0.0, 0.0).is_sign_negative());
        assert_eq!(sqrt_f64(2.25), 1.5);
        assert_eq!(log10_f32(100.0), 2.0);
        assert!(clamp_f32(f32::NAN, 0.0, 1.0).is_nan());
        assert_eq!(clamp_f32(-2.0, 0.0, 1.0), 0.0);
        assert_eq!(clamp_f32(2.0, 0.0, 1.0), 1.0);
        assert_eq!(round_f64(2.5), 3.0);
        assert_eq!(round_f64(-2.5), -3.0);
    }
}
