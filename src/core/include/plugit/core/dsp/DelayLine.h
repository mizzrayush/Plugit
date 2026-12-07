#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace plugit::core::dsp {

// Pre-allocated power-of-two circular delay line (allocates ONLY in prepare()).
class DelayLine {
public:
    void prepare(size_t maxDelaySamples)
    {
        size_t cap = 64;
        while (cap < maxDelaySamples + 4)
            cap <<= 1;
        buffer_.assign(cap, 0.0f);
        mask_ = cap - 1;
        writePos_ = 0;
    }

    void prepare(double sampleRate, double maxSeconds)
    {
        const size_t maxSamples = static_cast<size_t>(std::max(64.0, sampleRate * std::max(0.01, maxSeconds)));
        prepare(maxSamples);
    }

    void reset() noexcept
    {
        std::fill(buffer_.begin(), buffer_.end(), 0.0f);
        writePos_ = 0;
    }

    void push(float sample) noexcept
    {
        if (buffer_.empty())
            return;
        buffer_[writePos_] = sample;
        writePos_ = (writePos_ + 1) & mask_;
    }

    [[nodiscard]] float readLinear(float delaySamples) const noexcept
    {
        if (buffer_.empty())
            return 0.0f;
        const float maxD = static_cast<float>(buffer_.size() - 2);
        const float d = std::clamp(delaySamples, 0.0f, maxD);
        const size_t intD = static_cast<size_t>(d);
        const float frac = d - static_cast<float>(intD);

        const size_t idx0 = (writePos_ - 1 - intD) & mask_;
        const size_t idx1 = (idx0 - 1) & mask_;
        return buffer_[idx0] + frac * (buffer_[idx1] - buffer_[idx0]);
    }

    [[nodiscard]] float readCubic(float delaySamples) const noexcept
    {
        if (buffer_.empty())
            return 0.0f;
        const float maxD = static_cast<float>(buffer_.size() - 4);
        const float d = std::clamp(delaySamples, 1.0f, maxD);
        const size_t intD = static_cast<size_t>(d);
        const float f = d - static_cast<float>(intD);

        const size_t i1 = (writePos_ - 1 - intD) & mask_;
        const size_t i0 = (i1 + 1) & mask_;
        const size_t i2 = (i1 - 1) & mask_;
        const size_t i3 = (i2 - 1) & mask_;

        const float y0 = buffer_[i0];
        const float y1 = buffer_[i1];
        const float y2 = buffer_[i2];
        const float y3 = buffer_[i3];

        const float a0 = y3 - y2 - y0 + y1;
        const float a1 = y0 - y1 - a0;
        const float a2 = y2 - y0;
        const float a3 = y1;
        return ((a0 * f + a1) * f + a2) * f + a3;
    }

    void reserve(size_t maxDelaySamples) { prepare(maxDelaySamples); }
    void clear() noexcept { reset(); }
    [[nodiscard]] float readInterpolated(float delaySamples) const noexcept { return readLinear(delaySamples); }

private:
    std::vector<float> buffer_;
    size_t mask_ = 0;
    size_t writePos_ = 0;
};

} // namespace plugit::core::dsp
