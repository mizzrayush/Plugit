#pragma once
#include "plugit/core/ExecutionTape.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace plugit::core {

// Base handle for arbitrary heap snapshots (e.g., PolyContainer voice tape banks)
// retired alongside a CompiledExecutionTape and safely freed on the Message Thread.
struct RetiredResource {
    virtual ~RetiredResource() = default;
};

// Lock-free active tape publisher + Message-Thread epoch reclaimer (ADR-001).
// Audio Thread NEVER touches std::shared_ptr, mutexes, or delete.
class EpochReclaimer {
public:
    static_assert(std::atomic<CompiledExecutionTape*>::is_always_lock_free,
                  "Pointer atomics must be lock-free for real-time audio safety");
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "64-bit epoch atomics must be lock-free");

    EpochReclaimer() = default;
    ~EpochReclaimer() = default;

    EpochReclaimer(const EpochReclaimer&) = delete;
    EpochReclaimer& operator=(const EpochReclaimer&) = delete;

    // RAII guard used EXCLUSIVELY on the Audio Thread around executeSubBlock().
    class ScopedAudioReader {
    public:
        explicit ScopedAudioReader(EpochReclaimer& owner) noexcept
            : owner_(owner)
        {
            // Odd epoch marks Audio Thread as actively reading
            owner_.audioEpoch_.fetch_add(1, std::memory_order_seq_cst);
            tape_ = owner_.activeTape_.load(std::memory_order_acquire);
        }

        ~ScopedAudioReader() noexcept
        {
            // Even epoch marks Audio Thread as idle
            owner_.audioEpoch_.fetch_add(1, std::memory_order_seq_cst);
        }

        ScopedAudioReader(const ScopedAudioReader&) = delete;
        ScopedAudioReader& operator=(const ScopedAudioReader&) = delete;

        [[nodiscard]] CompiledExecutionTape* tape() const noexcept { return tape_; }

    private:
        EpochReclaimer& owner_;
        CompiledExecutionTape* tape_ = nullptr;
    };

    // Message Thread: Publish a newly compiled tape lock-free, optionally retiring removed nodes/resources.
    void publish(std::unique_ptr<CompiledExecutionTape> newTape,
                 std::vector<std::unique_ptr<NodeProcessor>> removedNodes = {},
                 std::vector<std::unique_ptr<RetiredResource>> retiredResources = {})
    {
        auto* raw = newTape.get();
        activeTape_.store(raw, std::memory_order_seq_cst);

        const uint64_t retireEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        if (ownedActive_ != nullptr || !removedNodes.empty() || !retiredResources.empty()) {
            retired_.push_back(RetiredEntry{
                std::move(ownedActive_),
                std::move(removedNodes),
                std::move(retiredResources),
                retireEpoch,
            });
        }
        ownedActive_ = std::move(newTape);
    }

    // Message Thread: Reclaim retired tapes once the audio epoch is clear.
    // Returns the number of tapes freed in this pass.
    size_t reclaim()
    {
        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        size_t freed = 0;

        auto it = retired_.begin();
        while (it != retired_.end()) {
            const bool wasIdleAtRetire = (it->retireEpoch & 1ULL) == 0ULL;
            const bool audioCompletedBlock = nowEpoch > it->retireEpoch;
            if (wasIdleAtRetire || audioCompletedBlock) {
                it = retired_.erase(it);
                ++freed;
            } else {
                ++it;
            }
        }
        return freed;
    }

    [[nodiscard]] size_t retiredCount() const noexcept { return retired_.size(); }
    [[nodiscard]] uint64_t currentEpoch() const noexcept
    {
        return audioEpoch_.load(std::memory_order_acquire);
    }

private:
    struct RetiredEntry {
        std::unique_ptr<CompiledExecutionTape> tape;
        std::vector<std::unique_ptr<NodeProcessor>> retiredNodes;
        std::vector<std::unique_ptr<RetiredResource>> retiredResources;
        uint64_t retireEpoch = 0;
    };

    std::atomic<CompiledExecutionTape*> activeTape_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};

    // Message-Thread-only state
    std::unique_ptr<CompiledExecutionTape> ownedActive_;
    std::vector<RetiredEntry> retired_;
};

} // namespace plugit::core
