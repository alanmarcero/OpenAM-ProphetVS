#pragma once

#include "PluginProcessor.h"
#include "ProphetVsLook.h"
#include "ProphetVsParams.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <array>
#include <vector>

namespace pvsui {

// Collapsible Prophet VS-styled Full Parameter Editor Deck (y = 1068..1624 in 1440-wide canvas).
// Exposes all 143 OS r1.2 synthesis & modulation parameters ($C000..$C073) beneath the 61-key keybed.
class ProphetVsEditorDeck {
public:
    static constexpr float kDeckTopY    = 1068.0f;
    static constexpr float kDeckBottomY = 1624.0f;
    static constexpr float kDeckHeight  = kDeckBottomY - kDeckTopY;

    struct ControlSlot {
        pvsparams::ParamId id = pvsparams::ParamId::OscAWave;
        juce::Rectangle<float> bounds;
        bool compact = false;
        bool modMatrixCell = false;
        const char* cellText = nullptr;
    };

    struct CardBox {
        const char* title = "";
        juce::Rectangle<float> bounds;
    };

    ProphetVsEditorDeck();

    const std::vector<ControlSlot>& controlSlots() const noexcept { return slots_; }
    const std::vector<CardBox>& cardBoxes() const noexcept { return cards_; }
    juce::Rectangle<float> mixDiamondRect() const noexcept { return mixDiamondRect_; }
    juce::Rectangle<float> oscWaveRect(int oscIdx) const noexcept {
        return oscWaveRects_[static_cast<size_t>(std::clamp(oscIdx, 0, 3))];
    }

    int hitTestParam(juce::Point<float> lp) const noexcept;
    int hitTestMixPoint(juce::Point<float> lp, const OpenAmProphetVsProcessor::UiSnapshot& snap) const noexcept;
    juce::Point<float> mixPointToScreen(float nx, float ny) const noexcept;
    juce::Point<float> screenToMixPoint(juce::Point<float> lp) const noexcept;
    juce::Rectangle<float> getControlRect(pvsparams::ParamId id) const noexcept;

    void paint(juce::Graphics& g,
               const OpenAmProphetVsProcessor::UiSnapshot& snap,
               const juce::Image& steelTile,
               int hoverSlotIdx,
               int dragSlotIdx,
               int dragMixPt) const;

private:
    void buildLayout();
    void addSlot(pvsparams::ParamId id, juce::Rectangle<float> r,
                 bool compact = false, bool modCell = false, const char* cellText = nullptr);

    void drawCardFrame(juce::Graphics& g, const CardBox& card) const;
    void drawOscWaveScope(juce::Graphics& g, juce::Rectangle<float> r,
                          int oscIdx, int waveNum, const std::array<float, 128>& wave) const;
    void drawMixDiamond(juce::Graphics& g, const OpenAmProphetVsProcessor::UiSnapshot& snap, int dragMixPt) const;
    void drawEnvCurve(juce::Graphics& g, juce::Rectangle<float> r,
                      const std::array<int, 5>& levels, const std::array<int, 5>& rates,
                      int loopMode, bool isAmp) const;
    void drawKnobSlot(juce::Graphics& g, const ControlSlot& slot,
                      const pvsparams::ParamSpec& s, int rawVal,
                      bool hovered, bool dragging) const;
    void drawMenuSlot(juce::Graphics& g, const ControlSlot& slot,
                      const pvsparams::ParamSpec& s, int rawVal, bool hovered) const;
    void drawToggleSlot(juce::Graphics& g, const ControlSlot& slot,
                        const pvsparams::ParamSpec& s, int rawVal, bool hovered) const;
    void drawModMatrixCell(juce::Graphics& g, const ControlSlot& slot,
                           int rawVal, bool hovered) const;
    void drawModMatrixChrome(juce::Graphics& g, juce::Rectangle<float> matrixArea) const;

    std::vector<CardBox> cards_;
    std::vector<ControlSlot> slots_;
    std::array<juce::Rectangle<float>, 4> oscWaveRects_{};
    juce::Rectangle<float> mixDiamondRect_;
    juce::Rectangle<float> filEnvPlotRect_;
    juce::Rectangle<float> ampEnvPlotRect_;
    juce::Rectangle<float> modMatrixGridRect_;
};

} // namespace pvsui
