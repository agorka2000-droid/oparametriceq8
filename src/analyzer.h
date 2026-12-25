#pragma once
// What the audio thread shows the editor: the last samples before and after the equalizer, for the
// spectrum, and the output's peaks.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace opeq
{

class Tap
{
public:
    static constexpr uint32_t kSize = 1u << 15; ///< samples kept per channel

    // audio thread
    void Write(const float* const* data, int channels, uint32_t frames)
    {
        const uint32_t w = m_write.load(std::memory_order_relaxed);
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* src = data[std::min(ch, channels - 1)];
            for (uint32_t i = 0; i < frames; ++i) m_data[size_t(ch)][(w + i) & (kSize - 1)].store(src[i], std::memory_order_relaxed);
        }
        m_write.store(w + frames, std::memory_order_release);
    }

    // editor: the last n samples (a sample overwritten meanwhile only blurs one frame of the picture)
    void Read(int channel, float* out, uint32_t n) const
    {
        const uint32_t w = m_write.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < n; ++i) out[i] = m_data[size_t(channel)][(w - n + i) & (kSize - 1)].load(std::memory_order_relaxed);
    }
    uint32_t Written() const { return m_write.load(std::memory_order_acquire); }

private:
    std::array<std::array<std::atomic<float>, kSize>, 2> m_data{};
    std::atomic<uint32_t> m_write{0};
};

class PeakMeter
{
public:
    void Write(const float* data, uint32_t frames)
    {
        float peak = 0;
        for (uint32_t i = 0; i < frames; ++i) peak = std::max(peak, std::fabs(data[i]));
        if (peak >= 1.0f) m_clipped.store(true, std::memory_order_relaxed);
        float seen = m_peak.load(std::memory_order_relaxed);
        while (peak > seen && !m_peak.compare_exchange_weak(seen, peak, std::memory_order_relaxed)) {}
    }
    /// The highest peak since the last call.
    float Take() { return m_peak.exchange(0.0f, std::memory_order_relaxed); }
    bool Clipped() const { return m_clipped.load(std::memory_order_relaxed); }
    void ClearClip() { m_clipped.store(false, std::memory_order_relaxed); }

private:
    std::atomic<float> m_peak{0};
    std::atomic<bool> m_clipped{false};
};

} // namespace opeq
