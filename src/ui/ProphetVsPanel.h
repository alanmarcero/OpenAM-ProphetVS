#pragma once

#include "PluginProcessor.h"
#include "ProphetVsEditorDeck.h"
#include "ProphetVsLook.h"
#include "ProphetVsProgrammer.h"
#include "suite/AnalogUnisonStrip.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace pvsui {

// Picture-esque 1986 Prophet VS 61-key hardware clone,
// authentic U-notched Pitch/Mod wheels, 3-tier optical bloom, slim studio utility bar,
// and collapsible 143-parameter Prophet VS Editor Deck.
class ProphetVsPanel : public juce::Component, public juce::TooltipClient, private juce::Timer {
public:
    static constexpr int kLogicalW   = 1440;
    static constexpr int kUtilityH   = 34;
    static constexpr int kCompactH   = 1068;
    static constexpr int kExpandedH  = 1624;
    static constexpr int kLogicalH   = kExpandedH;
    static constexpr int kSwitchCount = 51;

    enum class CapStyle : uint8_t {
        Black,
        Teal,
        Vermilion
    };

    struct SwitchSpec {
        pvs::ButtonId id = pvs::ButtonId::Enter;
        CapStyle cap = CapStyle::Black;
        bool hasLed = false;
        const char* label = "";
        const char* bracket = "";
        juce::Rectangle<float> rect;
    };

    struct Callbacks {
        std::function<void(bool)> onEditorExpandedChanged;
        std::function<void()> onOpenPatchBrowser;
        std::function<void()> onOpenSettings;
        std::function<void()> onToggleVectorOverlay;
        std::function<void()> onPatchOrBankChanged;
    };

    explicit ProphetVsPanel(OpenAmProphetVsProcessor& proc);
    ~ProphetVsPanel() override;

    void setCallbacks(Callbacks cb) { callbacks_ = std::move(cb); }

    void refreshSnapshot();
    void setSnapshotOverride(const OpenAmProphetVsProcessor::UiSnapshot& snap);
    void setDeterministicRenderMode(bool deterministic) noexcept;
    void setQwertyEnabled(bool enabled) noexcept { qwertyEnabled_ = enabled; }
    void setOverlayBlockingQwerty(bool blocked);
    void setScrollWheelEnabled(bool enabled) noexcept {
        scrollWheelEnabled_ = enabled;
        unisonStrip_.setScrollWheelEnabled(enabled);
    }

    bool isEditorExpanded() const noexcept { return editorExpanded_; }
    void setEditorExpanded(bool expanded);
    int currentLogicalH() const noexcept { return editorExpanded_ ? kExpandedH : kCompactH; }

    // Releases pitch wheel, onscreen/QWERTY notes, active button holds, and automation gestures.
    void releaseAllPerformanceInputs();

    // Testable 25-key 1:1 QWERTY scanner (C3..C5, MIDI 48..72; comma intentionally omitted).
    void syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn, juce::ModifierKeys mods);

    // Geometry & test inspection hooks.
    const ProphetVsProgrammer& programmer() const noexcept { return programmer_; }
    ProphetVsProgrammer& programmer() noexcept { return programmer_; }
    const ProphetVsEditorDeck& editorDeck() const noexcept { return editorDeck_; }
    const std::vector<SwitchSpec>& switchSpecs() const noexcept { return switches_; }
    juce::String getTooltip() override;
    juce::Rectangle<float> getSwitchRect(pvs::ButtonId id) const noexcept;
    juce::Rectangle<float> getEditorToggleRect() const noexcept;
    juce::Rectangle<float> getBankButtonRect() const noexcept;
    juce::Rectangle<float> getPatchBannerRect() const noexcept;
    juce::Rectangle<float> getPatchStepRect(bool next) const noexcept;
    juce::Rectangle<float> getTopActionRect(int idx) const noexcept;
    juce::Rectangle<float> getJoystickRect() const noexcept { return joystickRect_; }
    juce::Rectangle<float> getBalanceKnobRect() const noexcept { return balanceKnobRect_; }
    juce::Rectangle<float> getMasterVolKnobRect() const noexcept { return masterVolKnobRect_; }
    juce::Rectangle<float> getDataSliderRect() const noexcept { return dataSliderRect_; }
    juce::Rectangle<float> getLcdRect() const noexcept { return lcdRect_; }
    juce::Rectangle<float> getSeg7Rect() const noexcept { return seg7Rect_; }
    juce::Rectangle<float> getCartPortRect() const noexcept { return cartPortRect_; }
    juce::Rectangle<float> getRoutingMatrixRect() const noexcept { return routingMatrixRect_; }
    juce::Rectangle<float> getPitchWheelRect() const noexcept { return pitchWheelRect_; }
    juce::Rectangle<float> getModWheelRect() const noexcept { return modWheelRect_; }
    juce::Rectangle<float> getKeybedRect() const noexcept { return keybedRect_; }
    juce::Rectangle<float> getUnisonRect() const noexcept { return unisonRect_; }
    juce::Point<float> toLogical(juce::Point<float> p) const noexcept;
    juce::Rectangle<int> logicalToScreenRect(juce::Rectangle<float> lr) const;

    void buildUnifiedParamMenu(const std::vector<juce::String>& paramIds,
                               juce::PopupMenu& root,
                               std::vector<std::vector<float>>& allVals) const;
    void openUnifiedParamMenu(const std::vector<juce::String>& paramIds,
                              juce::Rectangle<float> anchorLogical);
    void openParamContextMenuForTesting(const juce::String& paramId, juce::Rectangle<float> anchorLogical);
    int openMenuCountForTesting() const noexcept { return openMenuCount_; }
    int paintCountForTesting() const noexcept { return paintCount_; }
    void resetPaintCountForTesting() noexcept { paintCount_ = 0; }
    bool isQwertyNoteHeldForTesting(int midiNote) const noexcept;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void focusLost(FocusChangeType cause) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;

private:
    struct GroupHeader {
        const char* title = "";
        juce::Rectangle<float> rect;
    };

    static bool isMenuTrigger(const juce::MouseEvent& e) noexcept {
        return e.mods.isPopupMenu() || e.mods.isAltDown();
    }

    void timerCallback() override;
    void buildFaceplateGeometry();
    void layoutUnisonStrip();
    void ensureStaticCache(float physicalScale) const;

    // Static baked faceplate renderers
    void paintStaticFaceplate(juce::Graphics& g) const;
    void drawRearJackSilkscreen(juce::Graphics& g) const;
    void drawProphetEmblem(juce::Graphics& g) const;
    void drawEnvelopeSchematic(juce::Graphics& g) const;
    void drawRoutingMatrixStatic(juce::Graphics& g) const;
    void drawJoystickArrows(juce::Graphics& g) const;
    void drawDataEntryTicks(juce::Graphics& g) const;

    // Dynamic renderers
    void drawUtilityBar(juce::Graphics& g) const;
    void drawLcdDisplay(juce::Graphics& g) const;
    void draw7SegProgramDisplay(juce::Graphics& g) const;
    void drawSlanted7SegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t mask) const;
    void drawOmronSwitches(juce::Graphics& g) const;
    void drawVectorJoystick(juce::Graphics& g) const;
    void drawDataEntryPaddle(juce::Graphics& g) const;
    void drawCartridgePortDynamic(juce::Graphics& g) const;
    void drawRoutingMatrixActiveDots(juce::Graphics& g) const;
    void drawWheelBay(juce::Graphics& g) const;
    void drawProphetWheel(juce::Graphics& g, juce::Rectangle<float> slotRect,
                          float norm01, bool centerOrigin, bool hovered, bool dragging) const;
    void drawKeybed(juce::Graphics& g) const;

    // Hit testing & parameter helpers
    int hitTestSwitch(juce::Point<float> lp) const noexcept;
    int hitTestKeybed(juce::Point<float> lp) const noexcept;
    int velocityForKeybedY(float ly) const noexcept;
    bool ledStateForSwitch(pvs::ButtonId id) const noexcept;
    void handleFaceplateButtonPress(const SwitchSpec& sw, bool shiftHeld);

    // 1:1 Host automation gesture management
    void beginActiveGesture(juce::RangedAudioParameter* primary,
                            juce::RangedAudioParameter* secondary = nullptr);
    void endActiveGestures();
    void applyEditorParam(pvsparams::ParamId id, int rawVal);
    void applyDiscreteEditorParam(pvsparams::ParamId id, int rawVal);
    void stepEditorParamByWheel(pvsparams::ParamId id, float deltaY, bool fine);
    void stepProgrammerEncoder(int encIdx, int stepDir, bool insideActiveGesture);
    void applyContinuousHostParam(const juce::String& apvtsId, float rawVal,
                                  const std::function<void(float)>& applyFn);
    void openBankMenu();
    void openSaveSysexMenu();
    void openCartridgeMenu();
    void openRomChooser();
    void openSysexImportChooser();
    void openSysexSaveChooser(int mode);
    void openCartridgeImportChooser();
    void openCartridgeExportChooser();

    FontStoreGuard fontGuard_;
    ProphetVsPopupLookAndFeel popupLaf_;
    OpenAmProphetVsProcessor& proc_;
    OpenAmProphetVsProcessor::UiSnapshot snap_;
    ProphetVsProgrammer programmer_;
    ProphetVsEditorDeck editorDeck_;
    suite::AnalogUnisonStrip unisonStrip_;
    Callbacks callbacks_;

    // Baked static faceplate cache (keyed strictly by physical pixel scale).
    mutable juce::Image steelTile_;
    mutable juce::Image staticBg_;
    mutable float staticBgScale_ = 0.0f;

    // Faceplate geometry mapped directly from 1986 61-key photo measurements.
    juce::Rectangle<float> chassisRect_;
    float panelFoldY_ = 428.0f;
    juce::Rectangle<float> upperBlueBar_;
    juce::Rectangle<float> lowerBlueBar_;
    juce::Rectangle<float> lcdRect_;
    juce::Rectangle<float> seg7Rect_;
    juce::Rectangle<float> joystickRect_;
    juce::Rectangle<float> balanceKnobRect_;
    juce::Rectangle<float> masterVolKnobRect_;
    juce::Rectangle<float> dataSliderRect_;
    juce::Rectangle<float> envSchematicRect_;
    juce::Rectangle<float> cartPortRect_;
    juce::Rectangle<float> routingMatrixRect_;
    juce::Rectangle<float> leftCheekRect_;
    juce::Rectangle<float> rightCheekRect_;
    juce::Rectangle<float> pitchWheelRect_;
    juce::Rectangle<float> modWheelRect_;
    juce::Rectangle<float> keybedRect_;
    juce::Rectangle<float> unisonRect_;
    std::vector<GroupHeader> groupHeaders_;
    std::vector<SwitchSpec> switches_;

    // Interactive state
    bool editorExpanded_ = false;
    bool deterministicRender_ = false;
    bool qwertyEnabled_ = true;
    bool scrollWheelEnabled_ = true;
    bool snapshotOverrideActive_ = false;
    bool wasLearning_ = false;

    int dragEditorSlot_ = -1;
    int dragMixPt_ = -1;
    int dragProgPot_ = -1;
    int dragProgEnc_ = -1;
    float dragProgEncAccum_ = 0.0f;
    bool dragJoystick_ = false;
    bool dragBalance_ = false;
    bool dragMasterVol_ = false;
    bool dragDataSlider_ = false;
    bool dragPitchWheel_ = false;
    bool dragModWheel_ = false;
    float dragLastY_ = 0.0f;
    float dragAccumVal_ = 0.0f;
    juce::RangedAudioParameter* activeGestureParam1_ = nullptr;
    juce::RangedAudioParameter* activeGestureParam2_ = nullptr;

    int heldSwitchIdx_ = -1;
    int heldProgBtn_ = -1;
    int heldPatchStep_ = -1; // 0 = prev, 1 = next
    int patchStepHoldTicks_ = 0;
    int mouseMidiNote_ = -1;
    std::array<bool, 25> qwertyHeld_{};

    // Hover state (repaints strictly gated on hover transitions)
    int hoverSwitch_ = -1;
    int hoverTopAction_ = -1;
    int hoverPatchStep_ = -1;
    bool hoverBankBtn_ = false;
    bool hoverPatchBanner_ = false;
    bool hoverEditorToggle_ = false;
    bool hoverJoystick_ = false;
    bool hoverBalance_ = false;
    bool hoverMasterVol_ = false;
    bool hoverDataSlider_ = false;
    bool hoverPitchWheel_ = false;
    bool hoverModWheel_ = false;
    bool hoverCartPort_ = false;
    int hoverProgPot_ = -1;
    int hoverProgBtn_ = -1;
    int hoverProgEnc_ = -1;
    int hoverProgOledCol_ = -1;
    int hoverEditorSlot_ = -1;

    uint64_t lastVisualHash_ = 0;
    int openMenuCount_ = 0;
    bool overlayBlockingQwerty_ = false;
    bool isDestroying_ = false;
    mutable int paintCount_ = 0;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProphetVsPanel)
};

} // namespace pvsui
