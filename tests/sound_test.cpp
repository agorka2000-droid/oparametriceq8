// opeq_sound_test <original_responses.txt> [preset.fxp ...]: the equalizer against the recorded responses of the
// original plug-in, extreme settings, and the preset and state files; preset files of the
// original given after it are read and written again. See docs/sound.md.

#include "check.h"
#include "eq_dsp.h"
#include "params.h"
#include "preset_file.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

using namespace opeq;

namespace
{
constexpr int kLength = 32768;
constexpr double kPi = 3.14159265358979323846;

std::vector<std::vector<float>> Impulse(const Snapshot& s, double sampleRate)
{
    Equalizer eq;
    eq.Prepare(sampleRate);
    eq.SetTarget(s, false, false);
    std::vector<float> in(kLength, 0.0f);
    in[0] = 1;
    std::vector<std::vector<float>> out(2, std::vector<float>(kLength));
    const float* i[2] = {in.data(), in.data()};
    float* o[2] = {out[0].data(), out[1].data()};
    eq.Process(i, o, 2, kLength);
    return out;
}

double LevelDb(const std::vector<float>& h, double hz, double sampleRate)
{
    // Goertzel's sum, with the phase step kept exact enough by double precision
    const std::complex<double> step = std::polar(1.0, -2 * kPi * hz / sampleRate);
    std::complex<double> w = 1, sum = 0;
    for (float v : h)
    {
        sum += double(v) * w;
        w *= step;
    }
    return 20 * std::log10(std::max(std::abs(sum), 1e-12));
}

/// The original rounded a band's frequency to whole hertz; this one does not. For the comparison
/// the settings are the ones that give the original's frequencies.
double OriginalFreq(double norm) { return FreqNorm(std::nearbyint(FreqHz(norm))); }

void CompareWithOriginal(const char* file)
{
    std::ifstream in(file);
    Check(bool(in), "the recorded responses are there");
    // Down to 40 dB under the loudest level the difference is judged in dB. Further down the slopes
    // are so steep that dB say little; there it is judged against the loudest level.
    struct Worst
    {
        double db = 0, deep = 0;
        int cases = 0;
        std::string at;
    };
    std::map<std::string, Worst> worst;
    std::string line;
    int cases = 0, points = 0;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        std::istringstream split(line);
        for (std::string p; std::getline(split, p, '|');) parts.push_back(p);
        std::istringstream settings(parts[0]);
        double sr = 0;
        settings >> sr;
        Snapshot s;
        for (auto& b : s.bands) b.on = false;
        std::string kv;
        while (settings >> kv)
        {
            const size_t eq = kv.find('=');
            const uint32_t id = uint32_t(std::stoul(kv.substr(0, eq)));
            const double norm = std::stof(kv.substr(eq + 1)), v = FromNorm(id, norm);
            const ParamRef r = Describe(id);
            BandSettings& b = s.bands[size_t(r.band)];
            switch (r.kind)
            {
            case ParamRef::Depth: s.depth = v; break;
            case ParamRef::Volume: s.volume[r.channel] = v; break;
            case ParamRef::Freq: b.freq = OriginalFreq(v); break;
            case ParamRef::Gain: b.gain = v; break;
            case ParamRef::Q: b.q = v; break;
            case ParamRef::On: b.on = v > 0.5; break;
            case ParamRef::Type: b.type = FilterType(int(v)); break;
            default: break;
            }
        }
        double lowest = 1e9;
        int on = 0;
        std::string type = "volume only";
        for (const auto& b : s.bands)
            if (b.on)
            {
                lowest = std::min(lowest, FreqHz(b.freq));
                type = ++on > 1 ? "all bands" : TypeName(b.type);
            }
        const auto h = Impulse(s, sr);
        double most = 0, deep = 0;
        for (size_t ch = 0; ch + 1 < parts.size(); ++ch)
        {
            std::istringstream levels(parts[ch + 1]);
            std::vector<std::string> recorded;
            double loudest = -300;
            for (std::string v; levels >> v;)
            {
                recorded.push_back(v);
                if (v != "-") loudest = std::max(loudest, std::stod(v));
            }
            for (size_t i = 0; i < recorded.size(); ++i)
            {
                if (recorded[i] == "-") continue;
                const double want = std::stod(recorded[i]), got = LevelDb(h[ch], 25 * std::pow(0.45 * sr / 25, double(i) / 15.0), sr);
                if (want >= loudest - 40) most = std::max(most, std::fabs(got - want));
                else deep = std::max(deep, std::fabs(std::pow(10, got / 20) - std::pow(10, want / 20)) / std::pow(10, loudest / 20));
                ++points;
            }
        }
        // the original's single precision is coarse for low frequencies, more so at high sample rates
        const std::string group = type + (on == 0 ? "" : lowest < 100 ? ", 46 Hz and lower" : lowest < 1000 ? ", 317 to 890 Hz" : ", 2.5 kHz and up");
        Worst& w = worst[group];
        ++w.cases;
        ++cases;
        w.deep = std::max(w.deep, deep);
        if (most > w.db)
        {
            w.db = most;
            w.at = parts[0];
        }
    }
    std::printf("       %d settings, %d levels compared\n", cases, points);
    for (const auto& [group, w] : worst)
    {
        const double limit = group.find("2.5 kHz") != std::string::npos || group == "volume only" ? 0.002 : group.find("317") != std::string::npos ? 0.05 : 1.0;
        Check(w.db <= limit && w.deep <= 0.003,
              Fmt("%-32s %4d settings: at most %.4f dB (limit %.3f); under -40 dB %.4f %% of the loudest", group.c_str(), w.cases, w.db, limit, w.deep * 100));
        if (w.db > limit) std::printf("       at %s\n", w.at.c_str());
    }
    Check(cases > 1000, "all settings were read");
}

void Extremes()
{
    // The original put out NaN for these shelves (a square root of a negative number).
    int bad = 0, count = 0;
    double loudest = 0;
    for (FilterType t : {FilterType::LowShelf, FilterType::HighShelf})
        for (double gain : {-18.0, 18.0})
            for (double q : {0.8, 0.84, 0.85, 0.9, 1.0})
                for (double depth : {-200.0, 100.0, 200.0})
                    for (double sr : {8000.0, 44100.0, 192000.0})
                        for (double f : {0.0, 0.5, 1.0})
                        {
                            Snapshot s;
                            for (auto& b : s.bands) b.on = false;
                            s.depth = depth;
                            s.bands[0] = {t, true, f, gain, q};
                            const auto h = Impulse(s, sr);
                            ++count;
                            for (float v : h[0]) bad += !std::isfinite(v);
                            // it dies away: the last tenth of a second is quiet
                            for (int i = kLength - 1000; i < kLength; ++i) bad += std::fabs(h[0][size_t(i)]) > (f == 0.0 ? 0.1f : 1e-3f);
                            for (double hz = 20; hz < sr * 0.5; hz *= 1.05)
                                loudest = std::max(loudest, BandResponseDb(s.bands[0], depth, hz, sr) - std::max(0.0, gain * depth / 100));
                        }
    Check(bad == 0, Fmt("%d steep shelves are finite and die away", count));
    Check(loudest < 13.0, Fmt("a steep shelf rises at most %.1f dB over its gain", loudest));

    // every setting at the ends of its range, all bands
    bad = 0;
    for (int type = 0; type < kFilterTypes; ++type)
        for (int corner = 0; corner < 16; ++corner)
            for (double sr : {8000.0, 44100.0, 384000.0})
            {
                Snapshot s;
                s.depth = corner & 8 ? 200 : -200;
                for (auto& b : s.bands) b = {FilterType(type), true, corner & 1 ? 1.0 : 0.0, corner & 2 ? 18.0 : -18.0, corner & 4 ? 1.0 : 0.0};
                for (const auto& ch : Impulse(s, sr))
                    for (float v : ch) bad += !std::isfinite(v);
            }
    Check(bad == 0, "eight bands of any type at the ends of every range stay finite");
}

void Files()
{
    std::vector<float> norm(size_t(kLegacyParams), 0.0f);
    for (size_t i = 0; i < norm.size(); ++i) norm[i] = float((i * 37) % 101) / 100.0f;
    const std::string fxp = WriteFxp(norm, "My preset");
    std::vector<float> back;
    std::string name, error;
    Check(fxp.size() == 56 + 349 * 4, "an .fxp has the original's size");
    Check(ReadPreset(fxp, back, name, error) && back == norm && name == "My preset", "an .fxp reads back");

    // a bank: the second program is the current one
    auto be = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    std::string bank = std::string("CcnK") + be(0) + "FxBk" + be(2) + "OPE8" + be(1) + be(2) + be(1);
    bank.resize(156, '\0');
    bank += WriteFxp(std::vector<float>(size_t(kLegacyParams), 0.25f), "One") + fxp;
    Check(ReadPreset(bank, back, name, error) && back == norm && name == "My preset", "an .fxb gives its current program");

    bool refused = true;
    for (size_t cut = 0; cut < fxp.size(); cut += 7) refused = refused && !ReadPreset(fxp.substr(0, cut), back, name, error) && !error.empty();
    std::string other = fxp;
    other[16] = 'X';
    refused = refused && !ReadPreset(other, back, name, error);
    for (size_t cut = 0; cut < bank.size(); cut += 11) refused = refused && !ReadPreset(bank.substr(0, cut), back, name, error);
    Check(refused, "cut files and other plug-ins' presets are refused");

    // values in a preset survive the way through host values
    double worst = 0;
    for (uint32_t id = kParamSnapshot; id < uint32_t(kLegacyParams); ++id)
        for (double n : {0.0, 0.1, 0.25, 0.5, 0.77, 1.0})
        {
            const double v = FromNorm(id, n);
            worst = std::max(worst, std::fabs(FromNorm(id, float(ToNorm(id, v))) - v) / (RangeOf(Describe(id).kind, 0).max));
        }
    Check(worst < 1e-6, "values survive saving as a preset");

    ParamValues values = {{2, 1.0}, {300, -17.25}, {10001, 0.0}}, read;
    const std::string state = WriteState(values);
    Check(ReadState(state, read) && read == values, "a state reads back exactly");
    Check(!ReadState(state.substr(0, state.size() - 1), read) && !ReadState("", read) && !ReadState(fxp, read), "a damaged state is refused");
}
} // namespace

/// A preset of the original comes out of ours the same, except for the size in its header.
void OriginalPreset(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<float> norm;
    std::string name, error;
    const bool read = ReadPreset(bytes, norm, name, error);
    Check(read, Fmt("%s: read as \"%s\" %s", path, name.c_str(), error.c_str()));
    if (!read) return;
    const std::string again = WriteFxp(norm, name);
    size_t differ = again.size() == bytes.size() ? 0 : bytes.size();
    for (size_t i = 0; i < bytes.size() && i < again.size(); ++i)
        differ += bytes[i] != again[i] && (i < 4 || i >= 8); // the size field; its preset maker left it 0
    Check(differ == 0, Fmt("       written again: %d of %d bytes differ", int(differ), int(bytes.size())));
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: opeq_sound_test <original_responses.txt> [preset.fxp ...]\n");
        return 2;
    }
    CompareWithOriginal(argv[1]);
    Extremes();
    Files();
    for (int i = 2; i < argc; ++i) OriginalPreset(argv[i]);
    return Finish();
}
