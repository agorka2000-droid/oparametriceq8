#include "params.h"

#include "eq_dsp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace opeq
{

namespace
{
/// The original's start frequencies, as positions on the 20 Hz .. 20 kHz scale.
constexpr double kDefaultFreq[kBands] = {0.12, 0.24, 0.36, 0.48, 0.60, 0.70, 0.82, 0.94};

std::string Format(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

/// Not "-0.0" for what rounds to zero.
double NoMinusZero(double v, double step) { return std::fabs(v) < step * 0.5 ? 0.0 : v; }

/// "+3.0 dB", "0.0 dB", "-3.0 dB"
std::string Decibels(double v)
{
    v = NoMinusZero(v, 0.1);
    return Format(v == 0 ? "%.1f dB" : "%+.1f dB", v);
}

bool IsPass(FilterType t) { return t == FilterType::HighPass || t == FilterType::LowPass; }
} // namespace

ParamRef Describe(uint32_t id)
{
    ParamRef r;
    if (id == kParamBypass) r.kind = ParamRef::Bypass;
    else if (id == kParamSnapshot) r.kind = ParamRef::Snapshot;
    else if (id == kParamAnalyzer) r.kind = ParamRef::Analyzer;
    if (id < kParamFirstSnapshot || id >= uint32_t(kLegacyParams)) return r;
    const int i = int(id - kParamFirstSnapshot);
    r.snapshot = i / kParamsPerSnapshot;
    const int field = i % kParamsPerSnapshot;
    if (field == kFieldDepth) r.kind = ParamRef::Depth;
    else if (field < kFieldFirstBand)
    {
        r.kind = ParamRef::Volume;
        r.channel = field - kFieldVolumeL;
    }
    else
    {
        r.band = (field - kFieldFirstBand) / kParamsPerBand;
        constexpr ParamRef::Kind kinds[kParamsPerBand] = {ParamRef::Freq, ParamRef::Gain, ParamRef::Q, ParamRef::On, ParamRef::Type};
        r.kind = kinds[(field - kFieldFirstBand) % kParamsPerBand];
    }
    return r;
}

ParamRange RangeOf(ParamRef::Kind kind, int band)
{
    switch (kind)
    {
    case ParamRef::Bypass: return {0, 1, 0, true};
    case ParamRef::Snapshot: return {0, kSnapshots - 1, 0, true};
    case ParamRef::Analyzer: return {0, 2, 1, true};
    case ParamRef::Depth: return {-200, 200, 100, false};
    case ParamRef::Volume: return {-18, 18, 0, false};
    case ParamRef::Freq: return {0, 1, kDefaultFreq[std::clamp(band, 0, kBands - 1)], false};
    case ParamRef::Gain: return {-18, 18, 0, false};
    case ParamRef::Q: return {0, 1, 0.5, false};
    case ParamRef::On: return {0, 1, 1, true};
    case ParamRef::Type: return {0, kFilterTypes - 1, double(int(FilterType::Peak)), true};
    case ParamRef::None: break;
    }
    return {0, 1, 0, false};
}

double ClampParam(uint32_t id, double v)
{
    const ParamRef ref = Describe(id);
    const ParamRange r = RangeOf(ref.kind, ref.band);
    if (!std::isfinite(v)) return r.def;
    v = std::clamp(v, r.min, r.max);
    return r.stepped ? std::round(v) : v;
}

double DefaultOf(uint32_t id)
{
    const ParamRef ref = Describe(id);
    return RangeOf(ref.kind, ref.band).def;
}

double ToNorm(uint32_t id, double v)
{
    const ParamRef ref = Describe(id);
    if (ref.kind == ParamRef::Analyzer) return v < 0.5 ? 0.0 : 1.0; // the original knows no "off"
    const ParamRange r = RangeOf(ref.kind, ref.band);
    return (ClampParam(id, v) - r.min) / (r.max - r.min);
}

double FromNorm(uint32_t id, double n)
{
    const ParamRef ref = Describe(id);
    const ParamRange r = RangeOf(ref.kind, ref.band);
    if (!std::isfinite(n)) return r.def;
    n = std::clamp(n, 0.0, 1.0);
    switch (ref.kind)
    {
    case ParamRef::Bypass:
    case ParamRef::On:
    case ParamRef::Analyzer: return n > 0.5 ? 1.0 : 0.0; // a switch of the original
    default: break;
    }
    // stepped ones: trunc(n * steps + 0.5), as the original
    return ClampParam(id, r.min + n * (r.max - r.min));
}

uint32_t HostParamId(int index)
{
    if (index == 0) return kParamBypass;
    if (index == 1) return kParamSnapshot;
    return uint32_t(kParamFirstSnapshot + index - 2);
}

std::string ParamName(uint32_t id)
{
    const ParamRef r = Describe(id);
    const std::string letter(1, char('A' + r.snapshot));
    const std::string band = letter + std::to_string(r.band + 1) + " ";
    switch (r.kind)
    {
    case ParamRef::Bypass: return "Bypass";
    case ParamRef::Snapshot: return "Snapshot";
    case ParamRef::Analyzer: return "Analyzer";
    case ParamRef::Depth: return letter + " Depth";
    case ParamRef::Volume: return letter + (r.channel ? " Volume R" : " Volume L");
    case ParamRef::Freq: return band + "Freq";
    case ParamRef::Gain: return band + "Gain";
    case ParamRef::Q: return band + "Q";
    case ParamRef::On: return band + "On";
    case ParamRef::Type: return band + "Type";
    case ParamRef::None: break;
    }
    return {};
}

std::string ParamModule(uint32_t id)
{
    const ParamRef r = Describe(id);
    if (r.kind < ParamRef::Depth) return {};
    std::string m = std::string("Snapshot ") + char('A' + r.snapshot);
    if (r.kind >= ParamRef::Freq) m += "/Band " + std::to_string(r.band + 1);
    return m;
}

const char* TypeName(FilterType t)
{
    switch (t)
    {
    case FilterType::HighPass: return "High-pass";
    case FilterType::LowShelf: return "Low shelf";
    case FilterType::Peak: return "Peak";
    case FilterType::Notch: return "Notch";
    case FilterType::HighShelf: return "High shelf";
    case FilterType::LowPass: return "Low-pass";
    }
    return "";
}

std::string FreqText(double hz)
{
    if (hz < 99.95) return Format("%.1f Hz", hz);
    if (hz < 999.5) return Format("%.0f Hz", hz);
    return Format(hz < 9995 ? "%.2f kHz" : "%.1f kHz", hz / 1000.0);
}

std::string ParamText(uint32_t id, double v, FilterType type)
{
    const ParamRef r = Describe(id);
    v = ClampParam(id, v);
    switch (r.kind)
    {
    case ParamRef::Bypass:
    case ParamRef::On: return v > 0.5 ? "On" : "Off";
    case ParamRef::Snapshot: return std::string(1, char('A' + int(v)));
    case ParamRef::Analyzer: return v < 0.5 ? "Before EQ" : v < 1.5 ? "After EQ" : "Off";
    case ParamRef::Depth: return Format("%.0f %%", NoMinusZero(v, 1));
    case ParamRef::Volume: return Decibels(v);
    case ParamRef::Freq: return FreqText(FreqHz(v));
    case ParamRef::Gain:
        // the resonance of one stage, in dB at the corner frequency
        if (IsPass(type)) return Decibels(20.0 * std::log10(PassQ(v))) + " res";
        return Decibels(v);
    case ParamRef::Q:
        if (IsPass(type)) return Format("%.0f dB/oct", 12.0 * PassStages(v));
        return Format("%.2f", BandQ(v));
    case ParamRef::Type: return TypeName(FilterType(int(v)));
    case ParamRef::None: break;
    }
    return {};
}

bool ParamFromText(uint32_t id, const char* text, FilterType type, double* out)
{
    if (!text) return false;
    while (std::isspace(static_cast<unsigned char>(*text))) ++text;
    const ParamRef r = Describe(id);
    auto same = [&](const char* w) {
        const size_t n = std::strlen(w);
        for (size_t i = 0; i < n; ++i)
            if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(w[i]))) return false;
        return true;
    };
    switch (r.kind)
    {
    case ParamRef::Bypass:
    case ParamRef::On:
        if (same("on") || same("off")) return *out = same("on") ? 1 : 0, true;
        break;
    case ParamRef::Snapshot:
    {
        const int c = std::toupper(static_cast<unsigned char>(*text));
        if (c >= 'A' && c < 'A' + kSnapshots) return *out = c - 'A', true;
        break;
    }
    case ParamRef::Type:
        for (int t = 0; t < kFilterTypes; ++t)
            if (same(TypeName(FilterType(t)))) return *out = t, true;
        break;
    default: break;
    }
    char* end = nullptr;
    double v = std::strtod(text, &end);
    if (end == text || !std::isfinite(v)) return false;
    while (std::isspace(static_cast<unsigned char>(*end))) ++end;
    switch (r.kind)
    {
    case ParamRef::Freq:
        if (*end == 'k' || *end == 'K') v *= 1000.0;
        if (v <= 0) return false;
        v = FreqNorm(v);
        break;
    case ParamRef::Gain:
        if (IsPass(type)) v = PassQNorm(std::pow(10.0, v / 20.0));
        break;
    case ParamRef::Q:
        if (IsPass(type)) v = (std::clamp(std::round(v / 12.0), 1.0, 5.0) - 1.0) / 4.0;
        else if (v <= 0) return false;
        else v = BandQNorm(v);
        break;
    default: break;
    }
    *out = ClampParam(id, v);
    return true;
}

} // namespace opeq
