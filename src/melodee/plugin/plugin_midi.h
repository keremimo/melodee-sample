// SPDX-License-Identifier: AGPL-3.0-only
// Proof of concept: the notes a plug-in plays (CLAP out events), on their way from the render threads to the MIDI
// thread, which takes them in as if a port had sent them ("Plugin"), so a track with that Track channel plays them.
// ponytail: one global queue, a slot per message; drops when full (256 waiting).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace melodee::plugin_midi {

struct Message { std::array<uint8_t, 3> bytes {}; uint64_t ns = 0; }; // ns: CLOCK_MONOTONIC of its frame

// Bounded many-writers / one-reader queue (Vyukov): the render threads write, the MIDI thread reads.
class Queue {
public:
    Queue() { for (size_t i = 0; i < Size; ++i) cells[i].seq.store(i, std::memory_order_relaxed); }
    bool push(const Message& m) {
        size_t at = tail.load(std::memory_order_relaxed);
        for (;;) {
            Cell& c = cells[at % Size];
            const size_t seq = c.seq.load(std::memory_order_acquire);
            const intptr_t diff = intptr_t(seq) - intptr_t(at);
            if (diff == 0) {
                if (tail.compare_exchange_weak(at, at + 1, std::memory_order_relaxed)) {
                    c.message = m;
                    c.seq.store(at + 1, std::memory_order_release);
                    waiting.store(true, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) return false; // full
            else at = tail.load(std::memory_order_relaxed);
        }
    }
    // The audio thread, after a block: whether anything came since it last asked (then it wakes the MIDI thread).
    bool came() { return waiting.exchange(false, std::memory_order_acq_rel); }
    bool pop(Message& m) {
        Cell& c = cells[head % Size];
        if (c.seq.load(std::memory_order_acquire) != head + 1) return false;
        m = c.message;
        c.seq.store(head + Size, std::memory_order_release);
        ++head;
        return true;
    }
private:
    static constexpr size_t Size = 256;
    struct Cell { std::atomic<size_t> seq {0}; Message message; };
    std::array<Cell, Size> cells;
    std::atomic<size_t> tail {0};
    std::atomic<bool> waiting {false};
    size_t head = 0; // the reader's own
};

inline Queue& queue() { static Queue q; return q; }

} // namespace melodee::plugin_midi
