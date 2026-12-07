#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::core::datit {

// Wait-free shared table backing store for `shared data` declarations.
// Allocates memory once per PolyContainer/Patch node and shares across up to 16 voices.
class SharedTableSlot {
public:
    void ensureAllocated(uint32_t capacity)
    {
        std::lock_guard<std::mutex> lock(swapMutex_);
        const uint32_t safeCap = std::max<uint32_t>(4u, capacity);
        if (activeStorage_ && activeStorage_->size() == safeCap)
            return;
        auto next = std::make_shared<std::vector<float>>(safeCap, 0.0f);
        publishLocked(std::move(next));
    }

    void publishBuffer(std::vector<float> newSamples)
    {
        std::lock_guard<std::mutex> lock(swapMutex_);
        if (newSamples.empty())
            newSamples.assign(4u, 0.0f);
        const uint32_t targetCap = activeSize_.load(std::memory_order_relaxed);
        if (targetCap > 0 && newSamples.size() != targetCap) {
            newSamples.resize(targetCap, 0.0f);
        }
        auto next = std::make_shared<std::vector<float>>(std::move(newSamples));
        publishLocked(std::move(next));
    }

    void zeroFill() noexcept
    {
        float* ptr = writablePtr();
        const uint32_t cap = size();
        if (ptr && cap > 0)
            std::fill_n(ptr, cap, 0.0f);
    }

    [[nodiscard]] const float* readPtr() const noexcept
    {
        return activePtr_.load(std::memory_order_acquire);
    }

    [[nodiscard]] float* writablePtr() noexcept
    {
        return activePtr_.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint32_t size() const noexcept
    {
        return activeSize_.load(std::memory_order_acquire);
    }

    [[nodiscard]] double readWrapped(int64_t idx) const noexcept
    {
        const float* p = readPtr();
        const int64_t cap = static_cast<int64_t>(size());
        if (!p || cap <= 0) return 0.0;
        int64_t w = idx % cap;
        if (w < 0) w += cap;
        return static_cast<double>(p[w]);
    }

    void writeAtIndex(int64_t idx, double val) noexcept
    {
        float* p = writablePtr();
        const int64_t cap = static_cast<int64_t>(size());
        if (!p || idx < 0 || idx >= cap) return;
        p[idx] = std::isfinite(val) ? static_cast<float>(val) : 0.0f;
    }

    [[nodiscard]] double lookupNormalized(double phase) const noexcept
    {
        const float* p = readPtr();
        const uint32_t cap = size();
        if (!p || cap == 0) return 0.0;
        double ph = std::fmod(phase, 1.0);
        if (ph < 0.0) ph += 1.0;
        const double fIdx = ph * static_cast<double>(cap);
        const uint32_t i0 = static_cast<uint32_t>(fIdx) % cap;
        const uint32_t i1 = (i0 + 1u) % cap;
        const double frac = fIdx - std::floor(fIdx);
        return static_cast<double>(p[i0]) + (static_cast<double>(p[i1]) - static_cast<double>(p[i0])) * frac;
    }

private:
    void publishLocked(std::shared_ptr<std::vector<float>> next)
    {
        if (activeStorage_) {
            if (retired_.size() >= 8)
                retired_.erase(retired_.begin());
            retired_.push_back(std::move(activeStorage_));
        }
        activeStorage_ = std::move(next);
        activeSize_.store(static_cast<uint32_t>(activeStorage_->size()), std::memory_order_release);
        activePtr_.store(activeStorage_->data(), std::memory_order_release);
    }

    std::mutex swapMutex_;
    std::shared_ptr<std::vector<float>> activeStorage_;
    std::vector<std::shared_ptr<std::vector<float>>> retired_;
    std::atomic<float*> activePtr_{nullptr};
    std::atomic<uint32_t> activeSize_{0};
};

// Container-scoped repository mapping `shared data` table names to a single SharedTableSlot.
class SharedDataBank {
public:
    std::shared_ptr<SharedTableSlot> getOrCreate(const std::string& name, uint32_t capacity)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& slot = slots_[name];
        if (!slot)
            slot = std::make_shared<SharedTableSlot>();
        slot->ensureAllocated(capacity);
        return slot;
    }

    [[nodiscard]] std::shared_ptr<SharedTableSlot> find(const std::string& name) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = slots_.find(name);
        return (it != slots_.end()) ? it->second : nullptr;
    }

    void clearAll()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [k, slot] : slots_) {
            if (slot) slot->zeroFill();
        }
    }

    [[nodiscard]] size_t slotCount() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return slots_.size();
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<SharedTableSlot>> slots_;
};

} // namespace plugit::core::datit
