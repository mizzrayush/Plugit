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
// Publishes a single atomic TableView* descriptor so {data, size} are never torn.
class SharedTableSlot {
public:
    struct TableView {
        std::vector<float> storage;
        float* data = nullptr;
        uint32_t size = 0;
    };

    void ensureAllocated(uint32_t capacity)
    {
        std::lock_guard<std::mutex> lock(swapMutex_);
        const uint32_t safeCap = std::max<uint32_t>(4u, capacity);
        if (activeViewOwned_ && activeViewOwned_->size == safeCap)
            return;
        auto next = std::make_unique<TableView>();
        next->storage.assign(safeCap, 0.0f);
        next->data = next->storage.data();
        next->size = safeCap;
        publishLocked(std::move(next));
    }

    void publishBuffer(std::vector<float> newSamples)
    {
        std::lock_guard<std::mutex> lock(swapMutex_);
        if (newSamples.empty())
            newSamples.assign(4u, 0.0f);
        const uint32_t targetCap = activeViewOwned_ ? activeViewOwned_->size : 0u;
        if (targetCap > 0 && newSamples.size() != targetCap)
            newSamples.resize(targetCap, 0.0f);
        auto next = std::make_unique<TableView>();
        next->storage = std::move(newSamples);
        next->data = next->storage.data();
        next->size = static_cast<uint32_t>(next->storage.size());
        publishLocked(std::move(next));
    }

    void zeroFill() noexcept
    {
        ScopedReader r(*this);
        if (r.view && r.view->data && r.view->size > 0)
            std::fill_n(r.view->data, r.view->size, 0.0f);
    }

    [[nodiscard]] const float* readPtr() const noexcept
    {
        const TableView* v = activeView_.load(std::memory_order_acquire);
        return v ? v->data : nullptr;
    }

    [[nodiscard]] float* writablePtr() noexcept
    {
        TableView* v = activeView_.load(std::memory_order_acquire);
        return v ? v->data : nullptr;
    }

    [[nodiscard]] uint32_t size() const noexcept
    {
        const TableView* v = activeView_.load(std::memory_order_acquire);
        return v ? v->size : 0u;
    }

    [[nodiscard]] double readWrapped(int64_t idx) const noexcept
    {
        ScopedReader r(*this);
        if (!r.view || !r.view->data || r.view->size == 0) return 0.0;
        const int64_t cap = static_cast<int64_t>(r.view->size);
        int64_t w = idx % cap;
        if (w < 0) w += cap;
        return static_cast<double>(r.view->data[w]);
    }

    void writeAtIndex(int64_t idx, double val) noexcept
    {
        ScopedReader r(*this);
        if (!r.view || !r.view->data || idx < 0 || idx >= static_cast<int64_t>(r.view->size)) return;
        r.view->data[idx] = std::isfinite(val) ? static_cast<float>(val) : 0.0f;
    }

    [[nodiscard]] double lookupNormalized(double phase) const noexcept
    {
        ScopedReader r(*this);
        if (!r.view || !r.view->data || r.view->size == 0 || !std::isfinite(phase)) return 0.0;
        const uint32_t cap = r.view->size;
        double ph = std::fmod(phase, 1.0);
        if (ph < 0.0) ph += 1.0;
        const double fIdx = ph * static_cast<double>(cap);
        const uint32_t i0 = static_cast<uint32_t>(fIdx) % cap;
        const uint32_t i1 = (i0 + 1u) % cap;
        const double frac = fIdx - std::floor(fIdx);
        return static_cast<double>(r.view->data[i0])
            + (static_cast<double>(r.view->data[i1]) - static_cast<double>(r.view->data[i0])) * frac;
    }

private:
    struct ScopedReader {
        const SharedTableSlot& owner;
        TableView* view = nullptr;
        explicit ScopedReader(const SharedTableSlot& o) noexcept : owner(o)
        {
            owner.activeReaders_.fetch_add(1u, std::memory_order_seq_cst);
            view = owner.activeView_.load(std::memory_order_acquire);
        }
        ~ScopedReader() noexcept
        {
            owner.activeReaders_.fetch_sub(1u, std::memory_order_release);
        }
    };

    void publishLocked(std::unique_ptr<TableView> next)
    {
        activeView_.store(next.get(), std::memory_order_seq_cst);
        if (activeViewOwned_)
            retired_.push_back(std::move(activeViewOwned_));
        activeViewOwned_ = std::move(next);
        if (activeReaders_.load(std::memory_order_acquire) == 0u)
            retired_.clear();
    }

    std::mutex swapMutex_;
    std::unique_ptr<TableView> activeViewOwned_;
    std::vector<std::unique_ptr<TableView>> retired_;
    std::atomic<TableView*> activeView_{nullptr};
    mutable std::atomic<uint32_t> activeReaders_{0};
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
