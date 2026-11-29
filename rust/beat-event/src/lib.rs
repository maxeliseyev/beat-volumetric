//! The event contract with beat-equalizer (docs/decisions/0002-rust-core.md,
//! "Контракт с beat-equalizer"), the Rust side of `src/dsp/Event.h`.
//!
//! `no_std`, no dependencies and no `unsafe`, so it can move to a repository of
//! its own. Positions are 64-bit samples of the input stream; the sample at
//! which the decision became ready is kept apart from the onset itself.
//!
//! The spectral-flux definition joins this crate with the detector (step 4 in
//! docs/plan.md).

#![no_std]
#![forbid(unsafe_code)]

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
    fn has_the_layout_of_the_cpp_event() {
        assert_eq!(core::mem::size_of::<OnsetEvent>(), 40);
        assert_eq!(core::mem::align_of::<OnsetEvent>(), 8);
        assert_eq!(core::mem::offset_of!(OnsetEvent, confidence), 32);
        assert_eq!(core::mem::offset_of!(OnsetEvent, provenance), 36);
        assert_eq!(OnsetEvent::default().provenance, EventProvenance::Detector);
    }
}
