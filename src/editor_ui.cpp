#include "editor_ui.h"

#include "editor_platform.h"
#include "embedded_files.h"
#include "eq_plugin.h"
#include "plugin_info.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <utility>

namespace opeq
{

namespace
{
constexpr ImU32 Rgb(uint32_t rgb, float a = 1.0f)
{
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, int(a * 255.0f + 0.5f));
}
ImVec4 Col4(uint32_t rgb, float a = 1.0f) { return ImGui::ColorConvertU32ToFloat4(Rgb(rgb, a)); }

// a brushed light panel, ink, a dark display and one warm accent
constexpr uint32_t kPanel = 0xD7DADA;
constexpr uint32_t kPanelLight = 0xE9EBEB;
constexpr uint32_t kPanelDark = 0xBDC3C4;
constexpr uint32_t kLine = 0x9DA6A8;
constexpr uint32_t kInk = 0x1E2628;
constexpr uint32_t kInkSoft = 0x536064;
constexpr uint32_t kDisplay = 0x10242A;
constexpr uint32_t kDisplayText = 0x9CC4C9;
constexpr uint32_t kSpectrum = 0x4C9AA3;
constexpr uint32_t kCurve = 0xE4F6F4;
constexpr uint32_t kAccent = 0xFF7A2F;
constexpr uint32_t kClip = 0xE0301E;

constexpr float kViewDb = 24.0f;       ///< the graph shows +-24 dB
constexpr float kSpectrumFloor = -90;  ///< dB at the graph's bottom
constexpr double kPi = 3.14159265358979323846;

constexpr FilterType kTypes[] = {FilterType::HighPass, FilterType::LowShelf, FilterType::Peak, FilterType::Notch, FilterType::HighShelf, FilterType::LowPass};

bool IsPass(FilterType t) { return t == FilterType::HighPass || t == FilterType::LowPass; }

void Fft(std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double angle = -2.0 * kPi / double(len);
        const std::complex<double> step(std::cos(angle), std::sin(angle));
        std::complex<double> w(1, 0);
        for (size_t k = 0; k < len / 2; ++k, w *= step)
        {
            const std::complex<float> wf(w);
            for (size_t i = k; i < n; i += len)
            {
                const std::complex<float> u = a[i], v = a[i + len / 2] * wf;
                a[i] = u + v;
                a[i + len / 2] = u - v;
            }
        }
    }
}
} // namespace

EditorUi::EditorUi(EqPlugin& plugin, void* nativeWindow) : m_plugin(plugin), m_native(nativeWindow) {}

void EditorUi::SetupFontsAndStyle(float scale, float rasterizerDensity)
{
    m_scale = scale;
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    // file names in messages may be in any of these
    static const ImWchar ranges[] = {0x0020, 0x017F, 0x0370, 0x052F, 0x2010, 0x2026, 0x20AC, 0x20AC, 0x2212, 0x2212, 0};
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.RasterizerDensity = rasterizerDensity; // glyphs at the display's pixel density (Retina)
    auto add = [&](EmbeddedFile file, float px) {
        return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(file.data), int(file.size), std::round(px * scale), &cfg, ranges);
    };
    m_fontText = add(embedded::FontMedium(), 15.0f);
    m_fontSmall = add(embedded::FontMedium(), 13.0f);
    m_fontTitle = add(embedded::FontSemiBold(), 20.0f);
    m_fontStrong = add(embedded::FontSemiBold(), 15.0f);
    io.FontDefault = m_fontText;
    io.Fonts->Build();

    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowRounding = 0;
    st.PopupRounding = 4;
    st.FrameRounding = 3;
    st.WindowBorderSize = 0;
    st.PopupBorderSize = 1;
    st.WindowPadding = ImVec2(8, 8);
    st.FramePadding = ImVec2(8, 4);
    st.ItemSpacing = ImVec2(8, 5);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = Col4(kInk);
    c[ImGuiCol_TextDisabled] = Col4(kInkSoft);
    c[ImGuiCol_WindowBg] = Col4(kPanel);
    c[ImGuiCol_PopupBg] = Col4(0xF3F4F4);
    c[ImGuiCol_Border] = Col4(kLine);
    c[ImGuiCol_FrameBg] = Col4(0xFFFFFF);
    c[ImGuiCol_FrameBgHovered] = Col4(0xFFFFFF);
    c[ImGuiCol_FrameBgActive] = Col4(0xFFFFFF);
    c[ImGuiCol_Header] = Col4(kAccent, 0.25f);
    c[ImGuiCol_HeaderHovered] = Col4(kInk, 0.10f);
    c[ImGuiCol_HeaderActive] = Col4(kInk, 0.18f);
    c[ImGuiCol_Separator] = Col4(kLine);
    c[ImGuiCol_TextSelectedBg] = Col4(kAccent, 0.35f);
    c[ImGuiCol_CheckMark] = Col4(kInk);
    c[ImGuiCol_NavHighlight] = Col4(kAccent, 0.6f);
    st.ScaleAllSizes(scale);
}

// =====================================================================================
// drawing helpers and widgets
// =====================================================================================

void EditorUi::Text(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 color, const char* text, float alignX, float alignY) const
{
    const ImVec2 size = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, text);
    dl->AddText(f, f->FontSize, ImVec2(std::floor(pos.x - size.x * alignX), std::floor(pos.y - size.y * alignY)), color, text);
}

bool EditorUi::TextButton(const char* id, const char* label, Rect r, bool lit, bool enabled)
{
    ImGui::SetCursorScreenPos(ImVec2(r.x, r.y));
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(r.w, r.h));
    ImGui::EndDisabled();
    const bool hover = ImGui::IsItemHovered(), down = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a(r.x, r.y), b(r.x + r.w, r.y + r.h);
    dl->AddRectFilled(a, b, lit ? Rgb(kInk) : down ? Rgb(kPanelDark) : hover ? Rgb(0xF6F7F7) : Rgb(kPanelLight), S(3));
    dl->AddRect(a, b, lit ? Rgb(kInk) : Rgb(kLine), S(3));
    Text(dl, m_fontText, ImVec2(r.x + r.w / 2, r.y + r.h / 2), lit ? Rgb(0xFFFFFF) : Rgb(kInk, enabled ? 1.0f : 0.4f), label, 0.5f, 0.5f);
    return clicked;
}

void EditorUi::FilterIcon(ImDrawList* dl, FilterType t, Rect r, ImU32 color, float thickness) const
{
    const float l = r.x, rt = r.x + r.w, top = r.y, bot = r.y + r.h, mid = r.y + r.h / 2, cx = r.x + r.w / 2;
    dl->PathClear();
    switch (t)
    {
    case FilterType::HighPass:
        dl->PathLineTo(ImVec2(l, bot));
        dl->PathBezierCubicCurveTo(ImVec2(l + r.w * 0.25f, mid), ImVec2(l + r.w * 0.3f, top + r.h * 0.25f), ImVec2(cx + r.w * 0.1f, top + r.h * 0.25f));
        dl->PathLineTo(ImVec2(rt, top + r.h * 0.25f));
        break;
    case FilterType::LowPass:
        dl->PathLineTo(ImVec2(l, top + r.h * 0.25f));
        dl->PathLineTo(ImVec2(cx - r.w * 0.1f, top + r.h * 0.25f));
        dl->PathBezierCubicCurveTo(ImVec2(rt - r.w * 0.3f, top + r.h * 0.25f), ImVec2(rt - r.w * 0.25f, mid), ImVec2(rt, bot));
        break;
    case FilterType::LowShelf:
        dl->PathLineTo(ImVec2(l, top + r.h * 0.15f));
        dl->PathLineTo(ImVec2(l + r.w * 0.2f, top + r.h * 0.15f));
        dl->PathBezierCubicCurveTo(ImVec2(cx, top + r.h * 0.15f), ImVec2(cx, bot - r.h * 0.25f), ImVec2(rt - r.w * 0.2f, bot - r.h * 0.25f));
        dl->PathLineTo(ImVec2(rt, bot - r.h * 0.25f));
        break;
    case FilterType::HighShelf:
        dl->PathLineTo(ImVec2(l, bot - r.h * 0.25f));
        dl->PathLineTo(ImVec2(l + r.w * 0.2f, bot - r.h * 0.25f));
        dl->PathBezierCubicCurveTo(ImVec2(cx, bot - r.h * 0.25f), ImVec2(cx, top + r.h * 0.15f), ImVec2(rt - r.w * 0.2f, top + r.h * 0.15f));
        dl->PathLineTo(ImVec2(rt, top + r.h * 0.15f));
        break;
    case FilterType::Peak:
        dl->PathLineTo(ImVec2(l, bot - r.h * 0.2f));
        dl->PathBezierCubicCurveTo(ImVec2(cx - r.w * 0.12f, bot - r.h * 0.2f), ImVec2(cx - r.w * 0.14f, top), ImVec2(cx, top));
        dl->PathBezierCubicCurveTo(ImVec2(cx + r.w * 0.14f, top), ImVec2(cx + r.w * 0.12f, bot - r.h * 0.2f), ImVec2(rt, bot - r.h * 0.2f));
        break;
    case FilterType::Notch:
        dl->PathLineTo(ImVec2(l, top + r.h * 0.25f));
        dl->PathBezierCubicCurveTo(ImVec2(cx - r.w * 0.08f, top + r.h * 0.25f), ImVec2(cx - r.w * 0.08f, top + r.h * 0.4f), ImVec2(cx, bot));
        dl->PathBezierCubicCurveTo(ImVec2(cx + r.w * 0.08f, top + r.h * 0.4f), ImVec2(cx + r.w * 0.08f, top + r.h * 0.25f), ImVec2(rt, top + r.h * 0.25f));
        break;
    }
    dl->PathStroke(color, 0, thickness);
}

void EditorUi::SetLinked(uint32_t id, double value, uint32_t linked)
{
    const double before = m_plugin.Value(id);
    m_plugin.SetFromUi(id, value);
    if (linked) m_plugin.SetFromUi(linked, m_plugin.Value(linked) + m_plugin.Value(id) - before); // keeps their difference
}

void EditorUi::DragParam(uint32_t id, float perPixel, uint32_t linked)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActivated())
    {
        m_dragPosition = ToNorm(id, m_plugin.Value(id));
        m_plugin.BeginGesture(id);
        if (linked) m_plugin.BeginGesture(linked);
    }
    if (ImGui::IsItemActive() && io.MouseDelta.y != 0)
    {
        m_dragPosition = std::clamp(m_dragPosition - io.MouseDelta.y * perPixel * (io.KeyShift ? 0.1 : 1.0), 0.0, 1.0);
        SetLinked(id, FromNorm(id, m_dragPosition), linked);
    }
    if (ImGui::IsItemDeactivated())
    {
        m_plugin.EndGesture(id);
        if (linked) m_plugin.EndGesture(linked);
    }
    if (!ImGui::IsItemHovered()) return;
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsMouseDoubleClicked(0))
    {
        m_dragPosition = ToNorm(id, DefaultOf(id));
        SetLinked(id, DefaultOf(id), linked);
    }
    if (ImGui::IsMouseClicked(1)) OpenValueEntry(id);
    if (io.MouseWheel != 0 && !ImGui::IsItemActive())
    {
        m_plugin.BeginGesture(id);
        if (linked) m_plugin.BeginGesture(linked);
        SetLinked(id, FromNorm(id, ToNorm(id, m_plugin.Value(id)) + io.MouseWheel * (io.KeyShift ? 0.002 : 0.02)), linked);
        m_plugin.EndGesture(id);
        if (linked) m_plugin.EndGesture(linked);
    }
}

void EditorUi::OpenValueEntry(uint32_t id)
{
    m_entryId = id;
    m_entryOpen = true;
    std::snprintf(m_entryText, sizeof m_entryText, "%s", ParamText(id, m_plugin.Value(id), m_plugin.TypeFor(id)).c_str());
}

void EditorUi::DrawValueEntry()
{
    if (m_entryOpen)
    {
        ImGui::OpenPopup("value");
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    }
    if (!ImGui::BeginPopup("value")) return;
    ImGui::TextUnformatted(ParamName(m_entryId).c_str());
    if (m_entryOpen) ImGui::SetKeyboardFocusHere();
    m_entryOpen = false;
    ImGui::SetNextItemWidth(S(110));
    if (ImGui::InputText("##v", m_entryText, sizeof m_entryText, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
    {
        double v = 0;
        if (ParamFromText(m_entryId, m_entryText, m_plugin.TypeFor(m_entryId), &v)) m_plugin.ChangeFromUi(m_entryId, v);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorUi::ValueText(uint32_t id, ImVec2 center, float width, bool enabled)
{
    const FilterType type = m_plugin.TypeFor(id);
    std::string text = ParamText(id, m_plugin.Value(id), type);
    const auto kind = Describe(id).kind;
    if (kind == ParamRef::Gain && type == FilterType::Notch) text = "\xE2\x80\x93"; // a notch has no gain
    ImGui::PushID(int(id));
    const float h = m_fontSmall->FontSize + S(2);
    ImGui::SetCursorScreenPos(ImVec2(center.x - width / 2, center.y - h / 2));
    if (ImGui::InvisibleButton("text", ImVec2(width, h))) OpenValueEntry(id);
    const bool hover = ImGui::IsItemHovered();
    if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    ImGui::PopID();
    Text(ImGui::GetWindowDrawList(), m_fontSmall, center, Rgb(kInk, enabled ? 1.0f : 0.45f), text.c_str(), 0.5f, 0.5f);
}

void EditorUi::Knob(uint32_t id, ImVec2 c, float radius, bool enabled)
{
    ImGui::PushID(int(id));
    ImGui::SetCursorScreenPos(ImVec2(c.x - radius, c.y - radius));
    ImGui::InvisibleButton("knob", ImVec2(radius * 2, radius * 2));
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    DragParam(id, 1.0f / S(180));
    ImGui::PopID();

    const double pos = ToNorm(id, m_plugin.Value(id));
    const auto kind = Describe(id).kind;
    const float a0 = float(kPi * 0.75), a1 = float(kPi * 2.25), at = a0 + (a1 - a0) * float(pos);
    const bool center = kind == ParamRef::Gain && !IsPass(m_plugin.TypeFor(id)); // from the middle: cut and boost
    const float from = center ? (a0 + a1) / 2 : a0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = enabled ? 1.0f : 0.4f;
    dl->PathArcTo(c, radius - S(1.5f), a0, a1, 40);
    dl->PathStroke(Rgb(kLine, 0.7f * alpha), 0, S(2.5f));
    if (std::fabs(at - from) > 0.01f)
    {
        dl->PathArcTo(c, radius - S(1.5f), std::min(from, at), std::max(from, at), 40);
        dl->PathStroke(Rgb(kAccent, alpha), 0, S(2.5f));
    }
    const float body = radius - S(5);
    dl->AddCircleFilled(ImVec2(c.x, c.y + S(1.5f)), body, Rgb(kInk, 0.18f * alpha), 32);
    dl->AddCircleFilled(c, body, hot ? Rgb(0x3A474B) : Rgb(kInk, enabled ? 1.0f : 0.5f), 32);
    const ImVec2 dir(std::cos(at), std::sin(at));
    dl->AddLine(ImVec2(c.x + dir.x * body * 0.35f, c.y + dir.y * body * 0.35f), ImVec2(c.x + dir.x * body * 0.88f, c.y + dir.y * body * 0.88f),
                Rgb(0xFFFFFF, enabled ? 1.0f : 0.7f), S(2));
}

void EditorUi::Fader(uint32_t id, Rect t, uint32_t linked, bool bipolarFill)
{
    ImGui::PushID(int(id));
    const float grab = S(9); // half the cap's height
    ImGui::SetCursorScreenPos(ImVec2(t.x, t.y - grab));
    ImGui::InvisibleButton("fader", ImVec2(t.w, t.h + grab * 2));
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    DragParam(id, 1.0f / t.h, linked);
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cx = t.x + t.w / 2, y = t.y + t.h * (1.0f - float(ToNorm(id, m_plugin.Value(id))));
    dl->AddRectFilled(ImVec2(cx - S(2), t.y), ImVec2(cx + S(2), t.y + t.h), Rgb(kInk, 0.75f), S(2));
    if (bipolarFill)
    {
        const float zero = t.y + t.h / 2;
        dl->AddRectFilled(ImVec2(cx - S(2), std::min(zero, y)), ImVec2(cx + S(2), std::max(zero, y)), Rgb(kAccent));
    }
    const ImVec2 a(cx - S(11), y - grab), b(cx + S(11), y + grab);
    dl->AddRectFilled(ImVec2(a.x, a.y + S(2)), ImVec2(b.x, b.y + S(2)), Rgb(kInk, 0.2f), S(3));
    dl->AddRectFilled(a, b, hot ? Rgb(0x3A474B) : Rgb(kInk), S(3));
    dl->AddLine(ImVec2(a.x + S(3), y), ImVec2(b.x - S(3), y), Rgb(0xFFFFFF), S(1.5f));
}

void EditorUi::Say(const std::string& message)
{
    m_message = message;
    m_messageUntil = ImGui::GetTime() + 5.0;
}

// =====================================================================================
// sections
// =====================================================================================

void EditorUi::DrawHeader(Rect r)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = S(26), y = r.y + (r.h - h) / 2;
    Text(dl, m_fontTitle, ImVec2(r.x, r.y + r.h / 2), Rgb(kInk), OPEQ_NAME, 0, 0.5f);

    // the snapshots
    float x = r.x + S(172);
    for (int s = 0; s < kSnapshots; ++s)
    {
        const char label[2] = {char('A' + s), 0};
        ImGui::PushID(s);
        if (TextButton("snapshot", label, {x, y, S(26), h}, s == m_snapshot) && s != m_snapshot) m_plugin.ChangeFromUi(kParamSnapshot, s);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Snapshot %s: a complete set of settings", label);
        ImGui::PopID();
        x += S(29);
    }
    x += S(5);
    if (TextButton("copy", "Copy", {x, y, S(52), h}, false)) ImGui::OpenPopup("copy menu");
    if (ImGui::BeginPopup("copy menu"))
    {
        char label[48];
        std::snprintf(label, sizeof label, "Copy snapshot %c to", 'A' + m_snapshot);
        ImGui::TextDisabled("%s", label);
        for (int s = 0; s < kSnapshots; ++s)
        {
            if (s == m_snapshot) continue;
            std::snprintf(label, sizeof label, "%c", 'A' + s);
            if (ImGui::Selectable(label))
            {
                m_plugin.CopySnapshot(m_snapshot, s);
                Say(std::string("Copied to snapshot ") + label);
            }
        }
        ImGui::Separator();
        std::snprintf(label, sizeof label, "Reset snapshot %c", 'A' + m_snapshot);
        if (ImGui::Selectable(label)) m_plugin.ResetSnapshot(m_snapshot);
        ImGui::EndPopup();
    }

    // from the right: bypass, view, preset, analyzer
    x = r.x + r.w - S(66);
    const bool bypass = m_plugin.Value(kParamBypass) > 0.5;
    if (TextButton("bypass", "Bypass", {x, y, S(66), h}, bypass)) m_plugin.ChangeFromUi(kParamBypass, bypass ? 0 : 1);
    x -= S(58);
    if (TextButton("view", "View", {x, y, S(52), h}, false)) ImGui::OpenPopup("view menu");
    DrawViewMenu();
    x -= S(64);
    if (TextButton("preset", "Preset", {x, y, S(58), h}, false)) ImGui::OpenPopup("preset menu");
    DrawPresetMenu();

    x -= S(3 * 46 + 12);
    const char* const modes[] = {"Pre", "Post", "Off"};
    const char* const tips[] = {"Spectrum before the equalizer", "Spectrum after the equalizer", "No spectrum"};
    Text(dl, m_fontSmall, ImVec2(x - S(8), r.y + r.h / 2), Rgb(kInkSoft), "Analyzer", 1, 0.5f);
    for (int m = 0; m < 3; ++m)
    {
        ImGui::PushID(m);
        if (TextButton("analyzer", modes[m], {x, y, S(43), h}, m_plugin.AnalyzerMode() == m)) m_plugin.SetAnalyzerMode(m);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tips[m]);
        ImGui::PopID();
        x += S(46);
    }
}

void EditorUi::DrawPresetMenu()
{
    if (!ImGui::BeginPopup("preset menu")) return;
    if (ImGui::Selectable("Open preset\xE2\x80\xA6")) m_pick = Pick::Open;
    if (ImGui::Selectable("Save preset\xE2\x80\xA6")) m_pick = Pick::Save;
    ImGui::Separator();
    ImGui::TextDisabled("Presets hold all eight snapshots.\nFiles of the original plug-in\n(.fxp, .fxb) open too.");
    ImGui::EndPopup();
}

void EditorUi::DrawViewMenu()
{
    if (!ImGui::BeginPopup("view menu")) return;
    ImGui::TextDisabled("Interface size");
    for (int percent : {75, 100, 125, 150, 200})
    {
        char label[16];
        std::snprintf(label, sizeof label, "%d%%", percent);
        if (ImGui::Selectable(label, std::fabs(m_plugin.UiZoom() * 100 - percent) < 0.5)) m_plugin.SetUiZoom(percent / 100.0);
    }
    ImGui::Separator();
    ImGui::TextDisabled("%s %s\n(c) 2006-%s %s\nOpen source, MIT license", OPEQ_NAME, OPEQ_VERSION, OPEQ_YEAR, OPEQ_VENDOR);
    if (ImGui::Selectable("Web page")) platform::OpenUrl(OPEQ_URL);
    ImGui::EndPopup();
}

void EditorUi::DrawDepth(Rect r)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const uint32_t id = SnapshotParam(m_snapshot, kFieldDepth);
    const float cx = r.x + r.w / 2 + S(10);
    Text(dl, m_fontStrong, ImVec2(r.x + r.w / 2, r.y + S(2)), Rgb(kInk), "Depth", 0.5f, 0);
    const Rect track{cx - S(14), r.y + S(36), S(28), r.h - S(72)};
    for (int percent = -200; percent <= 200; percent += 100)
    {
        const float y = track.y + track.h * (200.0f - float(percent)) / 400.0f;
        char label[8];
        std::snprintf(label, sizeof label, "%d", percent);
        dl->AddLine(ImVec2(cx - S(15), y), ImVec2(cx - S(10), y), Rgb(kInkSoft), S(1));
        Text(dl, m_fontSmall, ImVec2(cx - S(18), y), Rgb(kInkSoft), label, 1, 0.5f);
    }
    Fader(id, track, 0, true);
    ValueText(id, ImVec2(r.x + r.w / 2, r.y + r.h - S(9)), r.w, true);
}

void EditorUi::UpdateSpectrum()
{
    const int mode = m_plugin.AnalyzerMode();
    const double sr = m_plugin.SampleRate();
    const size_t n = sr > 150000 ? 32768 : sr > 70000 ? 16384 : 8192;
    if (mode != m_spectrumMode || m_spectrum.size() != n / 2)
    {
        m_spectrumMode = mode;
        m_spectrum.assign(n / 2, -200.0f);
    }
    if (mode == 2) return;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
    const uint32_t written = m_plugin.Spectrum().Written();
    const bool fresh = written != m_spectrumAt;
    m_spectrumAt = written;
    if (fresh)
    {
        // both channels in one transform: left as the real part, right as the imaginary
        m_fft.resize(n);
        m_fftIn.resize(n);
        for (int ch = 0; ch < 2; ++ch)
        {
            m_plugin.Spectrum().Read(ch, m_fftIn.data(), uint32_t(n));
            for (size_t i = 0; i < n; ++i)
            {
                const float v = std::isfinite(m_fftIn[i]) ? m_fftIn[i] * (0.5f - 0.5f * std::cos(float(2 * kPi) * float(i) / float(n))) : 0.0f;
                if (ch == 0) m_fft[i] = {v, 0};
                else m_fft[i].imag(v);
            }
        }
        Fft(m_fft);
    }
    const float fall = 36.0f * dt, scale = 4.0f / float(n); // a full-scale sine is 0 dB (Hann window)
    for (size_t k = 1; k < n / 2; ++k)
    {
        float db = -200;
        if (fresh)
        {
            const std::complex<float> a = m_fft[k], b = std::conj(m_fft[n - k]);
            const float power = (std::norm((a + b) * 0.5f) + std::norm((a - b) * 0.5f)) * 0.5f;
            db = 10.0f * std::log10(power * scale * scale + 1e-20f);
        }
        m_spectrum[k] = std::max(db, m_spectrum[k] - fall);
    }
}

void EditorUi::BandMenu(int band)
{
    const uint32_t type = BandParam(m_snapshot, band, kBandType), on = BandParam(m_snapshot, band, kBandOn);
    ImGui::TextDisabled("Band %d", band + 1);
    for (FilterType t : kTypes)
    {
        ImGui::PushID(int(t));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        if (ImGui::Selectable("##type", int(m_plugin.Value(type)) == int(t), 0, ImVec2(S(120), h))) m_plugin.ChangeFromUi(type, int(t));
        FilterIcon(ImGui::GetWindowDrawList(), t, {p.x + S(3), p.y + S(3), S(20), h - S(6)}, Rgb(kInk), S(1.6f));
        Text(ImGui::GetWindowDrawList(), m_fontText, ImVec2(p.x + S(32), p.y), Rgb(kInk), TypeName(t));
        ImGui::PopID();
    }
    ImGui::Separator();
    const bool isOn = m_plugin.Value(on) > 0.5;
    if (ImGui::Selectable(isOn ? "Switch off" : "Switch on")) m_plugin.ChangeFromUi(on, isOn ? 0 : 1);
    if (ImGui::Selectable("Reset band"))
        for (int f = 0; f < kParamsPerBand; ++f)
            if (const uint32_t id = BandParam(m_snapshot, band, f); m_plugin.Value(id) != DefaultOf(id)) m_plugin.ChangeFromUi(id, DefaultOf(id));
}

void EditorUi::DrawGraph(Rect r)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a(r.x, r.y), b(r.x + r.w, r.y + r.h);
    dl->AddRectFilled(a, b, Rgb(kDisplay), S(4));
    ImGui::PushClipRect(a, b, true);

    const float left = r.x + S(10), width = r.w - S(20), plotH = r.h - S(20); // room for the frequencies below
    auto xOf = [&](double pos) { return left + width * float(pos); };
    auto yOf = [&](double db) { return r.y + plotH * float(0.5 - db / (2 * kViewDb)); };

    for (int decade = 10; decade <= 10000; decade *= 10)
        for (int k = 1; k < 10; ++k)
        {
            const int hz = decade * k;
            if (hz < 20 || hz > 20000) continue;
            const bool label = k == 1 || k == 2 || k == 5;
            const float x = xOf(FreqNorm(hz));
            dl->AddLine(ImVec2(x, r.y), ImVec2(x, r.y + plotH), Rgb(kDisplayText, label ? 0.16f : 0.07f), S(1));
            char t[8];
            std::snprintf(t, sizeof t, hz >= 1000 ? "%dk" : "%d", hz >= 1000 ? hz / 1000 : hz);
            if (label && hz > 20 && hz < 20000) Text(dl, m_fontSmall, ImVec2(x, r.y + plotH + S(2)), Rgb(kDisplayText, 0.75f), t, 0.5f, 0);
        }
    for (int db = -18; db <= 18; db += 6)
        dl->AddLine(ImVec2(r.x, yOf(db)), ImVec2(b.x, yOf(db)), Rgb(kDisplayText, db == 0 ? 0.4f : 0.13f), S(1));

    const double sr = m_plugin.SampleRate();

    // the spectrum: the loudest bin under every pixel; between the bins at the low end a line
    UpdateSpectrum();
    if (m_plugin.AnalyzerMode() != 2 && !m_spectrum.empty())
    {
        const double binsPerHz = double(m_spectrum.size()) * 2.0 / sr;
        const int columns = std::max(2, int(width / S(1.5f)));
        std::vector<ImVec2> line;
        line.reserve(size_t(columns));
        for (int i = 0; i < columns; ++i)
        {
            const double p0 = double(i) / columns, p1 = double(i + 1) / columns;
            const double k0 = FreqHz(p0) * binsPerHz, k1 = FreqHz(p1) * binsPerHz;
            if (k1 >= double(m_spectrum.size() - 1)) break;
            float db = -200;
            const size_t first = size_t(std::ceil(k0)), last = size_t(std::floor(k1));
            if (first <= last)
                for (size_t k = first; k <= last; ++k) db = std::max(db, m_spectrum[k]);
            else
            {
                const size_t k = size_t(k0);
                const float t = float(k0 - double(k));
                db = m_spectrum[k] * (1 - t) + m_spectrum[k + 1] * t;
            }
            const float y = r.y + plotH * std::clamp(db / kSpectrumFloor, 0.0f, 1.0f);
            line.push_back(ImVec2(xOf(p0), y));
        }
        // neighbours share an edge: smoothed edges would show as seams
        const ImDrawListFlags flags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (size_t i = 1; i < line.size(); ++i)
        {
            const float bottom = r.y + plotH;
            if (line[i - 1].y >= bottom && line[i].y >= bottom) continue;
            dl->AddQuadFilled(line[i - 1], line[i], ImVec2(line[i].x, bottom), ImVec2(line[i - 1].x, bottom), Rgb(kSpectrum, 0.28f));
        }
        dl->Flags = flags;
        if (line.size() > 1) dl->AddPolyline(line.data(), int(line.size()), Rgb(kSpectrum, 0.9f), 0, S(1.2f));
    }

    for (int db = -18; db <= 18; db += 6) // over the spectrum
    {
        char t[8];
        std::snprintf(t, sizeof t, db > 0 ? "+%d" : "%d", db);
        if (db) Text(dl, m_fontSmall, ImVec2(b.x - S(6), yOf(db)), Rgb(kDisplayText, 0.6f), t, 1, 0.5f);
    }

    // the response: every band's filter once, then the sum along the pixels
    Biquad designs[kBands];
    int stages[kBands] = {};
    for (int i = 0; i < kBands; ++i)
    {
        const BandSettings& s = m_now.bands[size_t(i)];
        if (!s.on) continue;
        designs[i] = Design(s, m_now.depth, sr);
        stages[i] = Stages(s);
    }
    auto bandDb = [&](int i, double hz) { return stages[i] ? 20.0 * stages[i] * std::log10(std::max(Magnitude(designs[i], hz, sr), 1e-9)) : 0.0; };
    const int shown = m_hoverBand >= 0 ? m_hoverBand : m_band;
    std::vector<double> at; // positions 0..1: the pixels, and the nodes for the tips of narrow bands
    const int steps = std::max(2, int(width));
    for (int i = 0; i <= steps; ++i) at.push_back(double(i) / steps);
    for (const auto& s : m_now.bands)
        if (s.on) at.push_back(s.freq);
    std::sort(at.begin(), at.end());
    std::vector<ImVec2> total, single;
    for (double p : at)
    {
        const double hz = FreqHz(p);
        if (hz >= sr * 0.5) break;
        double sum = 0;
        for (int i = 0; i < kBands; ++i)
        {
            const double db = bandDb(i, hz);
            sum += db;
            if (i == shown) single.push_back(ImVec2(xOf(p), std::clamp(yOf(db), r.y - S(4), b.y + S(4))));
        }
        total.push_back(ImVec2(xOf(p), std::clamp(yOf(sum), r.y - S(4), b.y + S(4))));
    }
    const bool bypass = m_plugin.Value(kParamBypass) > 0.5;
    const float dim = bypass ? 0.35f : 1.0f;
    const ImDrawListFlags drawFlags = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    if (stages[shown])
        for (size_t i = 1; i < single.size(); ++i)
        {
            const float zero = yOf(0);
            if (std::fabs(single[i].y - zero) + std::fabs(single[i - 1].y - zero) < 0.5f) continue;
            dl->AddQuadFilled(single[i - 1], single[i], ImVec2(single[i].x, zero), ImVec2(single[i - 1].x, zero), Rgb(kAccent, 0.22f * dim));
        }
    dl->Flags = drawFlags;
    dl->AddPolyline(total.data(), int(total.size()), Rgb(kCurve, dim), 0, S(2));

    // the nodes
    ImGuiIO& io = ImGui::GetIO();
    auto nodeDb = [&](const BandSettings& s) {
        if (s.type == FilterType::Notch) return 0.0;
        return IsPass(s.type) ? s.gain : s.gain * m_now.depth / 100.0;
    };
    ImGui::SetCursorScreenPos(a);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("graph", ImVec2(r.w, r.h)); // clicks between the nodes stay in the graph
    const int front = m_band; // the selected one last, on top; grabbing a node changes m_band in the loop
    for (int n = 0; n < kBands; ++n)
    {
        const int i = (n + front + 1) % kBands;
        const BandSettings& s = m_now.bands[size_t(i)];
        const float radius = S(10);
        const ImVec2 c(xOf(s.freq), std::clamp(yOf(nodeDb(s)), r.y + radius, r.y + plotH - radius));
        const uint32_t freq = BandParam(m_snapshot, i, kBandFreq), gain = BandParam(m_snapshot, i, kBandGain), q = BandParam(m_snapshot, i, kBandQ);
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(c.x - radius, c.y - radius));
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("node", ImVec2(radius * 2, radius * 2));
        const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemActivated())
        {
            m_band = i;
            m_nodeDrag = i;
            m_nodeFreq = s.freq;
            m_nodeGain = s.gain;
            m_plugin.BeginGesture(freq);
            m_plugin.BeginGesture(gain);
        }
        if (active && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0))
        {
            const double fine = io.KeyShift ? 0.1 : 1.0;
            double perPixel = 2.0 * kViewDb / plotH;
            if (!IsPass(s.type)) // the node shows the gain after the depth
            {
                const double d = m_now.depth / 100.0;
                perPixel /= std::fabs(d) < 0.25 ? (d < 0 ? -0.25 : 0.25) : d;
            }
            m_nodeFreq = std::clamp(m_nodeFreq + io.MouseDelta.x / width * fine, 0.0, 1.0);
            m_nodeGain = std::clamp(m_nodeGain - io.MouseDelta.y * perPixel * fine, -18.0, 18.0);
            m_plugin.SetFromUi(freq, m_nodeFreq);
            if (s.type != FilterType::Notch) m_plugin.SetFromUi(gain, m_nodeGain);
        }
        if (ImGui::IsItemDeactivated())
        {
            m_nodeDrag = -1;
            m_plugin.EndGesture(freq);
            m_plugin.EndGesture(gain);
        }
        if (hovered || active)
        {
            m_nextHover = i;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        if (hovered && ImGui::IsMouseDoubleClicked(0))
        {
            m_nodeGain = 0;
            m_plugin.SetFromUi(gain, 0);
        }
        if (hovered && io.MouseWheel != 0)
        {
            m_band = i;
            m_plugin.ChangeFromUi(q, m_plugin.Value(q) + (IsPass(s.type) ? (io.MouseWheel > 0 ? 0.25 : -0.25) : io.MouseWheel * (io.KeyShift ? 0.004 : 0.03)));
        }
        if (ImGui::IsItemClicked(1))
        {
            m_band = i;
            ImGui::OpenPopup("band menu");
        }
        if (ImGui::BeginPopup("band menu"))
        {
            BandMenu(i);
            ImGui::EndPopup();
        }
        ImGui::PopID();

        const bool lit = i == shown;
        const char label[2] = {char('1' + i), 0};
        if (s.on)
        {
            dl->AddCircleFilled(c, radius, lit ? Rgb(kAccent) : Rgb(kCurve), 24);
            dl->AddCircle(c, radius, Rgb(kDisplay), 24, S(1.5f));
            Text(dl, m_fontStrong, c, Rgb(kDisplay), label, 0.5f, 0.5f);
        }
        else
        {
            dl->AddCircleFilled(c, radius, Rgb(kDisplay, 0.85f), 24);
            dl->AddCircle(c, radius, lit ? Rgb(kAccent) : Rgb(kDisplayText, 0.6f), 24, S(1.5f));
            Text(dl, m_fontStrong, c, Rgb(kDisplayText, 0.8f), label, 0.5f, 0.5f);
        }
    }

    // a line of text: what is under the hand, or a message
    if (ImGui::GetTime() < m_messageUntil) Text(dl, m_fontText, ImVec2(r.x + S(12), r.y + S(8)), Rgb(kCurve), m_message.c_str());
    else
    {
        const BandSettings& s = m_now.bands[size_t(shown)];
        std::string t = "Band " + std::to_string(shown + 1) + "   " + TypeName(s.type) + "   " + FreqText(FreqHz(s.freq));
        if (s.type != FilterType::Notch) t += "   " + ParamText(BandParam(m_snapshot, shown, kBandGain), s.gain, s.type);
        t += IsPass(s.type) ? "   " : "   Q ";
        t += ParamText(BandParam(m_snapshot, shown, kBandQ), s.q, s.type);
        if (!s.on) t += "   off";
        Text(dl, m_fontText, ImVec2(r.x + S(12), r.y + S(8)), Rgb(kDisplayText), t.c_str());
    }
    if (bypass) Text(dl, m_fontStrong, ImVec2(r.x + r.w / 2, r.y + S(8)), Rgb(kAccent), "Bypassed", 0.5f, 0);
    ImGui::PopClipRect();
}

void EditorUi::DrawBand(int band, Rect r)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const BandSettings& s = m_now.bands[size_t(band)];
    const bool lit = band == (m_hoverBand >= 0 ? m_hoverBand : m_band);
    ImGui::PushID(100 + band);
    const ImVec2 a(r.x, r.y), b(r.x + r.w, r.y + r.h);
    const bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(a, b);
    if (inside && ImGui::IsMouseClicked(0)) m_band = band;
    if (inside && !ImGui::IsMouseDown(0)) m_nextHover = band;
    dl->AddRectFilled(a, b, Rgb(kPanelLight, lit ? 1.0f : 0.55f), S(4));
    if (lit) dl->AddRectFilled(a, ImVec2(b.x, a.y + S(3)), Rgb(kAccent), S(4), ImDrawFlags_RoundCornersTop);

    // the number is the switch
    const float pad = S(6), h = S(22), top = r.y + S(8);
    const uint32_t on = BandParam(m_snapshot, band, kBandOn);
    const char label[2] = {char('1' + band), 0};
    if (TextButton("on", label, {r.x + pad, top, S(22), h}, s.on)) m_plugin.ChangeFromUi(on, s.on ? 0 : 1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip(s.on ? "Switch band %d off" : "Switch band %d on", band + 1);

    // the type
    const Rect type{r.x + pad + S(26), top, r.w - pad * 2 - S(26), h};
    ImGui::SetCursorScreenPos(ImVec2(type.x, type.y));
    if (ImGui::InvisibleButton("type", ImVec2(type.w, type.h))) ImGui::OpenPopup("type menu");
    const bool typeHover = ImGui::IsItemHovered();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", TypeName(s.type));
    dl->AddRectFilled(ImVec2(type.x, type.y), ImVec2(type.x + type.w, type.y + type.h), Rgb(kDisplay, s.on ? 1.0f : 0.55f), S(3));
    FilterIcon(dl, s.type, {type.x + type.w / 2 - S(13), type.y + S(5), S(26), type.h - S(10)}, typeHover ? Rgb(0xFFFFFF) : Rgb(kCurve), S(1.8f));
    if (ImGui::BeginPopup("type menu"))
    {
        BandMenu(band);
        ImGui::EndPopup();
    }

    // the knobs
    const float cx = r.x + r.w / 2, first = top + h + S(4), row = (r.h - (first - r.y)) / 3;
    const int fields[] = {kBandFreq, kBandGain, kBandQ};
    for (int k = 0; k < 3; ++k)
    {
        const uint32_t id = BandParam(m_snapshot, band, fields[k]);
        const float y = first + row * float(k);
        const bool enabled = s.on && !(k == 1 && s.type == FilterType::Notch);
        Knob(id, ImVec2(cx, y + S(20)), S(18), enabled);
        ValueText(id, ImVec2(cx, y + S(44)), r.w - S(4), enabled);
    }
    ImGui::PopID();
}

void EditorUi::DrawOutput(Rect r)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cx = r.x + r.w / 2;
    Text(dl, m_fontStrong, ImVec2(cx, r.y + S(2)), Rgb(kInk), "Output", 0.5f, 0);
    const uint32_t ids[2] = {SnapshotParam(m_snapshot, kFieldVolumeL), SnapshotParam(m_snapshot, kFieldVolumeR)};
    const bool mono = m_plugin.Channels() == 1;
    const bool link = m_plugin.LinkVolumes();
    const float top = r.y + S(36), height = r.h - S(36) - S(70);
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);

    // the meters: -48 .. +6 dB, with the faders' scale of their own beside them
    const float barW = S(9), gap = S(4);
    auto level = [&](float db) { return std::clamp((db + 48.0f) / 54.0f, 0.0f, 1.0f); };
    for (int ch = 0; ch < 2; ++ch)
    {
        const float x = ch == 0 ? cx - gap / 2 - barW : cx + gap / 2;
        PeakMeter& meter = m_plugin.Meter(ch);
        m_meter[ch] = std::max(meter.Take(), m_meter[ch] * std::pow(10.0f, -26.0f * dt / 20.0f));
        const float db = 20.0f * std::log10(std::max(m_meter[ch], 1e-6f));
        dl->AddRectFilled(ImVec2(x, top), ImVec2(x + barW, top + height), Rgb(kDisplay), S(2));
        const float full = level(db), zero = level(0);
        const float yLevel = top + height * (1 - full), yZero = top + height * (1 - zero);
        if (full > 0) dl->AddRectFilled(ImVec2(x + S(1), std::max(yLevel, yZero)), ImVec2(x + barW - S(1), top + height - S(1)), Rgb(0x6CC3CB));
        if (full > zero) dl->AddRectFilled(ImVec2(x + S(1), yLevel), ImVec2(x + barW - S(1), yZero), Rgb(kClip));
        ImGui::PushID(ch);
        ImGui::SetCursorScreenPos(ImVec2(x, top - S(13)));
        if (ImGui::InvisibleButton("clip", ImVec2(barW, S(9))))
        {
            m_plugin.Meter(0).ClearClip();
            m_plugin.Meter(1).ClearClip();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Lights up at 0 dBFS. Click to clear.");
        ImGui::PopID();
        dl->AddRectFilled(ImVec2(x, top - S(12)), ImVec2(x + barW, top - S(5)), meter.Clipped() ? Rgb(kClip) : Rgb(kLine), S(1.5f));
    }

    for (int ch = 0; ch < 2; ++ch)
    {
        const float x = ch == 0 ? r.x + S(26) : r.x + r.w - S(26);
        const Rect track{x - S(13), top + S(9), S(26), height - S(18)};
        const float dir = ch == 0 ? 1.0f : -1.0f;
        for (int db = -18; db <= 18; db += 6)
        {
            const float y = track.y + track.h * (18.0f - float(db)) / 36.0f;
            dl->AddLine(ImVec2(x + dir * S(13), y), ImVec2(x + dir * S(db % 18 ? 16.0f : 19.0f), y), Rgb(kInkSoft), S(1));
        }
        ImGui::BeginDisabled(mono && ch == 1);
        Fader(ids[ch], track, link && !mono ? ids[1 - ch] : 0, false);
        ImGui::EndDisabled();
        ValueText(ids[ch], ImVec2(x + dir * S(4), top + height + S(12)), S(60), !(mono && ch == 1));
        Text(dl, m_fontSmall, ImVec2(x, top - S(8)), Rgb(kInkSoft), mono ? (ch == 0 ? "Mono" : "") : (ch == 0 ? "L" : "R"), 0.5f, 0.5f);
    }
    if (TextButton("link", "Link", {cx - S(26), top + height + S(32), S(52), S(24)}, link)) m_plugin.SetLinkVolumes(!link);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Move both faders together");
}

void EditorUi::Frame()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("editor", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavInputs);
    ImGui::PopStyleVar();
    m_snapshot = m_plugin.CurrentSnapshot();
    m_now = m_plugin.ReadSnapshot(m_snapshot);
    m_hoverBand = m_nodeDrag >= 0 ? m_nodeDrag : m_nextHover;
    m_nextHover = -1;

    const float margin = S(12), header = S(48), depthW = S(66), outputW = S(142), gap = S(10);
    const float bandsH = S(194);
    const float midX = margin + depthW + gap, midW = size.x - midX - outputW - gap - margin;
    const float graphH = size.y - header - bandsH - gap - margin;
    DrawHeader({margin, 0, size.x - margin * 2, header});
    DrawDepth({margin, header, depthW, graphH});
    DrawGraph({midX, header, midW, graphH});

    const float bandsY = header + graphH + gap, bandGap = S(5), bandW = (midW - bandGap * (kBands - 1)) / kBands;
    const char* const rows[] = {"Freq", "Gain", "Q"};
    const float first = bandsY + S(34), row = (bandsH - S(34)) / 3;
    for (int k = 0; k < 3; ++k)
        Text(ImGui::GetWindowDrawList(), m_fontStrong, ImVec2(midX - S(12), first + row * float(k) + S(20)), Rgb(kInk), rows[k], 1, 0.5f);
    for (int i = 0; i < kBands; ++i) DrawBand(i, {midX + (bandW + bandGap) * float(i), bandsY, bandW, bandsH});
    DrawOutput({size.x - margin - outputW, header, outputW, size.y - header - margin});
    DrawValueEntry();
    ImGui::End();
}

void EditorUi::RunDeferredActions()
{
    const Pick pick = std::exchange(m_pick, Pick::None);
    if (pick == Pick::None) return;
    std::string message;
    if (pick == Pick::Open)
    {
        const std::string path = platform::PickFile(m_native, "Open a preset", "Presets (*.fxp, *.fxb)", {"*.fxp", "*.fxb"});
        if (path.empty()) return;
        m_plugin.LoadPreset(path, message);
    }
    else
    {
        const std::string path = platform::PickSaveFile(m_native, "Save the preset", "Presets (*.fxp)", "fxp", "OParametricEQ8 preset");
        if (path.empty()) return;
        m_plugin.SavePreset(path, message);
    }
    Say(message);
}

void EditorUi::OnFilesDropped(const std::vector<std::string>& paths, float, float)
{
    if (paths.empty()) return;
    std::string message;
    m_plugin.LoadPreset(paths.front(), message);
    Say(message);
}

} // namespace opeq
