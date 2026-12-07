# ADR-001: Lock-Free Execution Tape Swap via Atomic Raw Pointer & Epoch Reclamation

- **Status:** Accepted
- **Date:** 2026-11-27
- **Supersedes:** `std::atomic_store(std::shared_ptr<CompiledExecutionTape>)` draft in `plugit.txt`

## Context
Rewiring cables or adding nodes recompiles the DSP graph on the Message Thread into a new `CompiledExecutionTape`. The Audio Thread (`processBlock()`) must pick up the new tape immediately without mutexes, blocking, or heap operations.

The initial draft in `plugit.txt` proposed `std::atomic_store` on `std::shared_ptr<CompiledExecutionTape>`. That approach fails real-time safety:
1. `std::atomic_store(std::shared_ptr*)` is deprecated in C++20.
2. `std::atomic<std::shared_ptr<T>>` is **not lock-free** on MSVC/major STL implementations (typically guarded by an internal spinlock/mutex bucket).
3. If the Message Thread swaps out a tape while the Audio Thread holds the last `shared_ptr` copy, the Audio Thread decrements the refcount to zero and invokes `delete` inside `processBlock()`.

## Decision
1. **Atomic Raw Pointer Publish:** `PlugitAudioProcessor` holds `std::atomic<CompiledExecutionTape*> activeTape_{nullptr}` (verified via `static_assert(std::atomic<CompiledExecutionTape*>::is_always_lock_free)`).
2. **Audio Thread Reader Epoch:** At `processBlock()` entry, the Audio Thread increments `std::atomic<uint64_t> audioEpoch_` to an odd number (`fetch_add(1, acq_rel)`), loads `activeTape_.load(std::memory_order_acquire)`, executes all sub-blocks, and increments `audioEpoch_` to an even number (`fetch_add(1, release)`).
3. **Message Thread Ownership & Reclamation:** The Message Thread exclusively owns all `std::unique_ptr<CompiledExecutionTape>` allocations. When a new tape is published, the previous `unique_ptr` is pushed to `retiredTapes_` tagged with the observed `audioEpoch_` snapshot. A Message Thread `juce::Timer` deletes retired tapes only after `audioEpoch_` advances to a subsequent even epoch (or confirms idle).

## Consequences
- **Positive:** 100% lock-free, wait-free read path on Audio Thread; zero chance of `delete` inside `processBlock()`.
- **Negative:** Retired tapes sit in memory briefly (one timer tick, ~16–50 ms) until reclaimed—acceptable for graph edits.
