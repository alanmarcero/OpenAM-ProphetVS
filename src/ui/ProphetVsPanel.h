#pragma once
#include "../PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <memory>
#include <vector>

namespace pvsui {

class ProphetVsPanel : public juce::Component,
                       private juce::Timer {
public:
    static constexpr int kLogicalW = 1360;
    static constexpr int kLogicalH = 720;

    explicit ProphetVsPanel(OpenAmProphetVsProcessor& proc);
    ~ProphetVsPanel() override;

    void paint(juce::Graphics& g) override;
    void resized() override {}

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    bool keyStateChanged(bool isKeyDown) override;
    bool keyPressed(const juce::KeyPress& key) override;

    void refreshSnapshot();
    void setQwertyEnabled(bool enabled) noexcept {
        qwertyEnabled_ = enabled;
        setWantsKeyboardFocus(enabled);
    }
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    void setInjectedSnapshot(const OpenAmProphetVsProcessor::UiSnapshot& snap) {
        injectedSnapshot_ = true;
        snap_ = snap;
        repaint();
    }

    std::function<void(const juce::String&, const juce::String&, int, bool, bool, const juce::String&)> onHoverInfo;
    std::function<void()> onOpenVectorEditor;

private:
    struct ModuleFrame {
        juce::Rectangle<float> rect;
        juce::String title;
        juce::Colour accent;
    };

    struct ButtonBox {
        juce::Rectangle<float> rect;
        juce::String label;
        pvs::ButtonId id;
        int ledIdx = -1; // -1 = none, 0..9 = hardware LED index
        int style = 0;   // 0=standard, 1=filter/amber, 2=numpad, 3=store(crimson), 4=enter(cyan)
    };

    enum class DragTarget {
        None,
        Joystick,
        DataSlider,
        MasterVol,
        StereoBal,
        PitchWheel,
        ModWheel,
        Keyboard
    };

    void timerCallback() override;
    void loadFonts();
    void buildLayout();
    juce::Point<float> toLogical(juce::Point<float> p) const;
    int hitKeyNote(juce::Point<float> lp) const;

    // Modular luxury hardware renderers
    void paintWoodCheeks(juce::Graphics& g) const;
    void paintChassis(juce::Graphics& g) const;
    void paintTopBar(juce::Graphics& g) const;
    void paintVectorStage(juce::Graphics& g) const;
    void paintDataFaderAndKnobs(juce::Graphics& g) const;
    void paintDisplayBridge(juce::Graphics& g) const;
    void paintModulesAndButtons(juce::Graphics& g) const;
    void paintWheelsAndKeyboard(juce::Graphics& g) const;

    void openProgramMenu();
    void openLoadRomDialog();
    void openLoadSysexDialog();
    void openExportSysexDialog();

    OpenAmProphetVsProcessor& proc_;
    OpenAmProphetVsProcessor::UiSnapshot snap_;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    // Bundled SIL OFL typography
    juce::Typeface::Ptr tfMichroma_;
    juce::Typeface::Ptr tfArchivo_;
    juce::Typeface::Ptr tfArchivoSemi_;
    juce::Typeface::Ptr tfJost_;
    juce::Typeface::Ptr tfJostSemi_;
    juce::Typeface::Ptr tfMono_;

    std::vector<ModuleFrame> modules_;
    std::vector<ButtonBox> buttons_;

    // Regions
    juce::Rectangle<float> topBarRect_;
    juce::Rectangle<float> bridgeRect_;
    juce::Rectangle<float> lcdRect_;
    juce::Rectangle<float> segRect_;
    juce::Rectangle<float> scopeRect_;
    juce::Rectangle<float> voiceBarRect_;
    juce::Rectangle<float> vectorPanelRect_;
    juce::Rectangle<float> joyRect_;
    std::array<juce::Rectangle<float>, 4> waveTileRects_;
    juce::Rectangle<float> filterStripRect_;
    juce::Rectangle<float> dataSliderRect_;
    juce::Rectangle<float> masterVolRect_;
    juce::Rectangle<float> stereoBalRect_;
    juce::Rectangle<float> wheelBayRect_;
    juce::Rectangle<float> pitchWheelRect_;
    juce::Rectangle<float> modWheelRect_;
    juce::Rectangle<float> keyboardRect_;
    juce::Rectangle<float> meterRect_;

    // Top bar & macro interactive rects
    juce::Rectangle<float> btnProgPrev_;
    juce::Rectangle<float> btnProgMenu_;
    juce::Rectangle<float> btnProgNext_;
    juce::Rectangle<float> btnLoadRom_;
    juce::Rectangle<float> btnLoadSyx_;
    juce::Rectangle<float> btnSaveSyx_;
    juce::Rectangle<float> btnDacMode_;
    juce::Rectangle<float> btnInitPatch_;
    juce::Rectangle<float> btnPanic_;
    juce::Rectangle<float> btnMacroRand_;
    juce::Rectangle<float> btnMacroBasicMix_;
    juce::Rectangle<float> btnMacroSustain_;

    DragTarget dragTarget_ = DragTarget::None;
    int dragLastNote_ = -1;
    int pressedBtnIdx_ = -1;
    int hoveredBtnIdx_ = -1;
    bool sustainLatched_ = false;
    float dragStartVal_ = 0.0f;
    float dragStartY_ = 0.0f;
    std::array<bool, 256> qwertyDown_{};
    int qwertyOctave_ = 4;
    bool qwertyEnabled_ = false;
    bool scrollWheelEnabled_ = true;
    bool injectedSnapshot_ = false;
};

} // namespace pvsui
