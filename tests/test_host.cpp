// opeq_test_host: loads the built OParametricEQ8.clap like a DAW would, without a DAW.
//
//   opeq_test_host <plugin.clap> [--editor] [--gui seconds [--scale factor]]
//
// Checks parameters and their texts, automation, saved state, mono and stereo, sample rates, block
// sizes, clicks, broken input and speed. --editor works the editor with the mouse (Windows);
// --gui keeps it open with sound running through it. Exit code 0 = all checks passed.

#include "check.h"
#include "eq_dsp.h"
#include "params.h"

#include <clap/clap.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;
using namespace opeq;

namespace
{
constexpr double kPi = 3.14159265358979323846;
int g_rescans = 0, g_dirty = 0;

const clap_host_params kHostParamsExt = {
    [](const clap_host_t*, clap_param_rescan_flags) { ++g_rescans; },
    [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
    [](const clap_host_t*) {},
};
const clap_host_state kHostState = {[](const clap_host_t*) { ++g_dirty; }};
const clap_host kHost = {
    CLAP_VERSION_INIT, nullptr, "opeq_test_host", "", "", "1.0",
    [](const clap_host_t*, const char* id) -> const void* {
        if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kHostParamsExt;
        if (!std::strcmp(id, CLAP_EXT_STATE)) return &kHostState;
        return nullptr;
    },
    [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {},
};

struct Change
{
    uint32_t frame;
    uint32_t id;
    double value;
};

struct EventList
{
    std::vector<clap_event_param_value> events;
    clap_input_events in{this, [](const clap_input_events* l) { return uint32_t(static_cast<EventList*>(l->ctx)->events.size()); },
                         [](const clap_input_events* l, uint32_t i) -> const clap_event_header* { return &static_cast<EventList*>(l->ctx)->events[i].header; }};
    void Add(uint32_t time, uint32_t id, double value)
    {
        clap_event_param_value p{};
        p.header = {sizeof p, time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        p.param_id = id;
        p.note_id = p.port_index = p.channel = p.key = -1;
        p.value = value;
        events.push_back(p);
    }
};

/// What the plug-in tells the host: gestures and values from its editor.
struct OutEvents
{
    std::map<clap_id, double> values;
    int begins = 0, ends = 0;
    clap_output_events out{this, [](const clap_output_events* l, const clap_event_header* e) {
                               auto* self = static_cast<OutEvents*>(l->ctx);
                               if (e->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) ++self->begins;
                               if (e->type == CLAP_EVENT_PARAM_GESTURE_END) ++self->ends;
                               if (e->type == CLAP_EVENT_PARAM_VALUE)
                               {
                                   const auto* pv = reinterpret_cast<const clap_event_param_value*>(e);
                                   self->values[pv->param_id] = pv->value;
                               }
                               return true;
                           }};
};

struct MemStream
{
    std::string data;
    size_t pos = 0;
    clap_ostream out{this, [](const clap_ostream* s, const void* buf, uint64_t size) -> int64_t {
                         const size_t n = std::min<size_t>(size_t(size), 100); // hosts may take less than offered
                         static_cast<MemStream*>(s->ctx)->data.append(static_cast<const char*>(buf), n);
                         return int64_t(n);
                     }};
    clap_istream in{this, [](const clap_istream* s, void* buf, uint64_t size) -> int64_t {
                        auto* m = static_cast<MemStream*>(s->ctx);
                        const size_t n = std::min({size_t(size), m->data.size() - m->pos, size_t(100)});
                        std::memcpy(buf, m->data.data() + m->pos, n);
                        m->pos += n;
                        return int64_t(n);
                    }};
};

const clap_plugin_entry* LoadEntry(const fs::path& path)
{
#if defined(_WIN32)
    HMODULE h = LoadLibraryW(path.c_str());
    return h ? reinterpret_cast<const clap_plugin_entry*>(reinterpret_cast<void*>(GetProcAddress(h, "clap_entry"))) : nullptr;
#elif defined(__APPLE__)
    void* h = dlopen((path / "Contents" / "MacOS" / path.stem()).c_str(), RTLD_LOCAL | RTLD_NOW);
    return h ? static_cast<const clap_plugin_entry*>(dlsym(h, "clap_entry")) : nullptr;
#else
    void* h = dlopen(path.c_str(), RTLD_LOCAL | RTLD_NOW);
    return h ? static_cast<const clap_plugin_entry*>(dlsym(h, "clap_entry")) : nullptr;
#endif
}

using Audio = std::vector<std::vector<float>>; ///< channels

/// One instance of the plug-in.
class Plug
{
public:
    explicit Plug(const clap_plugin_factory* factory)
    {
        p = factory->create_plugin(factory, &kHost, factory->get_plugin_descriptor(factory, 0)->id);
        if (!p || !p->init(p)) std::abort();
        params = static_cast<const clap_plugin_params*>(p->get_extension(p, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state*>(p->get_extension(p, CLAP_EXT_STATE));
    }
    ~Plug()
    {
        Stop();
        p->destroy(p);
    }
    void Start(double sampleRate, uint32_t maxFrames = 4096)
    {
        Stop();
        active = p->activate(p, sampleRate, 1, maxFrames);
        if (!active) std::abort();
        p->start_processing(p);
    }
    void Stop()
    {
        if (!active) return;
        p->stop_processing(p);
        p->deactivate(p);
        active = false;
    }
    void Set(uint32_t id, double value)
    {
        EventList list;
        list.Add(0, id, value);
        OutEvents none;
        params->flush(p, &list.in, &none.out);
    }
    double Get(uint32_t id) const
    {
        double v = std::nan("");
        params->get_value(p, id, &v);
        return v;
    }
    std::string Text(uint32_t id, double v) const
    {
        char t[64] = {};
        return params->value_to_text(p, id, v, t, sizeof t) ? t : "?";
    }
    std::string Save() const
    {
        MemStream s;
        return state->save(p, &s.out) ? s.data : std::string();
    }
    bool Load(const std::string& bytes) const
    {
        MemStream s;
        s.data = bytes;
        return state->load(p, &s.in);
    }
    Audio Play(const Audio& in, uint32_t block, const std::vector<Change>& changes = {}, OutEvents* told = nullptr, bool inPlace = false)
    {
        Audio out = inPlace ? in : Audio(in.size(), std::vector<float>(in[0].size(), 9.0f));
        OutEvents none;
        const uint32_t frames = uint32_t(in[0].size());
        size_t next = 0;
        for (uint32_t pos = 0; pos < frames; pos += block)
        {
            const uint32_t n = std::min(block, frames - pos);
            EventList list;
            for (; next < changes.size() && changes[next].frame < pos + n; ++next) list.Add(changes[next].frame - pos, changes[next].id, changes[next].value);
            std::vector<float*> i, o;
            for (size_t ch = 0; ch < in.size(); ++ch)
            {
                o.push_back(out[ch].data() + pos);
                i.push_back(inPlace ? o.back() : const_cast<float*>(in[ch].data()) + pos);
            }
            clap_audio_buffer ib{}, ob{};
            ib.data32 = i.data();
            ob.data32 = o.data();
            ib.channel_count = ob.channel_count = uint32_t(in.size());
            clap_process pr{};
            pr.steady_time = -1;
            pr.frames_count = n;
            pr.audio_inputs = &ib;
            pr.audio_outputs = &ob;
            pr.audio_inputs_count = pr.audio_outputs_count = 1;
            pr.in_events = &list.in;
            pr.out_events = told ? &told->out : &none.out;
            if (p->process(p, &pr) == CLAP_PROCESS_ERROR) std::abort();
        }
        return out;
    }

    const clap_plugin* p = nullptr;
    const clap_plugin_params* params = nullptr;
    const clap_plugin_state* state = nullptr;
    bool active = false;
};

Audio Noise(size_t frames, int channels = 2, float level = 0.25f, unsigned seed = 1)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> d(-level, level);
    Audio a = Audio(size_t(channels), std::vector<float>(frames));
    for (auto& ch : a)
        for (auto& v : ch) v = d(rng);
    return a;
}

Audio Sine(double hz, double sampleRate, size_t frames, float level)
{
    Audio a(2, std::vector<float>(frames));
    for (size_t i = 0; i < frames; ++i) a[0][i] = a[1][i] = level * float(std::sin(2 * kPi * hz * double(i) / sampleRate));
    return a;
}

double Difference(const Audio& a, const Audio& b)
{
    double d = 0;
    for (size_t ch = 0; ch < a.size(); ++ch)
        for (size_t i = 0; i < a[ch].size(); ++i) d = std::max(d, std::fabs(double(a[ch][i]) - b[ch][i]));
    return d;
}

bool Finite(const Audio& a)
{
    for (const auto& ch : a)
        for (float v : ch)
            if (!std::isfinite(v)) return false;
    return true;
}

/// Random but valid values for every parameter; bypass off.
std::vector<std::pair<uint32_t, double>> RandomValues(unsigned seed)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> d(0, 1);
    std::vector<std::pair<uint32_t, double>> v;
    for (int i = 0; i < kHostParams; ++i)
    {
        const uint32_t id = HostParamId(i);
        v.emplace_back(id, id == kParamBypass ? 0.0 : FromNorm(id, d(rng)));
    }
    return v;
}

// ---------------------------------------------------------------------------------------------

void Parameters(const clap_plugin_factory* f)
{
    Plug plug(f);
    const uint32_t n = plug.params->count(plug.p);
    Check(n == uint32_t(kHostParams), Fmt("%u parameters", n));
    std::set<clap_id> ids;
    std::set<std::string> names;
    bool infos = true, defaults = true;
    int textTrips = 0;
    std::string badText;
    for (uint32_t i = 0; i < n; ++i)
    {
        clap_param_info info{};
        infos = infos && plug.params->get_info(plug.p, i, &info) && info.name[0] && info.min_value < info.max_value;
        ids.insert(info.id);
        names.insert(info.name);
        defaults = defaults && plug.Get(info.id) == info.default_value;
        // the text of a value, typed back, gives the same text; for every filter type
        const ParamRef ref = Describe(info.id);
        const bool band = ref.kind >= ParamRef::Freq;
        for (int type = 0; type < (band ? kFilterTypes : 1); ++type)
        {
            if (band && ref.kind != ParamRef::Type) plug.Set(BandParam(ref.snapshot, ref.band, kBandType), type);
            for (double x : {0.0, 0.031, 0.25, 0.4999, 0.5, 0.77, 1.0})
            {
                const double v = ClampParam(info.id, info.min_value + x * (info.max_value - info.min_value));
                const std::string text = plug.Text(info.id, v);
                double back = 0;
                ++textTrips;
                if (!plug.params->text_to_value(plug.p, info.id, text.c_str(), &back) || plug.Text(info.id, back) != text) badText = std::string(info.name) + " " + text;
            }
        }
        if (band) plug.Set(BandParam(ref.snapshot, ref.band, kBandType), int(FilterType::Peak));
    }
    Check(infos && ids.size() == n && names.size() == n, "every parameter has its own id and name");
    Check(defaults, "they start at their defaults");
    Check(badText.empty(), Fmt("%d texts read back as the same value%s%s", textTrips, badText.empty() ? "" : ", not: ", badText.c_str()));
    double v = 0;
    Check(!plug.params->get_info(plug.p, n, nullptr) && !plug.params->get_value(plug.p, 9999, &v) && !plug.params->get_value(plug.p, 0, &v), "unknown ids are refused");
    plug.Set(9999, 1);
    plug.Set(BandParam(0, 0, kBandGain), 1e9);
    Check(plug.Get(BandParam(0, 0, kBandGain)) == 18, "values out of range are clamped");
    plug.Set(BandParam(0, 0, kBandGain), std::nan(""));
    Check(std::isfinite(plug.Get(BandParam(0, 0, kBandGain))), "a value that is not a number does no harm");
}

void Processing(const clap_plugin_factory* f)
{
    const Audio noise = Noise(48000);
    {
        Plug plug(f);
        plug.Start(48000);
        Check(Difference(plug.Play(noise, 512), noise) < 1e-6, "with the start settings the sound passes unchanged");
        plug.Set(BandParam(0, 2, kBandGain), 12);
        plug.Set(kParamBypass, 1);
        plug.Start(48000);
        Check(Difference(plug.Play(noise, 512), noise) == 0, "bypassed, the output is the input, bit for bit");
    }

    // the same settings and automation in any block size, also in place
    std::vector<Change> changes;
    std::mt19937 rng(7);
    for (uint32_t t = 100; t < 47000; t += 37 + rng() % 900)
    {
        const uint32_t id = SnapshotParam(int(rng() % 2), int(rng() % kParamsPerSnapshot));
        changes.push_back({t, id, FromNorm(id, double(rng() % 1000) / 1000)});
        if (rng() % 12 == 0) changes.push_back({t, kParamSnapshot, double(rng() % 2)});
        if (rng() % 20 == 0) changes.push_back({t, kParamBypass, double(rng() % 2)});
    }
    Audio first;
    double worst = 0;
    for (uint32_t block : {512u, 1u, 7u, 64u, 480u, 4096u})
        for (bool inPlace : {false, true})
        {
            Plug plug(f);
            plug.Start(48000);
            const Audio out = plug.Play(noise, block, changes, nullptr, inPlace);
            if (first.empty()) first = out;
            worst = std::max(worst, Difference(out, first));
        }
    // (the glides are summed up in other portions, hence the last bits)
    Check(Finite(first) && worst < 1e-6, Fmt("%d automation events: the same sound in blocks of 1 to 4096 samples (to %.1e)", int(changes.size()), worst));

    // automation starts at its sample, not at the block
    {
        Plug plug(f);
        plug.Start(48000);
        const Audio out = plug.Play(noise, 4096, {{1000, SnapshotParam(0, kFieldVolumeL), -18.0}});
        uint32_t changed = 0;
        while (changed < 4096 && std::fabs(out[0][changed] - noise[0][changed]) < 1e-6f) ++changed;
        Check(changed >= 1000 && changed < 1032, Fmt("a change in the middle of a block is heard from there (sample %u for 1000)", changed));
        Check(std::fabs(out[0][40000] / noise[0][40000] - 0.125f) < 1e-4f && Difference({out[1]}, {noise[1]}) < 1e-6, "the left volume reaches its value; the right channel stays");
    }
}

void State(const clap_plugin_factory* f)
{
    const Audio noise = Noise(24000);
    Plug a(f), b(f);
    for (const auto& [id, v] : RandomValues(3)) a.Set(id, v);
    const std::string saved = a.Save();
    g_rescans = 0;
    Check(!saved.empty() && b.Load(saved), Fmt("state saved (%d bytes) and restored", int(saved.size())));
    int different = 0;
    for (int i = 0; i < kHostParams; ++i) different += a.Get(HostParamId(i)) != b.Get(HostParamId(i));
    Check(different == 0 && b.Save() == saved, "every value is exactly the same");
    Check(g_rescans == 1, "the host is told to read the values again");
    a.Start(48000);
    b.Start(48000);
    Check(Difference(a.Play(noise, 256), b.Play(noise, 256)) == 0, "and so is the sound");
    Check(!b.Load("garbage") && b.Save() == saved, "a state that is not ours changes nothing");
}

void Channels(const clap_plugin_factory* f)
{
    const Audio noise = Noise(24000);
    const auto settings = RandomValues(11);
    Plug stereo(f), mono(f);
    const auto* conf = static_cast<const clap_plugin_configurable_audio_ports*>(mono.p->get_extension(mono.p, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS));
    const auto* ports = static_cast<const clap_plugin_audio_ports*>(mono.p->get_extension(mono.p, CLAP_EXT_AUDIO_PORTS));
    Check(conf && ports, "the ports can be configured");
    if (!conf || !ports) return;
    auto request = [&](uint32_t in, uint32_t out) {
        const clap_audio_port_configuration_request r[2] = {{true, 0, in, in == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO, nullptr},
                                                            {false, 0, out, out == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO, nullptr}};
        return conf->apply_configuration(mono.p, r, 2);
    };
    Check(!request(1, 2) && !request(2, 1), "one channel in and two out is refused");
    const bool toMono = request(1, 1);
    clap_audio_port_info info{};
    ports->get(mono.p, 0, true, &info);
    Check(toMono && info.channel_count == 1 && !std::strcmp(info.port_type, CLAP_PORT_MONO), "mono");
    for (const auto& [id, v] : settings)
    {
        stereo.Set(id, v);
        mono.Set(id, v);
    }
    stereo.Start(44100);
    mono.Start(44100);
    Check(Difference({stereo.Play(noise, 512)[0]}, mono.Play({noise[0]}, 512)) == 0, "the mono sound is the stereo plug-in's left channel");
    mono.Stop();
    Check(request(2, 2), "and back to stereo");
}

void SampleRates(const clap_plugin_factory* f)
{
    Plug plug(f);
    BandSettings peak{FilterType::Peak, true, FreqNorm(1000), 12, 0.3}; // Q 1.65
    plug.Set(BandParam(0, 3, kBandFreq), peak.freq);
    plug.Set(BandParam(0, 3, kBandGain), peak.gain);
    plug.Set(BandParam(0, 3, kBandQ), peak.q);
    std::string wrong;
    for (double sr : {8000.0, 11025.0, 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0, 384000.0})
    {
        plug.Start(sr); // the same instance every time: no old state may be left
        for (double hz : {300.0, 1000.0, 2500.0})
        {
            const size_t n = size_t(sr);
            const Audio out = plug.Play(Sine(hz, sr, n, 0.1f), 512);
            double e = 0;
            for (size_t i = n / 2; i < n; ++i) e += double(out[0][i]) * out[0][i];
            const double db = 10 * std::log10(e / double(n - n / 2) * 2 / 0.01), want = BandResponseDb(peak, 100, hz, sr);
            if (std::fabs(db - want) > 0.05) wrong += Fmt(" %.0f/%.0f: %.2f dB for %.2f", sr, hz, db, want);
        }
    }
    Check(wrong.empty(), "8 to 384 kHz, one after the other: the measured gain is the drawn curve" + wrong);
}

/// The loudest sound above ~9 kHz in the output of a low sine: a click has much of it, a glide little.
double ClickDb(const Audio& a, size_t from)
{
    // four high-pass stages at 9 kHz leave nothing of a 100 Hz sine
    BandSettings hp{FilterType::HighPass, true, FreqNorm(9000), 0, 0.75};
    const Biquad c = Design(hp, 100, 48000);
    std::vector<double> x(a[0].begin(), a[0].end());
    for (int s = 0; s < 4; ++s)
    {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (double& v : x)
        {
            const double y = c.b0 * v + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
            x2 = x1;
            x1 = v;
            y2 = y1;
            y1 = y;
            v = y;
        }
    }
    double peak = 0;
    for (size_t i = from; i < x.size(); ++i) peak = std::max(peak, std::fabs(x[i]));
    return 20 * std::log10(std::max(peak, 1e-12));
}

void Clicks(const clap_plugin_factory* f)
{
    const size_t n = 48000;
    const Audio sine = Sine(100, 48000, n, 0.25f);
    const uint32_t freq = BandParam(0, 1, kBandFreq), gain = BandParam(0, 1, kBandGain), q = BandParam(0, 1, kBandQ), on = BandParam(0, 1, kBandOn),
                   type = BandParam(0, 1, kBandType);
    struct Case
    {
        const char* name;
        std::vector<std::pair<uint32_t, double>> to;
    };
    const Case cases[] = {
        {"gain -18 -> +18 dB", {{gain, 18}}},
        {"frequency 100 Hz -> 5 kHz", {{freq, FreqNorm(5000)}}},
        {"Q 1.65 -> 54", {{q, 1}}},
        {"depth 100 -> -200 %", {{SnapshotParam(0, kFieldDepth), -200}}},
        {"volume 0 -> -18 dB", {{SnapshotParam(0, kFieldVolumeL), -18}}},
        {"band off", {{on, 0}}},
        {"peak -> high-pass", {{type, int(FilterType::HighPass)}}},
        {"peak -> low-pass", {{type, int(FilterType::LowPass)}}},
        {"another snapshot", {{kParamSnapshot, 1}}},
        {"bypass", {{kParamBypass, 1}}},
    };
    // what a click measures: the same sine with its level cut from one sample to the next
    Audio cut = sine;
    for (size_t i = 24120; i < n; ++i) cut[0][i] *= 0.125f;
    const double hard = ClickDb(cut, 2000);
    double worst = -300;
    std::string at;
    for (const Case& c : cases)
    {
        Plug plug(f);
        plug.Set(freq, FreqNorm(100));
        plug.Set(gain, -18);
        plug.Set(q, 0.3);
        plug.Set(BandParam(1, 4, kBandType), int(FilterType::HighShelf));
        plug.Set(BandParam(1, 4, kBandGain), -12);
        plug.Set(SnapshotParam(1, kFieldVolumeL), -6);
        plug.Start(48000);
        std::vector<Change> changes;
        for (const auto& [id, v] : c.to) changes.push_back({24120, id, v}); // the sine is at its top there
        const double db = ClickDb(plug.Play(sine, 512, changes), 2000);
        std::printf("       %-28s %.1f dB\n", c.name, db);
        if (db > worst)
        {
            worst = db;
            at = c.name;
        }
    }
    Check(worst < -65 && worst < hard - 25, Fmt("no clicks: at most %.1f dB above 9 kHz (%s); a hard cut has %.1f dB", worst, at.c_str(), hard));
}

void Trouble(const clap_plugin_factory* f)
{
    Plug plug(f);
    for (int b = 0; b < kBands; ++b) plug.Set(BandParam(0, b, kBandGain), b % 2 ? 9 : -9);
    plug.Start(48000);
    Audio bad = Noise(48000);
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    bad[0][1000] = nan;
    bad[0][3000] = inf;
    bad[1][3001] = -inf;
    bad[1][5000] = std::numeric_limits<float>::max();
    Audio out = plug.Play(bad, 512);
    Plug clean(f);
    for (int b = 0; b < kBands; ++b) clean.Set(BandParam(0, b, kBandGain), b % 2 ? 9 : -9);
    clean.Start(48000);
    const Audio good = clean.Play(Noise(48000), 512);
    double after = 0;
    for (size_t i = 40000; i < 48000; ++i) after = std::max(after, std::fabs(double(out[0][i]) - good[0][i]));
    bool finite = true;
    for (float v : out[0]) finite = finite && std::isfinite(v);
    Check(finite && after < 1e-3, "NaN and infinity in the input do not stay in the filters");

    // everything moves at once
    std::mt19937 rng(5);
    std::vector<Change> changes;
    for (uint32_t t = 0; t < 480000; t += 1 + rng() % 200)
    {
        const uint32_t id = rng() % 40 == 0 ? uint32_t(kParamSnapshot) : SnapshotParam(int(rng() % kSnapshots), int(rng() % kParamsPerSnapshot));
        changes.push_back({t, id, FromNorm(id, double(rng() % 1001) / 1000)});
    }
    Plug wild(f);
    wild.Start(48000);
    Check(Finite(wild.Play(Noise(480000), 333, changes)), Fmt("%d random changes in 10 s: always finite", int(changes.size())));

    // silence after sound: no denormals, and quiet in the end
    Audio tail = Noise(480000);
    for (auto& ch : tail) std::fill(ch.begin() + 48000, ch.end(), 0.0f);
    const auto t0 = std::chrono::steady_clock::now();
    const Audio rest = plug.Play(tail, 512);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    float last = 0;
    for (size_t i = 470000; i < 480000; ++i) last = std::max(last, std::fabs(rest[0][i]));
    Check(last < 1e-6f, "after the sound comes silence");
    std::printf("       speed: 10 s of stereo with eight bands in %.0f ms (%.2f %% of one core)\n", seconds * 1000, seconds * 10);
    Check(seconds < 5, "fast enough for real time");
}

#if defined(_WIN32)
/// Something to look at in the analyzer: a chord, a bass and a little noise.
void Music(Audio& a, uint64_t at)
{
    static std::mt19937 rng(9);
    static float brown = 0;
    for (size_t i = 0; i < a[0].size(); ++i, ++at)
    {
        const double t = double(at) / 48000;
        double v = 0;
        for (double hz : {55.0, 110.0, 164.8, 220.0, 277.2, 329.6, 440.0, 659.3})
            for (int k = 1; k <= 12; ++k) v += std::sin(2 * kPi * hz * k * t + k) / (k * 1.3) * 0.02 * (0.75 + 0.25 * std::sin(t * 1.7 + hz));
        const float white = float(rng() % 20001) / 10000.0f - 1.0f;
        brown = brown * 0.98f + white * 0.02f;
        a[0][i] = float(v) + brown * 0.35f + white * 0.006f;
        a[1][i] = float(v) * 0.9f + brown * 0.3f - white * 0.006f;
    }
}

struct EditorWindowHost
{
    Plug& plug;
    const clap_plugin_gui* gui;
    HWND parent = nullptr, child = nullptr;
    OutEvents told;
    uint64_t at = 0;

    // The mouse here is made of messages, and the desktop goes on around it: the real mouse is
    // elsewhere, so Windows would say that it left, and another window may take the focus while a
    // button is held, which ends a drag. The editor is not told of either.
    static inline WNDPROC s_editorProc = nullptr;
    static LRESULT CALLBACK OnlyTheTest(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        const bool desktop = m == WM_MOUSELEAVE || m == WM_KILLFOCUS || m == WM_CANCELMODE || m == WM_CAPTURECHANGED;
        return desktop ? 0 : CallWindowProcW(s_editorProc, h, m, w, l);
    }

    /// hidden: for the tests, off the screen and with the mouse of Move() and the like.
    EditorWindowHost(Plug& p, bool hidden, double scale = 1) : plug(p), gui(static_cast<const clap_plugin_gui*>(p.p->get_extension(p.p, CLAP_EXT_GUI)))
    {
        Check(gui && gui->create(plug.p, CLAP_WINDOW_API_WIN32, false), "the editor is created");
        if (!gui) return;
        gui->set_scale(plug.p, scale);
        uint32_t w = 0, h = 0;
        gui->get_size(plug.p, &w, &h);
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"opeq_test_host_window";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        RECT rc{0, 0, LONG(w), LONG(h)};
        AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
        parent = CreateWindowExW(0, wc.lpszClassName, L"opeq_test_host", WS_OVERLAPPEDWINDOW, hidden ? -8000 : 60, 60, rc.right - rc.left, rc.bottom - rc.top, nullptr,
                                 nullptr, wc.hInstance, nullptr);
        ShowWindow(parent, SW_SHOWNOACTIVATE);
        clap_window win{};
        win.api = CLAP_WINDOW_API_WIN32;
        win.win32 = parent;
        Check(gui->set_parent(plug.p, &win), "and put into a window");
        gui->show(plug.p);
        child = GetWindow(parent, GW_CHILD);
        if (hidden && child)
            s_editorProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&OnlyTheTest)));
    }
    ~EditorWindowHost()
    {
        if (!gui) return;
        if (s_editorProc && IsWindow(child)) SetWindowLongPtrW(child, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(s_editorProc));
        s_editorProc = nullptr;
        gui->hide(plug.p);
        gui->destroy(plug.p);
        if (IsWindow(parent)) DestroyWindow(parent);
    }
    /// Runs the window and the sound.
    void Run(double seconds)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(seconds * 1000));
        Audio a(2, std::vector<float>(480));
        while (std::chrono::steady_clock::now() < end && IsWindow(parent))
        {
            Music(a, at);
            at += 480;
            plug.Play(a, 480, {}, &told);
            const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
            do
            {
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < next);
        }
    }
    void Mouse(UINT message, int x, int y, WPARAM keys = 0) { PostMessageW(child, message, keys, MAKELPARAM(x, y)); }
    void Move(int x, int y, WPARAM keys = 0)
    {
        Mouse(WM_MOUSEMOVE, x, y, keys);
        Run(0.06);
    }
    void Drag(int x0, int y0, int x1, int y1)
    {
        Move(x0, y0);
        Mouse(WM_LBUTTONDOWN, x0, y0, MK_LBUTTON);
        Run(0.06);
        for (int i = 1; i <= 8; ++i) Move(x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8, MK_LBUTTON);
        Mouse(WM_LBUTTONUP, x1, y1);
        Run(0.4); // longer than a double click
    }
    void Click(int x, int y) { Drag(x, y, x, y); }
};

/// The editor at its default size and 100 %; the places are those of EditorUi::Frame.
void Editor(const clap_plugin_factory* f)
{
    Plug plug(f);
    plug.Start(48000);
    EditorWindowHost w(plug, true);
    if (!w.child) return Check(false, "the editor has a window");
    w.Run(0.5);
    const double left = 12 + 66 + 10 + 10, width = 1000 - (12 + 66 + 10) - 142 - 10 - 12 - 20, plotH = 620 - 48 - 194 - 10 - 12 - 20;
    auto nodeX = [&](double pos) { return int(left + width * pos); };
    auto nodeY = [&](double db) { return int(48 + plotH * (0.5 - db / 48)); };

    const uint32_t freq = BandParam(0, 2, kBandFreq), gain = BandParam(0, 2, kBandGain), q = BandParam(0, 2, kBandQ);
    w.Drag(nodeX(0.36), nodeY(0), nodeX(0.5), nodeY(9));
    Check(std::fabs(plug.Get(freq) - 0.5) < 0.01 && std::fabs(plug.Get(gain) - 9) < 0.5,
          Fmt("dragging node 3 sets its frequency and gain (%s, %s)", plug.Text(freq, plug.Get(freq)).c_str(), plug.Text(gain, plug.Get(gain)).c_str()));
    Check(w.told.values.count(freq) && w.told.values[freq] == plug.Get(freq) && w.told.values[gain] == plug.Get(gain), "the host hears the values");
    Check(w.told.begins == 2 && w.told.ends == 2, Fmt("in one gesture each (%d begun, %d ended)", w.told.begins, w.told.ends));

    POINT p{nodeX(0.5), nodeY(9)};
    ClientToScreen(w.child, &p);
    const double before = plug.Get(q);
    w.Move(nodeX(0.5), nodeY(9));
    PostMessageW(w.child, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(p.x, p.y));
    w.Run(0.2);
    Check(plug.Get(q) > before, "the wheel over a node raises Q");

    // a node that is not the selected one: grabbing it also selects it
    const int begun = w.told.begins, ended = w.told.ends;
    const double pos4 = plug.Get(BandParam(0, 3, kBandFreq));
    w.Drag(nodeX(pos4), nodeY(0), nodeX(pos4), nodeY(-6));
    Check(std::fabs(plug.Get(BandParam(0, 3, kBandGain)) + 6) < 0.5, Fmt("dragging node 4 sets its gain (%s)", plug.Text(BandParam(0, 3, kBandGain), plug.Get(BandParam(0, 3, kBandGain))).c_str()));
    Check(w.told.begins - begun == 2 && w.told.ends - ended == 2, Fmt("in one gesture each (%d begun, %d ended)", w.told.begins - begun, w.told.ends - ended));

    w.Click(12 + 172 + 29 + 13, 24); // snapshot B
    Check(plug.Get(kParamSnapshot) == 1, "a click on B switches the snapshot");
    w.Click(12 + 172 + 13, 24);
    Check(plug.Get(kParamSnapshot) == 0, "and A switches back");
    w.Click(1000 - 12 - 33, 24);
    Check(plug.Get(kParamBypass) == 1, "Bypass bypasses");
    w.Click(1000 - 12 - 33, 24);
    Check(plug.Get(kParamBypass) == 0, "and back");

    const int bandW = int((1000 - 88 - 142 - 22 - 35) / 8.0), bandsY = 620 - 12 - 194;
    w.Click(88 + 6 + 11, bandsY + 19);
    Check(plug.Get(BandParam(0, 0, kBandOn)) == 0, "the number of band 1 switches it off");
    w.Drag(88 + bandW / 2, bandsY + 34 + 53 + 20, 88 + bandW / 2, bandsY + 34 + 53 + 20 - 45);
    Check(std::fabs(plug.Get(BandParam(0, 0, kBandGain)) - 9) < 1, Fmt("its gain knob turns (%.1f dB)", plug.Get(BandParam(0, 0, kBandGain))));

    // the volumes are linked
    const int faderY = 48 + 36 + 9 + (620 - 48 - 12 - 36 - 70 - 18) / 2;
    w.Drag(1000 - 12 - 142 + 26, faderY, 1000 - 12 - 142 + 26, faderY + 60);
    const double l = plug.Get(SnapshotParam(0, kFieldVolumeL)), r = plug.Get(SnapshotParam(0, kFieldVolumeR));
    Check(l < -3 && std::fabs(l - r) < 1e-9, Fmt("the linked faders move together (%.1f, %.1f dB)", l, r));
    Check(w.told.begins == w.told.ends, "every gesture is ended");
    std::string why;
    uint32_t cw = 1300, ch = 800;
    Check(w.gui->set_size(plug.p, cw, ch) && w.gui->get_size(plug.p, &cw, &ch) && cw == 1300 && ch == 800, "the window can be resized");
    w.Run(0.3);
}

/// Settings that show what the plug-in does, for pictures.
void Demo(Plug& plug)
{
    struct B
    {
        double hz, gain, q;
        FilterType type;
        bool on;
    };
    const B bands[kBands] = {{32, -4, 0.5, FilterType::HighPass, true}, {95, 4.5, 0.42, FilterType::LowShelf, true}, {240, -5, 0.36, FilterType::Peak, true},
                             {560, 3.2, 0.3, FilterType::Peak, true},   {1150, 0, 0.62, FilterType::Notch, false},   {2900, 7.5, 0.33, FilterType::Peak, true},
                             {6200, -3.5, 0.5, FilterType::Peak, true}, {11000, 5, 0.42, FilterType::HighShelf, true}};
    for (int b = 0; b < kBands; ++b)
    {
        plug.Set(BandParam(0, b, kBandFreq), FreqNorm(bands[b].hz));
        plug.Set(BandParam(0, b, kBandGain), bands[b].gain);
        plug.Set(BandParam(0, b, kBandQ), bands[b].q);
        plug.Set(BandParam(0, b, kBandType), int(bands[b].type));
        plug.Set(BandParam(0, b, kBandOn), bands[b].on);
    }
}
#endif
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: opeq_test_host <plugin.clap> [--editor] [--gui seconds [--scale factor]]\n");
        return 2;
    }
    const fs::path path = fs::u8path(argv[1]);
    bool editor = false;
    double guiSeconds = 0, scale = 1;
    for (int i = 2; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--editor")) editor = true;
        else if (!std::strcmp(argv[i], "--gui") && i + 1 < argc) guiSeconds = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc) scale = std::atof(argv[++i]);
    }
    const clap_plugin_entry* entry = LoadEntry(path);
    Check(entry && entry->init(path.u8string().c_str()), "the plug-in loads");
    if (!entry) return Finish();
    const auto* factory = static_cast<const clap_plugin_factory*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    Check(factory && factory->get_plugin_count(factory) == 1, "one plug-in in the file");
    const clap_plugin_descriptor* desc = factory->get_plugin_descriptor(factory, 0);
    std::printf("       %s %s (%s)\n", desc->name, desc->version, desc->id);

    if (!editor && guiSeconds <= 0)
    {
        Parameters(factory);
        Processing(factory);
        State(factory);
        Channels(factory);
        SampleRates(factory);
        Clicks(factory);
        Trouble(factory);
    }
#if defined(_WIN32)
    if (editor) Editor(factory);
    if (guiSeconds > 0)
    {
        Plug plug(factory);
        Demo(plug);
        plug.Start(48000);
        EditorWindowHost w(plug, false, scale);
        w.Run(guiSeconds);
    }
#endif
    entry->deinit();
    return Finish();
}
