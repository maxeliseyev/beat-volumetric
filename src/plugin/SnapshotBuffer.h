#pragma once

#include <array>
#include <atomic>
#include <cstddef>

// Hands whole snapshots from one writer (the audio thread) to one reader (the
// editor) without locks or waiting on either side. Triple buffering: the writer
// fills a slot only it owns, then swaps it with the shared middle slot; the
// reader swaps the middle slot with its own only when something new is there.
// A slot is never written while the reader copies it, so a copy is always one
// whole published snapshot, the newest at the time of the swap.
//
// publish() must not run concurrently with itself, nor copyLatest() with itself.
template <typename T>
class SnapshotBuffer
{
public:
    void publish(const T& value) noexcept
    {
        slots[back] = value;
        const auto previous = middle.exchange(back | fresh, std::memory_order_acq_rel);
        back = previous & indexMask;
    }

    // False until the first publish; afterwards the newest snapshot, which may
    // be the one already copied last time.
    bool copyLatest(T& destination) noexcept
    {
        if ((middle.load(std::memory_order_relaxed) & fresh) != 0)
        {
            const auto previous = middle.exchange(front, std::memory_order_acq_rel);
            front = previous & indexMask;
            received = true;
        }
        if (!received)
            return false;
        destination = slots[front];
        return true;
    }

private:
    static constexpr unsigned indexMask = 0x3u;
    static constexpr unsigned fresh = 0x4u;
    static_assert(std::atomic<unsigned>::is_always_lock_free);

    std::array<T, 3> slots {};
    // Writer only.
    unsigned back = 0;
    // Shared: the slot between writer and reader, with `fresh` set by publish.
    std::atomic<unsigned> middle { 1 };
    // Reader only.
    unsigned front = 2;
    bool received = false;
};
