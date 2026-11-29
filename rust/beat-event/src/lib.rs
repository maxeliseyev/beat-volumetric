//! The event contract with beat-equalizer (docs/decisions/0002-rust-core.md,
//! "Контракт с beat-equalizer"), the Rust side of `src/dsp/Event.h`.
//!
//! `no_std` and no dependencies, so it can move to a repository of its own;
//! the only `unsafe` is the declaration of one libm function. Positions are
//! 64-bit samples of the input stream; the sample at which the decision became
//! ready is kept apart from the onset itself.
//!
//! The feature definition is here too: the spectral flux of a frame is the sum,
//! over the bins of the band, of [`flux_increase`] of the bin's magnitude after
//! a Hann window. What a bin is compared with (its reference) and the window,
//! hop and band are parameters of each detector, not of the contract.

#![no_std]
#![deny(unsafe_code)]

/// Magnitudes are multiplied by this before `log1p`, so quiet hits next to
/// loud ones still give a visible increase.
pub const FLUX_COMPRESSION: f32 = 1000.0;

#[allow(unsafe_code)] // Declares a libm function; calling it is safe.
mod libm {
    #[link(name = "m")]
    unsafe extern "C" {
        pub(crate) safe fn log1pf(x: f32) -> f32;
    }
}

/// `log1p(FLUX_COMPRESSION * magnitude)`: the compressed magnitude of a bin.
pub fn compressed_magnitude(magnitude: f32) -> f32 {
    libm::log1pf(FLUX_COMPRESSION * magnitude)
}

/// The flux of one bin: how much its compressed magnitude rose above the
/// reference, or 0 if it did not.
pub fn flux_increase(magnitude: f32, reference: f32) -> f32 {
    let increase = compressed_magnitude(magnitude) - compressed_magnitude(reference);
    // `std::max(0.0f, increase)`: a NaN increase gives 0.
    if 0.0 < increase { increase } else { 0.0 }
}

/// Who placed an event.
#[repr(u8)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum EventProvenance {
    #[default]
    Detector = 0,
    TemplateMatch = 1,
    Model = 2,
    User = 3,
}

/// One onset. `#[repr(C)]` with the layout of `beat::leveler::OnsetEvent`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct OnsetEvent {
    /// Changes on every transport break; events of different epochs are
    /// never on one time line.
    pub epoch: u64,
    /// Non-zero for a real event, unique within an epoch.
    pub id: u64,
    /// The first sample of the hit in the input stream.
    pub onset_sample: i64,
    /// The input sample at which the decision was ready.
    pub decision_ready_sample: i64,
    /// 0 to 1.
    pub confidence: f32,
    pub provenance: EventProvenance,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn flux_counts_only_rises() {
        assert_eq!(flux_increase(0.0, 0.0), 0.0);
        assert_eq!(flux_increase(0.001, 0.01), 0.0);
        let rise = flux_increase(0.01, 0.001);
        assert!((rise - (11.0f32.ln() - 2.0f32.ln())).abs() < 1.0e-6);
        assert_eq!(flux_increase(f32::NAN, 0.0), 0.0);
    }

    #[test]
    fn has_the_layout_of_the_cpp_event() {
        assert_eq!(core::mem::size_of::<OnsetEvent>(), 40);
        assert_eq!(core::mem::align_of::<OnsetEvent>(), 8);
        assert_eq!(core::mem::offset_of!(OnsetEvent, confidence), 32);
        assert_eq!(core::mem::offset_of!(OnsetEvent, provenance), 36);
        assert_eq!(OnsetEvent::default().provenance, EventProvenance::Detector);
    }
}
