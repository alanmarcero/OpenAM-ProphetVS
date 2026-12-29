#pragma once

#include "PluginProcessor.h"
#include "ProphetVsLook.h"
#include "ProphetVsParams.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <array>
#include <string>
#include <vector>

namespace pvsui {

// Hardware-accurate 3U 19-inch Synth Programmer for Prophet VS mounted directly above the 61-key keybed.
// Clones all 45 rotary pots (39 black-capped + 6 electric-blue-capped), 7 sculpted pushbuttons
// (2ND L, ARP, PEEK, 2ND R, PREFS, PROGRAM, and electric-blue MOD), central 16x2 character OLED display
// with electric-blue encoder leader frame, and 4 endless rotary encoders covering all 143 Prophet VS
// synthesis & modulation routing parameters plus 8-character Program Name editing.
class ProphetVsProgrammer {
public:
    static constexpr float kTopY    = 426.0f;
    static constexpr float kBottomY = 804.0f;
    static constexpr float kHeight  = kBottomY - kTopY;
    static constexpr int   kPotCount     = 45;
    static constexpr int   kButtonCount  = 7;
    static constexpr int   kEncoderCount = 4;

    enum class ButtonKind : uint8_t {
        SecondLeft = 0,
        Arp,
        Peek,
        SecondRight,
        Prefs,
        Program,
        Mod
    };

    enum class Mode : uint8_t {
        Play = 0,
        Arp,
        Mod,
        Program,
        Prefs
    };

    enum class SecondaryAction : uint8_t {
        None = 0,
        Param,
        NameChar
    };

    struct PotSpec {
        int index = 0;
        int row = 0;
        int col = 0;
        bool blueCap = false;
        bool bipolarMarks = false;
        bool lfoIcons = false;
        bool loopRepeatSelector = false;
        pvsparams::ParamId primaryId = pvsparams::ParamId::OscAWave;
        SecondaryAction secAction = SecondaryAction::None;
        bool rightSide = false;
        pvsparams::ParamId secondaryId = pvsparams::ParamId::OscAWave;
        int nameCharIdx = -1;
        const char* primaryTooltip = "";
        const char* secondaryTooltip = "";
        juce::Point<float> center;
        juce::Rectangle<float> hitRect;
    };

    struct ButtonSpec {
        ButtonKind kind = ButtonKind::SecondLeft;
        bool blueCap = false;
        bool hasLed = true;
        bool topRow = true;
        const char* label = "";
        const char* tooltip = "";
        juce::Rectangle<float> rect;
    };

    struct EncoderBinding {
        enum class Action : uint8_t {
            None = 0,
            Param,
            EnvLoopGroup,
            ArpPage,
            ModPage,
            ModSource,
            ProgBank,
            ProgTens,
            ProgOnes,
            ProgInit,
            PrefsCart,
            PrefsDac
        };
        Action action = Action::None;
        pvsparams::ParamId paramId = pvsparams::ParamId::OscAWave;
        const char* label = "";
    };

    ProphetVsProgrammer();

    const std::array<PotSpec, kPotCount>& pots() const noexcept { return pots_; }
    const std::array<ButtonSpec, kButtonCount>& buttons() const noexcept { return buttons_; }
    const std::array<juce::Rectangle<float>, kEncoderCount>& encoderRects() const noexcept { return encoderRects_; }
    juce::Rectangle<float> chassisRect() const noexcept { return chassisRect_; }
    juce::Rectangle<float> faceplateRect() const noexcept { return faceplateRect_; }
    juce::Rectangle<float> oledRect() const noexcept { return oledRect_; }

    Mode mode() const noexcept { return mode_; }
    bool secondLeft() const noexcept { return secondLeft_; }
    bool secondRight() const noexcept { return secondRight_; }
    bool peekActive() const noexcept { return peekActive_; }
    int focusedPot() const noexcept { return focusedPot_; }
    int arpPage() const noexcept { return arpPage_; }
    int modSource() const noexcept { return modSource_; }
    int modPage() const noexcept { return modPage_; }
    int envLoopGroup() const noexcept { return envLoopGroup_; }

    void setSecondLeft(bool on) noexcept;
    void setSecondRight(bool on) noexcept;
    void setPeekActive(bool on) noexcept;
    void setMode(Mode m) noexcept;
    void setFocusedPot(int potIdx, const OpenAmProphetVsProcessor::UiSnapshot& snap) noexcept;
    void syncProgramOrigin(const OpenAmProphetVsProcessor::UiSnapshot& snap) noexcept;
    void setEnvLoopGroup(int grp0to2) noexcept;
    void setArpPage(int page0to3) noexcept;
    void setModSource(int src0to6) noexcept;
    void setModPage(int page) noexcept;
    void stepEncoderAngle(int encIdx, float deltaSteps) noexcept;

    // Hit testing (-1 if miss)
    int hitTestPot(juce::Point<float> lp) const noexcept;
    int hitTestButton(juce::Point<float> lp) const noexcept;
    int hitTestEncoder(juce::Point<float> lp) const noexcept;
    int hitTestOledColumn(juce::Point<float> lp) const noexcept;

    // Active layer queries for a pot
    bool isPotSecondaryActive(const PotSpec& p) const noexcept;
    bool isPotNameCharActive(const PotSpec& p) const noexcept;
    pvsparams::ParamId activeParamForPot(const PotSpec& p) const noexcept;
    std::vector<juce::String> menuParamIdsForPot(const PotSpec& p) const;
    juce::String tooltipForPot(int potIdx) const;
    juce::String tooltipForButton(int btnIdx) const;
    juce::String tooltipForEncoder(int encIdx, const OpenAmProphetVsProcessor::UiSnapshot& snap) const;

    // Dynamic 4-encoder bindings & 16x2 OLED text computation
    std::array<EncoderBinding, kEncoderCount> currentEncoderBindings(
        const OpenAmProphetVsProcessor::UiSnapshot& snap) const noexcept;
    bool modDestinationAtColumn(int col0to3, pvsparams::ParamId& outId) const noexcept;
    void formatOledLines(const OpenAmProphetVsProcessor::UiSnapshot& snap,
                         std::array<char, 17>& line0,
                         std::array<char, 17>& line1) const noexcept;

    uint64_t stateHash() const noexcept;

    // Static silkscreen & dynamic hardware control rendering
    void paintStatic(juce::Graphics& g, const juce::Image& steelTile) const;
    void paintDynamic(juce::Graphics& g,
                      const OpenAmProphetVsProcessor::UiSnapshot& snap,
                      int hoverPot,
                      int dragPot,
                      int hoverBtn,
                      int heldBtn,
                      int hoverEnc,
                      int dragEnc,
                      int hoverOledCol) const;

private:
    juce::Rectangle<float> chassisRect_;
    juce::Rectangle<float> leftEarRect_;
    juce::Rectangle<float> rightEarRect_;
    juce::Rectangle<float> faceplateRect_;
    juce::Rectangle<float> oledRect_;
    std::array<float, 13> colX_{};
    std::array<float, 4> rowY_{};
    std::array<PotSpec, kPotCount> pots_{};
    std::array<ButtonSpec, kButtonCount> buttons_{};
    std::array<juce::Rectangle<float>, kEncoderCount> encoderRects_{};
    std::array<float, kEncoderCount> encoderAngles_{};

    Mode mode_ = Mode::Play;
    bool secondLeft_ = false;
    bool secondRight_ = false;
    bool peekActive_ = false;
    int focusedPot_ = 21;
    int focusedOriginVal_ = 68;
    int syncedProgram_ = -1;
    bool syncedCart_ = false;
    bool hasTouchedPot_ = false;
    bool focusedSecondL_ = false;
    bool focusedSecondR_ = false;
    int envLoopGroup_ = 0;
    int arpPage_ = 0;
    int modSource_ = 0;
    int modPage_ = 0;
};

} // namespace pvsui
