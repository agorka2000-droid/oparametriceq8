#pragma once
// The equalizer: eight bands in series, each a biquad (the low-pass and the high-pass up to five),
// then a volume per channel. The formulas are those of the original Delphi plug-in (2006-2011),
// which used the well-known Audio EQ Cookbook biquads; see docs/sound.md for what differs.

#include "params.h"

#include <array>
#include <cstdint>

namespace opeq
{

constexpr int kMaxStages = 5;
constexpr int kMaxChannels = 2;

// ---- the scales of the controls (n: 0..1, dB: -18..18)

double FreqHz(double n);        ///< 20 Hz .. 20 kHz
double FreqNorm(double hz);
double BandQ(double n);         ///< peak, notch and shelves: 0.37 .. 54.6
double BandQNorm(double q);
double PassQ(double gainDb);    ///< low-pass and high-pass: the resonance from the gain knob
double PassQNorm(double q);     ///< -> gain knob in dB
int PassStages(double qNorm);   ///< low-pass and high-pass: 1..5 stages of 12 dB/oct
double VolumeGain(double db);   ///< the fader's law: 6 "dB" are exactly a factor of two

/// One band's settings in host values.
struct BandSettings
{
    FilterType type = FilterType::Peak;
    bool on = true;
    double freq = 0.5; ///< 0..1
    double gain = 0;   ///< dB, before the depth
    double q = 0.5;    ///< 0..1
};

struct Snapshot
{
    double depth = 100; ///< percent
    double volume[2] = {0, 0};
    std::array<BandSettings, kBands> bands;
};

struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
};

/// A band's biquad (every stage has the same one).
Biquad Design(const BandSettings& b, double depth, double sampleRate);
inline int Stages(const BandSettings& b)
{
    return b.type == FilterType::LowPass || b.type == FilterType::HighPass ? PassStages(b.q) : 1;
}
/// |H| at a frequency, of one stage.
double Magnitude(const Biquad& c, double hz, double sampleRate);
/// The whole band in dB; 0 when it is off.
double BandResponseDb(const BandSettings& b, double depth, double hz, double sampleRate);

/// The running equalizer. Not thread-safe: everything is called on the audio thread, or while the
/// plug-in is not processing.
class Equalizer
{
public:
    void Prepare(double sampleRate);
    /// Silence in the filters, and no glides: the next block starts with the settings as they are.
    void Reset();

    /// The settings to play. Values glide; another filter type, slope or on/off crossfades the band.
    /// `jump`: another snapshot, so that all bands crossfade instead of gliding across the spectrum.
    void SetTarget(const Snapshot& s, bool bypass, bool jump);

    /// in and out may be the same buffers. channels: 1 or 2.
    void Process(const float* const* in, float* const* out, int channels, uint32_t frames);

private:
    /// The controls are followed on this grid; the coefficients run linearly in between.
    static constexpr int kTick = 16;

    struct Stage
    {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    };
    /// One filter of a band. A band has two, to crossfade from one shape to another.
    struct Voice
    {
        bool on = false;
        FilterType type = FilterType::Peak;
        int stages = 1;
        double freq = 0, gain = 0, q = 0, depth = 0; ///< as they are now (gliding)
        bool settled = false;                        ///< the glide is over and c holds its filter
        Biquad c;                                    ///< the coefficients now
        Biquad step{0, 0, 0, 0, 0};                  ///< their change per sample
        Stage state[kMaxChannels][kMaxStages];
    };
    struct Band
    {
        Voice voice[2];
        int current = 0;
        int fadeLeft = 0; ///< samples left of the crossfade from the other voice
        bool jump = false; ///< crossfade although the shape is the same
    };

    void Tick();
    void Start(Voice& v, const BandSettings& b);
    void Glide(Voice& v, const BandSettings& b);
    bool SameShape(const Voice& v, const BandSettings& b) const;
    static void Run(Voice& v, int channel, const double* in, double* out, int frames);
    static void Advance(Voice& v, int frames);

    double m_sampleRate = 48000;
    double m_glide = 0;   ///< one-pole step per tick
    int m_fadeLength = 1; ///< samples
    double m_bypassStep = 1;
    int m_phase = 0; ///< samples since the last tick
    bool m_fresh = true;

    Snapshot m_target;
    bool m_bypass = false;
    std::array<Band, kBands> m_bands;
    double m_volume[2] = {1, 1}, m_volumeStep[2] = {0, 0};
    double m_wet = 1, m_wetTarget = 1;
};

} // namespace opeq
