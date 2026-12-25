#pragma once
// The parameters of OParametricEQ8.
//
// The ids are the parameter indexes of the original VST2 plug-in, so its presets (349 floats, 0..1)
// map one to one. Host values are in friendlier units where the scale is linear (dB, percent);
// ToNorm / FromNorm convert between them and the original 0..1 values.

#include <cstdint>
#include <string>

namespace opeq
{

constexpr int kSnapshots = 8;       ///< "programs" 1..8 of the original, A..H here
constexpr int kBands = 8;
constexpr int kParamsPerBand = 5;
constexpr int kParamsPerSnapshot = 3 + kBands * kParamsPerBand;
constexpr int kLegacyParams = 5 + kSnapshots * kParamsPerSnapshot; ///< 349

enum ParamId : uint32_t
{
    // 0 and 1 were unused in the original
    kParamBypass = 2,
    kParamSnapshot = 3,
    kParamAnalyzer = 4, ///< not a host parameter: 0 before the EQ, 1 after it, 2 off
    kParamFirstSnapshot = 5,
};

enum SnapshotField { kFieldDepth = 0, kFieldVolumeL = 1, kFieldVolumeR = 2, kFieldFirstBand = 3 };
enum BandField { kBandFreq = 0, kBandGain = 1, kBandQ = 2, kBandOn = 3, kBandType = 4 };

enum class FilterType : int { HighPass = 0, LowShelf = 1, Peak = 2, Notch = 3, HighShelf = 4, LowPass = 5 };
constexpr int kFilterTypes = 6;

constexpr uint32_t SnapshotParam(int snapshot, int field) { return uint32_t(kParamFirstSnapshot + snapshot * kParamsPerSnapshot + field); }
constexpr uint32_t BandParam(int snapshot, int band, int field)
{
    return SnapshotParam(snapshot, kFieldFirstBand + band * kParamsPerBand + field);
}

/// What an id stands for.
struct ParamRef
{
    enum Kind { None, Bypass, Snapshot, Analyzer, Depth, Volume, Freq, Gain, Q, On, Type } kind = None;
    int snapshot = 0;
    int band = 0;    ///< for band parameters
    int channel = 0; ///< for Volume: 0 left, 1 right
};
ParamRef Describe(uint32_t id);

struct ParamRange
{
    double min, max, def;
    bool stepped;
};
ParamRange RangeOf(ParamRef::Kind kind, int band);

/// Clamped to the range and rounded if stepped; the default for a value that is not finite.
double ClampParam(uint32_t id, double value);
double DefaultOf(uint32_t id);

/// Host value <-> the original's 0..1 value.
double ToNorm(uint32_t id, double value);
double FromNorm(uint32_t id, double norm);

/// Host parameters by index: the bypass, the snapshot, then every snapshot's values.
constexpr int kHostParams = 2 + kSnapshots * kParamsPerSnapshot;
uint32_t HostParamId(int index);

std::string ParamName(uint32_t id);   ///< "A3 Freq"
std::string ParamModule(uint32_t id); ///< "Snapshot A/Band 3"

const char* TypeName(FilterType t);

/// Text of a value. `type` is the band's filter type: Gain and Q mean other things for the
/// low-pass and the high-pass (resonance and slope).
std::string ParamText(uint32_t id, double value, FilterType type);
bool ParamFromText(uint32_t id, const char* text, FilterType type, double* value);

/// A frequency for people: "82.4 Hz", "440 Hz", "1.25 kHz".
std::string FreqText(double hz);

} // namespace opeq
