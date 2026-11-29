//! Port of `src/plugin/SnapshotBuffer.h`.
//!
//! Hands whole snapshots from one writer (the audio thread) to one reader (the
//! editor) without locks or waiting on either side. Triple buffering: the writer
//! fills a slot only it owns, then swaps it with the shared middle slot; the
//! reader swaps the middle slot with its own only when something new is there.
//! A slot is never written while the reader copies it, so a copy is always one
//! whole published snapshot, the newest at the time of the swap.
//!
//! In Rust code, [`SnapshotBuffer::split`] gives one [`SnapshotPublisher`] and
//! one [`SnapshotReader`] and the borrow checker keeps it at one of each. The C
//! ABI cannot carry that, so it uses the `unsafe` methods with the same rule
//! written down instead.

use core::cell::UnsafeCell;
use core::sync::atomic::{AtomicU32, Ordering};

use crate::zeroed::Zeroable;

const INDEX_MASK: u32 = 0x3;
const FRESH: u32 = 0x4;

/// Three slots of `T` shared by one writer and one reader.
///
/// Invariant: `back`, `middle & INDEX_MASK` and `front` are always the three
/// different indices 0, 1 and 2. Each swap exchanges two of them, so a slot
/// index is always below 3 and indexing `slots` cannot fail.
pub struct SnapshotBuffer<T> {
    slots: [UnsafeCell<T>; 3],
    /// Writer only.
    back: UnsafeCell<u32>,
    /// Shared: the slot between writer and reader, with `FRESH` set by publish.
    middle: AtomicU32,
    /// Reader only.
    front: UnsafeCell<u32>,
    /// Reader only.
    received: UnsafeCell<bool>,
}

// SAFETY: the writer touches only `back` and the slot it names, the reader only
// `front`, `received` and the slot `front` names; they meet only through the
// atomic `middle`. The acquire-release swaps order a slot's contents with its
// hand-over. The one-writer, one-reader rule is kept by `split` or, for the
// `unsafe` methods, by the caller.
unsafe impl<T: Send> Sync for SnapshotBuffer<T> {}

// SAFETY: `UnsafeCell<T>` of a zeroable `T`, `u32`, `AtomicU32` and `bool`.
// A zero-filled buffer is not ready for use until `initialize`.
unsafe impl<T: Zeroable> Zeroable for SnapshotBuffer<T> {}

impl<T: Copy> SnapshotBuffer<T> {
    /// A buffer with nothing published; `initial` only fills the slots.
    pub const fn new(initial: T) -> Self {
        Self {
            slots: [
                UnsafeCell::new(initial),
                UnsafeCell::new(initial),
                UnsafeCell::new(initial),
            ],
            back: UnsafeCell::new(0),
            middle: AtomicU32::new(1),
            front: UnsafeCell::new(2),
            received: UnsafeCell::new(false),
        }
    }

    /// Puts a zero-filled buffer (see [`crate::zeroed_in`]) into the state of
    /// [`SnapshotBuffer::new`]. The slot contents stay as they are: nothing
    /// reads a slot before the first publish.
    pub fn initialize(&mut self) {
        *self.back.get_mut() = 0;
        *self.middle.get_mut() = 1;
        *self.front.get_mut() = 2;
        *self.received.get_mut() = false;
    }

    /// One publisher and one reader that may live on different threads.
    pub fn split(&mut self) -> (SnapshotPublisher<'_, T>, SnapshotReader<'_, T>) {
        let shared: &Self = self;
        (
            SnapshotPublisher { buffer: shared },
            SnapshotReader { buffer: shared },
        )
    }

    /// Makes `value` the newest snapshot.
    ///
    /// # Safety
    ///
    /// Never called concurrently with itself (one writer).
    pub unsafe fn publish(&self, value: &T) {
        // SAFETY: only the writer touches `back`, and the caller guarantees one
        // writer. Slot `back` is neither the middle nor the reader's slot (type
        // invariant), so nobody else reads or writes it now.
        unsafe {
            let back = *self.back.get();
            *self.slots[back as usize].get() = *value;
            let previous = self.middle.swap(back | FRESH, Ordering::AcqRel);
            *self.back.get() = previous & INDEX_MASK;
        }
    }

    /// Copies the newest snapshot into `destination`. False until the first
    /// publish; afterwards it may be the snapshot already copied last time.
    ///
    /// # Safety
    ///
    /// Never called concurrently with itself (one reader).
    pub unsafe fn copy_latest(&self, destination: &mut T) -> bool {
        // SAFETY: only the reader touches `front` and `received`, and the caller
        // guarantees one reader. Slot `front` is not the writer's slot (type
        // invariant), so the writer does not touch it while it is copied.
        unsafe {
            if self.middle.load(Ordering::Relaxed) & FRESH != 0 {
                let previous = self.middle.swap(*self.front.get(), Ordering::AcqRel);
                *self.front.get() = previous & INDEX_MASK;
                *self.received.get() = true;
            }
            if !*self.received.get() {
                return false;
            }
            *destination = *self.slots[*self.front.get() as usize].get();
        }
        true
    }
}

/// The writing half of a split [`SnapshotBuffer`].
pub struct SnapshotPublisher<'a, T> {
    buffer: &'a SnapshotBuffer<T>,
}

impl<T: Copy> SnapshotPublisher<'_, T> {
    /// See [`SnapshotBuffer::publish`].
    pub fn publish(&mut self, value: &T) {
        // SAFETY: `split` makes one publisher, and `&mut self` keeps it from
        // publishing concurrently with itself.
        unsafe { self.buffer.publish(value) }
    }
}

/// The reading half of a split [`SnapshotBuffer`].
pub struct SnapshotReader<'a, T> {
    buffer: &'a SnapshotBuffer<T>,
}

impl<T: Copy> SnapshotReader<'_, T> {
    /// See [`SnapshotBuffer::copy_latest`].
    pub fn copy_latest(&mut self, destination: &mut T) -> bool {
        // SAFETY: `split` makes one reader, and `&mut self` keeps it from
        // copying concurrently with itself.
        unsafe { self.buffer.copy_latest(destination) }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::boxed::Box;
    use std::sync::atomic::AtomicBool;
    use std::thread;

    #[test]
    fn nothing_is_read_before_the_first_publish() {
        let mut buffer = SnapshotBuffer::new(0);
        let (_, mut reader) = buffer.split();
        let mut value = 7;
        assert!(!reader.copy_latest(&mut value));
        assert_eq!(value, 7);
    }

    #[test]
    fn the_reader_keeps_the_latest_until_the_next() {
        let mut buffer = SnapshotBuffer::new(0);
        let (mut publisher, mut reader) = buffer.split();
        let mut value = 0;
        publisher.publish(&1);
        publisher.publish(&2);
        assert!(reader.copy_latest(&mut value));
        assert_eq!(value, 2);
        assert!(reader.copy_latest(&mut value));
        assert_eq!(value, 2);
        publisher.publish(&3);
        assert!(reader.copy_latest(&mut value));
        assert_eq!(value, 3);
    }

    #[test]
    fn a_zero_filled_buffer_behaves_like_a_new_one() {
        let mut slot = Box::<SnapshotBuffer<u64>>::new_uninit();
        let buffer = crate::zeroed_in(&mut slot);
        buffer.initialize();
        let (mut publisher, mut reader) = buffer.split();
        let mut value = 0;
        assert!(!reader.copy_latest(&mut value));
        publisher.publish(&5);
        publisher.publish(&6);
        assert!(reader.copy_latest(&mut value));
        assert_eq!(value, 6);
    }

    // As large as a scope frame, so one copy takes long enough to overlap a publish.
    const WORDS: usize = core::mem::size_of::<crate::ScopeFrame>() / 8;

    #[derive(Clone, Copy)]
    struct Generation([u64; WORDS]);

    // SAFETY: an array of integers.
    unsafe impl Zeroable for Generation {}

    // Same as tests/test_snapshot_buffer.cpp: a copy holds one whole published
    // snapshot, never parts of two, and never goes back to an older one.
    #[test]
    fn a_copy_racing_the_writer_is_never_torn_and_never_goes_back() {
        let mut slot = Box::<SnapshotBuffer<Generation>>::new_uninit();
        let buffer = crate::zeroed_in(&mut slot);
        buffer.initialize();
        let (mut publisher, mut reader) = buffer.split();
        let stop = AtomicBool::new(false);

        let (torn, backwards) = thread::scope(|scope| {
            let copies = scope.spawn(|| {
                let mut frame = Box::new(Generation([0; WORDS]));
                let (mut torn, mut backwards, mut copies, mut last) = (0, 0, 0, 0);
                while copies < 100_000 {
                    if !reader.copy_latest(&mut frame) {
                        continue;
                    }
                    copies += 1;
                    let first = frame.0[0];
                    if frame.0.iter().any(|&value| value != first) {
                        torn += 1;
                    }
                    if first < last {
                        backwards += 1;
                    }
                    last = first;
                }
                stop.store(true, Ordering::Relaxed);
                (torn, backwards)
            });

            let mut building = Box::new(Generation([0; WORDS]));
            let mut generation = 1;
            while !stop.load(Ordering::Relaxed) {
                building.0.fill(generation);
                publisher.publish(&building);
                generation += 1;
            }
            copies.join().unwrap_or((-1, -1))
        });

        assert_eq!(torn, 0);
        assert_eq!(backwards, 0);
    }
}
