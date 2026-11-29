//! Math that `core` does not have. It goes through the system libm, like the
//! C++ build, so both give the same bits (decision 0002, "Тест-оракул").
//!
//! C++ semantics of `std::min`/`std::max` are kept on purpose: they differ from
//! `f32::min`/`f32::max` for NaN and signed zero.

#[link(name = "m")]
unsafe extern "C" {
    safe fn sqrt(x: f64) -> f64;
    safe fn log10f(x: f32) -> f32;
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
    }
}
