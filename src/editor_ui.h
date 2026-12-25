#pragma once
// EditorUi: the Dear ImGui content of the plug-in window. Depth on the left, the response curve with
// a node per band and the spectrum in the middle, the eight bands under it, the output on the right.
// The platform EditorWindow owns the ImGui context and makes it current before calling in.

#include "eq_dsp.h"
#include "params.h"

#include <imgui.h>

#include <complex>
#include <string>
#include <vector>

namespace opeq
{

class EqPlugin;

class EditorUi
{
public:
    EditorUi(EqPlugin& plugin, void* nativeWindow);

    /// (Re)builds fonts and style for a DPI scale. Call with the context current, before a frame.
    /// rasterizerDensity: pixels per layout unit where the layout is in points (macOS Retina: 2).
    void SetupFontsAndStyle(float scale, float rasterizerDensity = 1.0f);
    /// One ImGui frame (between NewFrame and Render).
    void Frame();
    /// Actions that run a native modal loop (file dialog). Call after the frame was rendered.
    void RunDeferredActions();
    /// Files dropped onto the window (UTF-8), at a point in window pixels.
    void OnFilesDropped(const std::vector<std::string>& utf8Paths, float x, float y);

private:
    struct Rect
    {
        float x, y, w, h;
    };

    // sections
    void DrawHeader(Rect r);
    void DrawDepth(Rect r);
    void DrawGraph(Rect r);
    void DrawBand(int band, Rect r);
    void DrawOutput(Rect r);
    void DrawPresetMenu();
    void DrawViewMenu();
    void BandMenu(int band);

    // widgets; ids are made from the parameter
    void Knob(uint32_t id, ImVec2 center, float radius, bool enabled);
    void Fader(uint32_t id, Rect track, uint32_t linked, bool bipolarFill);
    void ValueText(uint32_t id, ImVec2 center, float width, bool enabled);
    bool TextButton(const char* id, const char* label, Rect r, bool lit, bool enabled = true);
    void FilterIcon(ImDrawList* dl, FilterType t, Rect r, ImU32 color, float thickness) const;
    void Text(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 color, const char* text, float alignX = 0, float alignY = 0) const;

    /// Drag, wheel, double click (back to the start value) and right click (type a value) on the last
    /// item. perPixel: the change of the 0..1 position for a pixel up.
    void DragParam(uint32_t id, float perPixel, uint32_t linked = 0);
    void SetLinked(uint32_t id, double value, uint32_t linked);
    void OpenValueEntry(uint32_t id);
    void DrawValueEntry();

    void UpdateSpectrum();
    void Say(const std::string& message);

    float S(float v) const { return v * m_scale; }

    EqPlugin& m_plugin;
    void* m_native = nullptr;
    float m_scale = 1;
    ImFont* m_fontText = nullptr;
    ImFont* m_fontSmall = nullptr;
    ImFont* m_fontTitle = nullptr;
    ImFont* m_fontStrong = nullptr;

    Snapshot m_now; ///< the shown snapshot's settings, read once per frame
    int m_snapshot = 0;
    int m_band = 2;       ///< the band last touched
    int m_hoverBand = -1; ///< under the mouse, in the graph or in the strips
    int m_nextHover = -1;

    // dragging
    double m_dragPosition = 0; ///< 0..1, not rounded to the parameter's steps
    int m_nodeDrag = -1;
    double m_nodeFreq = 0, m_nodeGain = 0;

    // typing a value
    uint32_t m_entryId = 0;
    bool m_entryOpen = false;
    char m_entryText[32] = {};

    // spectrum
    std::vector<float> m_fftIn;
    std::vector<std::complex<float>> m_fft;
    std::vector<float> m_spectrum; ///< dB per bin, falling slowly
    uint32_t m_spectrumAt = 0;
    int m_spectrumMode = -1;

    float m_meter[2] = {0, 0};

    enum class Pick { None, Open, Save } m_pick = Pick::None;
    std::string m_message;
    double m_messageUntil = 0;
};

} // namespace opeq
