#include "eq_dsp.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace opeq
{

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kFreqRatioLog = 6.90775527898213705; // ln(20000 / 20)

/// The steepest shelf: the original's formula has no value past a certain slope (it put out NaN),
/// and just before it the shelf rings without bound. This is the highest shelf Q let through.
constexpr double kMaxShelfQ = 4.0;

constexpr double kGlideSeconds = 0.008;
constexpr double kFadeSeconds = 0.015;
constexpr double kBypassSeconds = 0.010;
} // namespace

double FreqHz(double n) { return 20.0 * std::exp(n * kFreqRatioLog); }
double FreqNorm(double hz) { return std::log(hz / 20.0) / kFreqRatioLog; }
double BandQ(double n) { return std::exp(n * 5.0 - 1.0); }
double BandQNorm(double q) { return (std::log(q) + 1.0) / 5.0; }

double PassQ(double gainDb)
{
    const double n = (gainDb + 18.0) / 36.0;
    return (n * n * 19.8 + 1.0) / 8.0;
}

double PassQNorm(double q) { return std::sqrt(std::clamp((q * 8.0 - 1.0) / 19.8, 0.0, 1.0)) * 36.0 - 18.0; }

int PassStages(double qNorm) { return std::clamp(int(std::lround(qNorm * 4.0)) + 1, 1, kMaxStages); }

double VolumeGain(double db) { return std::exp2(db / 6.0); }

Biquad Design(const BandSettings& s, double depth, double sampleRate)
{
    const double hz = std::min(FreqHz(s.freq), sampleRate * 0.49);
    const double w = 2.0 * kPi * hz / sampleRate;
    const double cs = std::cos(w), sn = std::sin(w);
    const double d = depth / 100.0;
    const double q = BandQ(s.q);
    double b0, b1, b2, a0, a1, a2;
    switch (s.type)
    {
    case FilterType::LowPass:
    case FilterType::HighPass:
    {
        const double alpha = sn / (2.0 * PassQ(s.gain));
        const double k = s.type == FilterType::LowPass ? 1.0 - cs : 1.0 + cs;
        b0 = b2 = k * 0.5;
        b1 = s.type == FilterType::LowPass ? k : -k;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cs;
        a2 = 1.0 - alpha;
        break;
    }
    case FilterType::LowShelf:
    case FilterType::HighShelf:
    {
        const double A = std::pow(10.0, s.gain * d / 40.0);
        const double slope = std::max(q / (4.0 + std::fabs(d) * 5.0), 0.01);
        const double least = A / (kMaxShelfQ * kMaxShelfQ); // beta = sqrt(A) / Q
        const double beta = std::sqrt(std::max((A * A + 1.0) / slope - (A - 1.0) * (A - 1.0), least)) * sn;
        const double up = A + 1.0, down = A - 1.0;
        const double sign = s.type == FilterType::LowShelf ? 1.0 : -1.0; // the high shelf mirrors cos
        const double c = cs * sign;
        b0 = A * (up - down * c + beta);
        b1 = 2.0 * A * (down - up * c) * sign;
        b2 = A * (up - down * c - beta);
        a0 = up + down * c + beta;
        a1 = -2.0 * (down + up * c) * sign;
        a2 = up + down * c - beta;
        break;
    }
    case FilterType::Notch:
    {
        const double alpha = sn / (2.0 * q);
        b0 = b2 = 1.0;
        b1 = a1 = -2.0 * cs;
        a0 = 1.0 + alpha;
        a2 = 1.0 - alpha;
        break;
    }
    case FilterType::Peak:
    default:
    {
        const double A = std::pow(10.0, s.gain * d / 40.0);
        const double alpha = sn / (2.0 * q);
        b0 = 1.0 + alpha * A;
        b1 = a1 = -2.0 * cs;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a2 = 1.0 - alpha / A;
        break;
    }
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

double Magnitude(const Biquad& c, double hz, double sampleRate)
{
    const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * hz / sampleRate), z2 = z1 * z1;
    return std::abs(c.b0 + c.b1 * z1 + c.b2 * z2) / std::abs(1.0 + c.a1 * z1 + c.a2 * z2);
}

double BandResponseDb(const BandSettings& b, double depth, double hz, double sampleRate)
{
    if (!b.on) return 0;
    return 20.0 * std::log10(std::max(Magnitude(Design(b, depth, sampleRate), hz, sampleRate), 1e-10)) * Stages(b);
}

// =====================================================================================

void Equalizer::Prepare(double sampleRate)
{
    m_sampleRate = sampleRate;
    m_glide = 1.0 - std::exp(-double(kTick) / (kGlideSeconds * sampleRate));
    m_fadeLength = std::max(kTick, int(std::lround(kFadeSeconds * sampleRate / kTick)) * kTick);
    m_bypassStep = 1.0 / std::max(1.0, kBypassSeconds * sampleRate);
    Reset();
}

void Equalizer::Reset()
{
    m_fresh = true;
    m_phase = 0;
}

void Equalizer::SetTarget(const Snapshot& s, bool bypass, bool jump)
{
    m_target = s;
    m_bypass = bypass;
    m_wetTarget = bypass ? 0.0 : 1.0;
    if (jump)
        for (auto& b : m_bands) b.jump = true;
}

bool Equalizer::SameShape(const Voice& v, const BandSettings& b) const
{
    if (v.on != b.on) return false;
    return !b.on || (v.type == b.type && v.stages == Stages(b));
}

void Equalizer::Start(Voice& v, const BandSettings& b)
{
    v = Voice{};
    v.on = b.on;
    v.type = b.type;
    v.stages = Stages(b);
    v.freq = b.freq;
    v.gain = b.gain;
    v.q = b.q;
    v.depth = m_target.depth;
    v.c = Design(b, v.depth, m_sampleRate);
    v.settled = true;
}

void Equalizer::Glide(Voice& v, const BandSettings& b)
{
    if (!v.on) return;
    if (v.freq == b.freq && v.gain == b.gain && v.q == b.q && v.depth == m_target.depth)
    {
        if (v.settled) return; // nothing moves: the coefficients stay
        v.settled = true;
        BandSettings now = b;
        now.type = v.type;
        v.c = Design(now, v.depth, m_sampleRate);
        v.step = {0, 0, 0, 0, 0};
        return;
    }
    v.settled = false;
    auto follow = [this](double& x, double target, double close) {
        x += (target - x) * m_glide;
        if (std::fabs(target - x) < close) x = target;
    };
    follow(v.freq, b.freq, 1e-6);
    follow(v.gain, b.gain, 1e-4);
    follow(v.q, b.q, 1e-6);
    follow(v.depth, m_target.depth, 1e-3);
    BandSettings now = b;
    now.type = v.type;
    now.freq = v.freq;
    now.gain = v.gain;
    now.q = v.q;
    // Both ends are stable filters and the stable region of (a1, a2) is convex: so is the way.
    const Biquad to = Design(now, v.depth, m_sampleRate);
    constexpr double k = 1.0 / kTick;
    v.step = {(to.b0 - v.c.b0) * k, (to.b1 - v.c.b1) * k, (to.b2 - v.c.b2) * k, (to.a1 - v.c.a1) * k, (to.a2 - v.c.a2) * k};
}

void Equalizer::Tick()
{
    if (m_fresh)
    {
        m_fresh = false;
        for (int i = 0; i < kBands; ++i)
        {
            Band& b = m_bands[size_t(i)];
            b = Band{};
            Start(b.voice[0], m_target.bands[size_t(i)]);
        }
        for (int ch = 0; ch < 2; ++ch)
        {
            m_volume[ch] = VolumeGain(m_target.volume[ch]);
            m_volumeStep[ch] = 0;
        }
        m_wet = m_wetTarget;
        return;
    }
    for (int i = 0; i < kBands; ++i)
    {
        Band& b = m_bands[size_t(i)];
        const BandSettings& t = m_target.bands[size_t(i)];
        // One crossfade at a time; a change that comes during it follows when it is over.
        if (b.fadeLeft == 0 && (b.jump || !SameShape(b.voice[b.current], t)))
        {
            b.jump = false;
            Voice& old = b.voice[b.current];
            // a jump to the same filter needs no crossfade
            const bool same = SameShape(old, t) && (!t.on || (old.freq == t.freq && old.gain == t.gain && old.q == t.q && old.depth == m_target.depth));
            if (!same)
            {
                old.step = {0, 0, 0, 0, 0};
                b.current ^= 1;
                Start(b.voice[b.current], t);
                b.fadeLeft = m_fadeLength;
            }
        }
        // During a fade to a shape that is no longer the wanted one the voice keeps its values.
        if (Voice& v = b.voice[b.current]; !b.jump && SameShape(v, t)) Glide(v, t);
        else v.step = {0, 0, 0, 0, 0};
    }
    for (int ch = 0; ch < 2; ++ch)
    {
        const double to = VolumeGain(m_target.volume[ch]);
        double next = m_volume[ch] + (to - m_volume[ch]) * m_glide;
        if (std::fabs(to - next) < 1e-6) next = to;
        m_volumeStep[ch] = (next - m_volume[ch]) / kTick;
    }
}

void Equalizer::Run(Voice& v, int channel, const double* in, double* out, int frames)
{
    if (!v.on)
    {
        if (out != in) std::copy(in, in + frames, out);
        return;
    }
    const double* src = in;
    for (int s = 0; s < v.stages; ++s)
    {
        Stage st = v.state[channel][s];
        Biquad c = v.c;
        const Biquad d = v.step;
        for (int i = 0; i < frames; ++i)
        {
            c.b0 += d.b0;
            c.b1 += d.b1;
            c.b2 += d.b2;
            c.a1 += d.a1;
            c.a2 += d.a2;
            const double x = src[i];
            const double y = c.b0 * x + c.b1 * st.x1 + c.b2 * st.x2 - c.a1 * st.y1 - c.a2 * st.y2;
            st.x2 = st.x1;
            st.x1 = x;
            st.y2 = st.y1;
            st.y1 = y;
            out[i] = y;
        }
        // no denormals in a decaying tail
        if (std::fabs(st.y1) < 1e-30 && std::fabs(st.y2) < 1e-30) st.y1 = st.y2 = 0;
        if (std::fabs(st.x1) < 1e-30 && std::fabs(st.x2) < 1e-30) st.x1 = st.x2 = 0;
        // a filter that got a NaN or an infinity from the host starts again
        if (!std::isfinite(st.y1) || !std::isfinite(st.x1) || !std::isfinite(st.x2) || !std::isfinite(st.y2)) st = Stage{};
        v.state[channel][s] = st;
        src = out;
    }
}

void Equalizer::Advance(Voice& v, int frames)
{
    v.c.b0 += v.step.b0 * frames;
    v.c.b1 += v.step.b1 * frames;
    v.c.b2 += v.step.b2 * frames;
    v.c.a1 += v.step.a1 * frames;
    v.c.a2 += v.step.a2 * frames;
}

void Equalizer::Process(const float* const* in, float* const* out, int channels, uint32_t frames)
{
    channels = std::clamp(channels, 1, kMaxChannels);
    double dry[kTick], x[kTick], other[kTick];
    uint32_t pos = 0;
    while (pos < frames)
    {
        if (m_phase == 0) Tick();
        const int n = int(std::min<uint32_t>(frames - pos, uint32_t(kTick - m_phase)));
        for (int ch = 0; ch < channels; ++ch)
        {
            for (int i = 0; i < n; ++i)
            {
                const double v = in[ch][pos + uint32_t(i)];
                dry[i] = x[i] = std::isfinite(v) ? v : 0.0;
            }
            for (auto& b : m_bands)
            {
                Voice& now = b.voice[b.current];
                if (b.fadeLeft > 0)
                {
                    Run(b.voice[b.current ^ 1], ch, x, other, n);
                    Run(now, ch, x, x, n);
                    double left = b.fadeLeft;
                    const double k = 1.0 / m_fadeLength;
                    for (int i = 0; i < n; ++i)
                    {
                        left -= 1.0;
                        x[i] += (other[i] - x[i]) * left * k;
                    }
                }
                else if (now.on)
                    Run(now, ch, x, x, n);
            }
            double volume = m_volume[ch], wet = m_wet;
            for (int i = 0; i < n; ++i)
            {
                volume += m_volumeStep[ch];
                if (wet != m_wetTarget) wet = wet < m_wetTarget ? std::min(m_wetTarget, wet + m_bypassStep) : std::max(m_wetTarget, wet - m_bypassStep);
                const double y = x[i] * volume;
                out[ch][pos + uint32_t(i)] = float(wet >= 1.0 ? y : wet <= 0.0 ? dry[i] : dry[i] + (y - dry[i]) * wet);
            }
        }
        for (auto& b : m_bands)
        {
            Advance(b.voice[b.current], n);
            if (b.fadeLeft > 0) b.fadeLeft = std::max(0, b.fadeLeft - n);
        }
        for (int ch = 0; ch < 2; ++ch) m_volume[ch] += m_volumeStep[ch] * n;
        if (m_wet != m_wetTarget)
            m_wet = m_wet < m_wetTarget ? std::min(m_wetTarget, m_wet + m_bypassStep * n) : std::max(m_wetTarget, m_wet - m_bypassStep * n);
        m_phase = (m_phase + n) % kTick;
        pos += uint32_t(n);
    }
}

} // namespace opeq
