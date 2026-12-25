#include "eq_plugin.h"

#include "editor_platform.h"
#include "editor_window.h"
#include "plugin_info.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace opeq
{

namespace
{
const char* const kFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_EQUALIZER, CLAP_PLUGIN_FEATURE_STEREO,
                                 CLAP_PLUGIN_FEATURE_MONO, nullptr};

const clap_plugin_descriptor kDescriptor = {
    CLAP_VERSION_INIT,
    OPEQ_ID,
    OPEQ_NAME,
    OPEQ_VENDOR,
    OPEQ_URL,
    "", // manual_url
    "", // support_url
    OPEQ_VERSION,
    "Eight-band parametric equalizer with eight snapshots, a depth control and a spectrum analyzer.",
    kFeatures,
};

// ---- the interface size: the user's, for every instance and project

fs::path SettingsFile()
{
    const std::string folder = platform::SettingsFolder();
    return folder.empty() ? fs::path() : fs::u8path(folder) / "settings.txt";
}

double g_uiZoom = 0; // read once per process

double LoadUiZoom()
{
    if (g_uiZoom > 0) return g_uiZoom;
    g_uiZoom = 1;
    const fs::path file = SettingsFile();
    if (file.empty()) return g_uiZoom;
    std::ifstream in(file);
    std::string key;
    double v = 0;
    while (in >> key >> v)
        if (key == "ui_size" && std::isfinite(v)) g_uiZoom = std::clamp(v, 0.75, 2.5);
    return g_uiZoom;
}

void SaveUiZoom(double zoom)
{
    g_uiZoom = zoom;
    const fs::path file = SettingsFile();
    if (file.empty()) return;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream(file, std::ios::trunc) << "ui_size " << zoom << "\n";
}
} // namespace

// =====================================================================================
// C callbacks -> EqPlugin methods
// =====================================================================================

struct PluginCallbacks
{
    static bool init(const clap_plugin* p) { return EqPlugin::From(p)->Init(); }
    static void destroy(const clap_plugin* p) { delete EqPlugin::From(p); }
    static bool activate(const clap_plugin* p, double sr, uint32_t minFrames, uint32_t maxFrames)
    {
        return EqPlugin::From(p)->Activate(sr, minFrames, maxFrames);
    }
    static void deactivate(const clap_plugin* p) { EqPlugin::From(p)->Deactivate(); }
    static bool start_processing(const clap_plugin*) { return true; }
    static void stop_processing(const clap_plugin*) {}
    static void reset(const clap_plugin* p)
    {
        EqPlugin::From(p)->m_eq.Reset();
    }
    static clap_process_status process(const clap_plugin* p, const clap_process* pr) { return EqPlugin::From(p)->Process(pr); }
    static const void* get_extension(const clap_plugin* p, const char* id) { return EqPlugin::From(p)->GetExtension(id); }
    static void on_main_thread(const clap_plugin*) {}

    // ---- audio ports: one in, one out, both stereo or both mono
    static uint32_t audio_ports_count(const clap_plugin*, bool) { return 1; }
    static bool audio_ports_get(const clap_plugin* p, uint32_t index, bool isInput, clap_audio_port_info* info)
    {
        if (index != 0) return false;
        const int channels = EqPlugin::From(p)->m_channels;
        std::memset(info, 0, sizeof *info);
        info->id = isInput ? 0 : 1;
        std::snprintf(info->name, sizeof info->name, "%s", isInput ? "Input" : "Output");
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = uint32_t(channels);
        info->port_type = channels == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
        info->in_place_pair = isInput ? 1 : 0;
        return true;
    }
    static bool can_apply_configuration(const clap_plugin* p, const clap_audio_port_configuration_request* r, uint32_t n)
    {
        uint32_t channels = 0;
        return EqPlugin::From(p)->CanUseChannels(r, n, &channels);
    }
    static bool apply_configuration(const clap_plugin* p, const clap_audio_port_configuration_request* r, uint32_t n)
    {
        EqPlugin* self = EqPlugin::From(p);
        uint32_t channels = 0;
        if (self->m_active || !self->CanUseChannels(r, n, &channels)) return false;
        self->m_channels = int(channels);
        return true;
    }

    // ---- parameters
    static uint32_t params_count(const clap_plugin*) { return uint32_t(kHostParams); }
    static bool params_get_info(const clap_plugin* p, uint32_t index, clap_param_info* info) { return EqPlugin::From(p)->ParamsGetInfo(index, info); }
    static bool params_get_value(const clap_plugin* p, clap_id id, double* value)
    {
        if (!IsHostParam(id)) return false;
        *value = EqPlugin::From(p)->Value(id);
        return true;
    }
    static bool params_value_to_text(const clap_plugin* p, clap_id id, double value, char* out, uint32_t size)
    {
        if (!IsHostParam(id)) return false;
        std::snprintf(out, size, "%s", ParamText(id, value, EqPlugin::From(p)->TypeFor(id)).c_str());
        return true;
    }
    static bool params_text_to_value(const clap_plugin* p, clap_id id, const char* text, double* value)
    {
        return IsHostParam(id) && ParamFromText(id, text, EqPlugin::From(p)->TypeFor(id), value);
    }
    static void params_flush(const clap_plugin* p, const clap_input_events* in, const clap_output_events* out) { EqPlugin::From(p)->ParamsFlush(in, out); }
    static bool IsHostParam(clap_id id)
    {
        const auto kind = Describe(id).kind;
        return kind != ParamRef::None && kind != ParamRef::Analyzer;
    }

    // ---- state
    static bool state_save(const clap_plugin* p, const clap_ostream* stream)
    {
        const std::string s = EqPlugin::From(p)->SaveState();
        for (size_t done = 0; done < s.size();)
        {
            const int64_t n = stream->write(stream, s.data() + done, s.size() - done);
            if (n <= 0) return false;
            done += size_t(n);
        }
        return true;
    }
    static bool state_load(const clap_plugin* p, const clap_istream* stream)
    {
        std::string s;
        char buf[4096];
        for (;;)
        {
            const int64_t n = stream->read(stream, buf, sizeof buf);
            if (n < 0) return false;
            if (n == 0) break;
            s.append(buf, size_t(n));
            if (s.size() > (1u << 20)) return false; // not our state
        }
        return EqPlugin::From(p)->LoadState(s);
    }

    /// Filters ring on after the input stops, the narrow low ones for seconds.
    static uint32_t tail_get(const clap_plugin* p) { return uint32_t(EqPlugin::From(p)->SampleRate() * 5.0); }
    static uint32_t latency_get(const clap_plugin*) { return 0; }

    // ---- GUI
    static bool gui_is_api_supported(const clap_plugin*, const char* api, bool isFloating)
    {
        return !isFloating && api && EditorWindow::PlatformApi() && std::strcmp(api, EditorWindow::PlatformApi()) == 0;
    }
    static bool gui_get_preferred_api(const clap_plugin*, const char** api, bool* isFloating)
    {
        if (!EditorWindow::PlatformApi()) return false;
        *api = EditorWindow::PlatformApi();
        *isFloating = false;
        return true;
    }
    static bool gui_create(const clap_plugin* p, const char* api, bool isFloating) { return EqPlugin::From(p)->GuiCreate(api, isFloating); }
    static void gui_destroy(const clap_plugin* p)
    {
        EqPlugin::From(p)->m_editorOpen.store(false, std::memory_order_relaxed);
        EqPlugin::From(p)->m_editor.reset();
    }
    static bool gui_set_scale(const clap_plugin* p, double scale) { return EqPlugin::From(p)->GuiSetScale(scale); }
    static bool gui_get_size(const clap_plugin* p, uint32_t* w, uint32_t* h) { return EqPlugin::From(p)->GuiGetSize(w, h); }
    static bool gui_can_resize(const clap_plugin*) { return true; }
    static bool gui_get_resize_hints(const clap_plugin*, clap_gui_resize_hints* hints)
    {
        *hints = {true, true, false, 0, 0};
        return true;
    }
    static bool gui_adjust_size(const clap_plugin* p, uint32_t* w, uint32_t* h) { return EqPlugin::From(p)->GuiAdjustSize(w, h); }
    static bool gui_set_size(const clap_plugin* p, uint32_t w, uint32_t h) { return EqPlugin::From(p)->GuiSetSize(w, h); }
    static bool gui_set_parent(const clap_plugin* p, const clap_window* window)
    {
        EqPlugin* self = EqPlugin::From(p);
        return self->m_editor && self->m_editor->SetParent(window);
    }
    static bool gui_set_transient(const clap_plugin*, const clap_window*) { return false; }
    static void gui_suggest_title(const clap_plugin*, const char*) {}
    static bool gui_show(const clap_plugin* p)
    {
        EqPlugin* self = EqPlugin::From(p);
        if (!self->m_editor) return false;
        self->m_editor->Show(true);
        return true;
    }
    static bool gui_hide(const clap_plugin* p)
    {
        EqPlugin* self = EqPlugin::From(p);
        if (!self->m_editor) return false;
        self->m_editor->Show(false);
        return true;
    }
};

namespace
{
using C = PluginCallbacks;
const clap_plugin_audio_ports kAudioPorts = {C::audio_ports_count, C::audio_ports_get};
const clap_plugin_configurable_audio_ports kConfigurablePorts = {C::can_apply_configuration, C::apply_configuration};
const clap_plugin_params kParams = {C::params_count,         C::params_get_info,      C::params_get_value,
                                    C::params_value_to_text, C::params_text_to_value, C::params_flush};
const clap_plugin_state kState = {C::state_save, C::state_load};
const clap_plugin_tail kTail = {C::tail_get};
const clap_plugin_latency kLatency = {C::latency_get};
const clap_plugin_gui kGui = {C::gui_is_api_supported, C::gui_get_preferred_api, C::gui_create,        C::gui_destroy, C::gui_set_scale,
                              C::gui_get_size,         C::gui_can_resize,        C::gui_get_resize_hints, C::gui_adjust_size, C::gui_set_size,
                              C::gui_set_parent,       C::gui_set_transient,     C::gui_suggest_title, C::gui_show,    C::gui_hide};
} // namespace

// =====================================================================================
// lifetime
// =====================================================================================

const clap_plugin_descriptor* EqPlugin::Descriptor() { return &kDescriptor; }

const clap_plugin* EqPlugin::Create(const clap_host* host) { return &(new EqPlugin(host))->m_plugin; }

EqPlugin::EqPlugin(const clap_host* host) : m_host(host)
{
    m_plugin.desc = &kDescriptor;
    m_plugin.plugin_data = this;
    m_plugin.init = PluginCallbacks::init;
    m_plugin.destroy = PluginCallbacks::destroy;
    m_plugin.activate = PluginCallbacks::activate;
    m_plugin.deactivate = PluginCallbacks::deactivate;
    m_plugin.start_processing = PluginCallbacks::start_processing;
    m_plugin.stop_processing = PluginCallbacks::stop_processing;
    m_plugin.reset = PluginCallbacks::reset;
    m_plugin.process = PluginCallbacks::process;
    m_plugin.get_extension = PluginCallbacks::get_extension;
    m_plugin.on_main_thread = PluginCallbacks::on_main_thread;
    for (uint32_t id = 0; id < uint32_t(kLegacyParams); ++id) m_params[id].store(DefaultOf(id), std::memory_order_relaxed);
}

EqPlugin::~EqPlugin()
{
    m_editor.reset();
    m_hostRequests.Shutdown();
}

bool EqPlugin::Init()
{
    m_hostRequests.Init(m_host, false); // see clap_host_requests.h for the hosts that crash on some requests
    if (m_host && m_host->get_extension) m_hostGui = static_cast<const clap_host_gui*>(m_host->get_extension(m_host, CLAP_EXT_GUI));
    m_uiZoom = LoadUiZoom();
    return true;
}

bool EqPlugin::Activate(double sampleRate, uint32_t /*minFrames*/, uint32_t /*maxFrames*/)
{
    if (!(sampleRate > 0)) return false;
    m_sampleRate.store(sampleRate, std::memory_order_relaxed);
    m_eq.Prepare(sampleRate);
    m_playing = -1;
    m_active = true;
    return true;
}

const void* EqPlugin::GetExtension(const char* id)
{
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kAudioPorts;
    if (!std::strcmp(id, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS) || !std::strcmp(id, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS_COMPAT)) return &kConfigurablePorts;
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kParams;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &kState;
    if (!std::strcmp(id, CLAP_EXT_TAIL)) return &kTail;
    if (!std::strcmp(id, CLAP_EXT_LATENCY)) return &kLatency;
    if (!std::strcmp(id, CLAP_EXT_GUI) && EditorWindow::PlatformApi()) return &kGui;
    return nullptr;
}

bool EqPlugin::CanUseChannels(const clap_audio_port_configuration_request* requests, uint32_t count, uint32_t* channels) const
{
    // both ports have the same width; a port nobody asks about would keep its own
    uint32_t in = uint32_t(m_channels), out = in;
    if (!requests || count == 0) return false;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto& r = requests[i];
        if (r.port_index != 0 || (r.channel_count != 1 && r.channel_count != 2)) return false;
        if (r.port_type && std::strcmp(r.port_type, r.channel_count == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO) != 0) return false;
        (r.is_input ? in : out) = r.channel_count;
    }
    if (in != out) return false;
    *channels = in;
    return true;
}

// =====================================================================================
// audio
// =====================================================================================

Snapshot EqPlugin::ReadSnapshot(int s) const
{
    Snapshot r;
    r.depth = Value(SnapshotParam(s, kFieldDepth));
    r.volume[0] = Value(SnapshotParam(s, kFieldVolumeL));
    r.volume[1] = Value(SnapshotParam(s, kFieldVolumeR));
    for (int b = 0; b < kBands; ++b)
    {
        BandSettings& band = r.bands[size_t(b)];
        band.freq = Value(BandParam(s, b, kBandFreq));
        band.gain = Value(BandParam(s, b, kBandGain));
        band.q = Value(BandParam(s, b, kBandQ));
        band.on = Value(BandParam(s, b, kBandOn)) > 0.5;
        band.type = FilterType(int(Value(BandParam(s, b, kBandType))));
    }
    return r;
}

FilterType EqPlugin::TypeFor(uint32_t id) const
{
    const ParamRef r = Describe(id);
    if (r.kind < ParamRef::Freq) return FilterType::Peak;
    return FilterType(int(Value(BandParam(r.snapshot, r.band, kBandType))));
}

void EqPlugin::UpdateTarget()
{
    const int s = CurrentSnapshot();
    const bool replaced = m_jump.exchange(false, std::memory_order_acquire);
    m_eq.SetTarget(ReadSnapshot(s), Value(kParamBypass) > 0.5, replaced || (m_playing >= 0 && s != m_playing));
    m_playing = s;
}

void EqPlugin::HandleEvent(const clap_event_header* ev)
{
    if (ev->space_id != CLAP_CORE_EVENT_SPACE_ID || ev->type != CLAP_EVENT_PARAM_VALUE) return;
    const auto* pv = reinterpret_cast<const clap_event_param_value*>(ev);
    if (PluginCallbacks::IsHostParam(pv->param_id)) m_params[pv->param_id].store(ClampParam(pv->param_id, pv->value), std::memory_order_relaxed);
}

clap_process_status EqPlugin::Process(const clap_process* pr)
{
    FlushUiEvents(pr->out_events);
    const uint32_t frames = pr->frames_count;
    const uint32_t events = pr->in_events ? pr->in_events->size(pr->in_events) : 0;
    const bool audio = pr->audio_inputs_count >= 1 && pr->audio_outputs_count >= 1 && pr->audio_inputs[0].data32 && pr->audio_outputs[0].data32 &&
                       pr->audio_inputs[0].channel_count >= 1 && pr->audio_outputs[0].channel_count >= 1;
    if (!audio)
    {
        for (uint32_t i = 0; i < events; ++i) HandleEvent(pr->in_events->get(pr->in_events, i));
        return frames == 0 ? CLAP_PROCESS_CONTINUE : CLAP_PROCESS_ERROR;
    }
    const int channels = int(std::min({pr->audio_inputs[0].channel_count, pr->audio_outputs[0].channel_count, 2u}));
    const float* const* in = pr->audio_inputs[0].data32;
    float* const* out = pr->audio_outputs[0].data32;

    const bool watch = m_editorOpen.load(std::memory_order_relaxed);
    const int analyzer = AnalyzerMode();
    if (watch && analyzer == 0) m_tap.Write(in, channels, frames); // before the output overwrites it

    uint32_t pos = 0, next = 0;
    while (pos < frames || next < events)
    {
        while (next < events)
        {
            const clap_event_header* ev = pr->in_events->get(pr->in_events, next);
            if (ev->time > pos && pos < frames) break;
            HandleEvent(ev);
            ++next;
        }
        uint32_t end = frames;
        if (next < events) end = std::min(frames, pr->in_events->get(pr->in_events, next)->time);
        if (end <= pos) continue; // events after the last sample
        UpdateTarget();
        const float* i[2];
        float* o[2];
        for (int ch = 0; ch < channels; ++ch)
        {
            i[ch] = in[ch] + pos;
            o[ch] = out[ch] + pos;
        }
        m_eq.Process(i, o, channels, end - pos);
        pos = end;
    }
    pr->audio_outputs[0].constant_mask = 0;

    if (watch)
    {
        if (analyzer == 1) m_tap.Write(out, channels, frames);
        for (int ch = 0; ch < 2; ++ch) m_meters[size_t(ch)].Write(out[std::min(ch, channels - 1)], frames);
    }
    return CLAP_PROCESS_CONTINUE;
}

// =====================================================================================
// parameters
// =====================================================================================

bool EqPlugin::ParamsGetInfo(uint32_t index, clap_param_info* info) const
{
    if (index >= uint32_t(kHostParams)) return false;
    const uint32_t id = HostParamId(int(index));
    const ParamRef ref = Describe(id);
    const ParamRange range = RangeOf(ref.kind, ref.band);
    std::memset(info, 0, sizeof *info);
    info->id = id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE;
    if (range.stepped) info->flags |= CLAP_PARAM_IS_STEPPED;
    if (ref.kind == ParamRef::Type || ref.kind == ParamRef::Snapshot) info->flags |= CLAP_PARAM_IS_ENUM;
    if (ref.kind == ParamRef::Bypass) info->flags |= CLAP_PARAM_IS_BYPASS;
    std::snprintf(info->name, sizeof info->name, "%s", ParamName(id).c_str());
    std::snprintf(info->module, sizeof info->module, "%s", ParamModule(id).c_str());
    info->min_value = range.min;
    info->max_value = range.max;
    info->default_value = range.def;
    return true;
}

void EqPlugin::ParamsFlush(const clap_input_events* in, const clap_output_events* out)
{
    const uint32_t n = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < n; ++i) HandleEvent(in->get(in, i));
    FlushUiEvents(out);
}

void EqPlugin::PushUiEvent(UiEvent::Type type, uint32_t param)
{
    const uint32_t w = m_uiWrite.load(std::memory_order_relaxed);
    if (w - m_uiRead.load(std::memory_order_acquire) >= kUiQueueSize) return; // the host takes nothing; drop
    m_uiQueue[w % kUiQueueSize] = UiEvent{type, param};
    m_uiWrite.store(w + 1, std::memory_order_release);
}

void EqPlugin::FlushUiEvents(const clap_output_events* out)
{
    uint32_t r = m_uiRead.load(std::memory_order_relaxed);
    const uint32_t w = m_uiWrite.load(std::memory_order_acquire);
    for (; r != w; ++r)
    {
        const UiEvent ev = m_uiQueue[r % kUiQueueSize];
        if (!out) continue;
        if (ev.type == UiEvent::Value)
        {
            clap_event_param_value pv{};
            pv.header.size = sizeof pv;
            pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pv.header.type = CLAP_EVENT_PARAM_VALUE;
            pv.param_id = ev.param;
            pv.note_id = pv.port_index = pv.channel = pv.key = -1;
            // The value now, not the one at the time of the change: the queue can sit for a while,
            // and the host may have set the parameter since.
            pv.value = Value(ev.param);
            out->try_push(out, &pv.header);
        }
        else
        {
            clap_event_param_gesture g{};
            g.header.size = sizeof g;
            g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = uint16_t(ev.type == UiEvent::GestureBegin ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END);
            g.param_id = ev.param;
            out->try_push(out, &g.header);
        }
    }
    m_uiRead.store(r, std::memory_order_release);
}

void EqPlugin::BeginGesture(uint32_t id)
{
    PushUiEvent(UiEvent::GestureBegin, id);
    m_hostRequests.RequestParamFlush();
}

void EqPlugin::SetFromUi(uint32_t id, double value)
{
    value = ClampParam(id, value);
    if (value == Value(id)) return;
    m_params[id].store(value, std::memory_order_relaxed);
    PushUiEvent(UiEvent::Value, id);
    m_hostRequests.RequestParamFlush();
}

void EqPlugin::EndGesture(uint32_t id)
{
    PushUiEvent(UiEvent::GestureEnd, id);
    m_hostRequests.RequestParamFlush();
    m_hostRequests.MarkDirty();
}

void EqPlugin::ChangeFromUi(uint32_t id, double value)
{
    BeginGesture(id);
    SetFromUi(id, value);
    EndGesture(id);
}

// =====================================================================================
// snapshots, presets, state (main thread)
// =====================================================================================

void EqPlugin::ValuesReplaced()
{
    m_jump.store(true, std::memory_order_release);
    m_hostRequests.RescanParams(CLAP_PARAM_RESCAN_VALUES);
    m_hostRequests.MarkDirty();
}

void EqPlugin::CopySnapshot(int from, int to)
{
    if (from == to) return;
    for (int f = 0; f < kParamsPerSnapshot; ++f) m_params[SnapshotParam(to, f)].store(Value(SnapshotParam(from, f)), std::memory_order_relaxed);
    ValuesReplaced();
}

void EqPlugin::ResetSnapshot(int s)
{
    for (int f = 0; f < kParamsPerSnapshot; ++f) m_params[SnapshotParam(s, f)].store(DefaultOf(SnapshotParam(s, f)), std::memory_order_relaxed);
    ValuesReplaced();
}

bool EqPlugin::LoadPreset(const std::string& path, std::string& message)
{
    const fs::path file = fs::u8path(path);
    std::ifstream in(file, std::ios::binary);
    if (!in)
    {
        message = "The file could not be opened.";
        return false;
    }
    std::string bytes;
    char buf[4096];
    while (in.read(buf, sizeof buf) || in.gcount() > 0)
    {
        bytes.append(buf, size_t(in.gcount()));
        if (bytes.size() > (4u << 20)) break; // far more than any preset
    }
    std::vector<float> norm;
    std::string name;
    if (!ReadPreset(bytes, norm, name, message)) return false;
    // the bypass is the host's business, not a preset's
    for (uint32_t id = kParamSnapshot; id < uint32_t(kLegacyParams); ++id)
        if (id != kParamAnalyzer) m_params[id].store(FromNorm(id, norm[id]), std::memory_order_relaxed);
    ValuesReplaced();
    message = "Opened " + file.filename().u8string();
    return true;
}

bool EqPlugin::SavePreset(const std::string& path, std::string& message)
{
    const fs::path file = fs::u8path(path);
    std::vector<float> norm(size_t(kLegacyParams), 0.0f);
    for (uint32_t id = kParamSnapshot; id < uint32_t(kLegacyParams); ++id) norm[id] = float(ToNorm(id, Value(id)));
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    const std::string bytes = WriteFxp(norm, file.stem().u8string());
    out.write(bytes.data(), std::streamsize(bytes.size()));
    out.close();
    const bool ok = bool(out);
    message = ok ? "Saved " + file.filename().u8string() : "The file could not be written.";
    return ok;
}

void EqPlugin::SetAnalyzerMode(int mode)
{
    m_params[kParamAnalyzer].store(ClampParam(kParamAnalyzer, mode), std::memory_order_relaxed);
    m_hostRequests.MarkDirty();
}

void EqPlugin::SetLinkVolumes(bool on)
{
    m_linkVolumes = on;
    m_hostRequests.MarkDirty();
}

std::string EqPlugin::SaveState() const
{
    ParamValues v;
    v.reserve(size_t(kLegacyParams));
    for (uint32_t id = kParamBypass; id < uint32_t(kLegacyParams); ++id) v.emplace_back(id, Value(id));
    v.emplace_back(kStateLinkVolumes, m_linkVolumes ? 1.0 : 0.0);
    return WriteState(v);
}

bool EqPlugin::LoadState(const std::string& bytes)
{
    ParamValues values;
    if (!ReadState(bytes, values)) return false;
    std::array<double, kLegacyParams> next;
    for (uint32_t id = 0; id < uint32_t(kLegacyParams); ++id) next[id] = DefaultOf(id);
    bool link = true;
    for (const auto& [id, v] : values)
    {
        if (id == kStateLinkVolumes) link = v > 0.5;
        else if (Describe(id).kind != ParamRef::None) next[id] = ClampParam(id, v);
    }
    for (uint32_t id = 0; id < uint32_t(kLegacyParams); ++id) m_params[id].store(next[id], std::memory_order_relaxed);
    m_linkVolumes = link;
    m_jump.store(true, std::memory_order_release);
    m_hostRequests.RescanParams(CLAP_PARAM_RESCAN_VALUES);
    return true;
}

// =====================================================================================
// GUI
// =====================================================================================

double EqPlugin::GuiScale() const
{
    const double system = EditorWindow::UsesPhysicalPixels() ? (m_hostScale > 0 ? m_hostScale : m_systemScale) : 1.0;
    return system * m_uiZoom;
}

void EqPlugin::SetUiZoom(double zoom)
{
    zoom = std::clamp(zoom, 0.75, 2.5);
    if (std::fabs(zoom - m_uiZoom) < 1e-6) return;
    m_uiZoom = zoom;
    SaveUiZoom(zoom);
    ApplyGuiScale();
}

void EqPlugin::OnSystemScale(double scale)
{
    if (scale <= 0 || std::fabs(scale - m_systemScale) < 1e-6) return;
    m_systemScale = scale;
    if (m_hostScale <= 0) ApplyGuiScale();
}

/// A new scale: the editor redraws at it and asks the host for a window as much bigger or smaller.
void EqPlugin::ApplyGuiScale()
{
    const double k = GuiScale();
    if (m_editor) m_editor->SetScale(k);
    if (!m_editor || m_sizedScale <= 0 || std::fabs(k - m_sizedScale) < 1e-6) return;
    if (!m_guiWidth || !m_guiHeight)
    {
        m_sizedScale = k; // no size from the host yet: get_size gives the default at this scale
        uint32_t w = 0, h = 0;
        GuiGetSize(&w, &h);
        if (m_hostGui && m_hostGui->request_resize && m_hostGui->request_resize(m_host, w, h)) return;
        m_editor->SetSize(w, h);
        return;
    }
    const double f = k / m_sizedScale;
    uint32_t w = uint32_t(std::lround(m_guiWidth * f)), h = uint32_t(std::lround(m_guiHeight * f));
    GuiAdjustSize(&w, &h);
    m_sizedScale = k;
    m_guiWidth = w;
    m_guiHeight = h;
    if (m_hostGui && m_hostGui->request_resize && m_hostGui->request_resize(m_host, w, h)) return; // the host calls set_size
    m_editor->SetSize(w, h);
}

bool EqPlugin::GuiCreate(const char* api, bool isFloating)
{
    if (!PluginCallbacks::gui_is_api_supported(&m_plugin, api, isFloating)) return false;
    if (m_editor) return true;
    uint32_t w = 0, h = 0;
    GuiGetSize(&w, &h);
    m_sizedScale = GuiScale();
    m_editor = EditorWindow::Create(*this, w, h, GuiScale());
    m_editorOpen.store(m_editor != nullptr, std::memory_order_relaxed);
    return m_editor != nullptr;
}

bool EqPlugin::GuiSetScale(double scale)
{
    if (!EditorWindow::UsesPhysicalPixels() || !(scale > 0)) return false;
    m_hostScale = scale;
    ApplyGuiScale();
    return true;
}

bool EqPlugin::GuiGetSize(uint32_t* width, uint32_t* height) const
{
    const double k = GuiScale();
    *width = m_guiWidth ? m_guiWidth : uint32_t(std::lround(EditorWindow::kDefaultWidth * k));
    *height = m_guiHeight ? m_guiHeight : uint32_t(std::lround(EditorWindow::kDefaultHeight * k));
    return true;
}

bool EqPlugin::GuiAdjustSize(uint32_t* width, uint32_t* height) const
{
    const double k = GuiScale();
    *width = std::max(*width, uint32_t(std::lround(EditorWindow::kMinWidth * k)));
    *height = std::max(*height, uint32_t(std::lround(EditorWindow::kMinHeight * k)));
    return true;
}

bool EqPlugin::GuiSetSize(uint32_t width, uint32_t height)
{
    GuiAdjustSize(&width, &height);
    m_guiWidth = width;
    m_guiHeight = height;
    m_sizedScale = GuiScale();
    if (m_editor) m_editor->SetSize(width, height);
    return true;
}

} // namespace opeq
