#include "ProphetVsProgrammer.h"
#include "Hd44780Font5x7.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pvsui {

namespace {

constexpr const char* kNameAlphabet32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ12345 ";

constexpr std::array<pvsparams::ParamId, 3> kEnvLoopIds = {
    pvsparams::ParamId::FilLoop,
    pvsparams::ParamId::AmpLoop,
    pvsparams::ParamId::MixLoop
};

constexpr std::array<pvsparams::ParamId, 3> kEnvRepeatIds = {
    pvsparams::ParamId::FilRepeat,
    pvsparams::ParamId::AmpRepeat,
    pvsparams::ParamId::MixRepeat
};

struct ModSourceGroup {
    const char* shortName;
    bool hasAmount;
    pvsparams::ParamId amountId;
    int count;
    std::array<pvsparams::ParamId, 15> bits;
    std::array<const char*, 15> codes;
};

constexpr std::array<ModSourceGroup, 7> kModGroups = {{
    {
        "LFO1", true, pvsparams::ParamId::ModAmtLfo1, 10,
        { pvsparams::ParamId::ModLfo1FreqA, pvsparams::ParamId::ModLfo1FreqB,
          pvsparams::ParamId::ModLfo1FreqC, pvsparams::ParamId::ModLfo1FreqD,
          pvsparams::ParamId::ModLfo1Filter, pvsparams::ParamId::ModLfo1MixX,
          pvsparams::ParamId::ModLfo1MixY, pvsparams::ParamId::ModLfo1Lfo2Rate,
          pvsparams::ParamId::ModLfo1Lfo2Amt, pvsparams::ParamId::ModLfo1Pan },
        { "FA", "FB", "FC", "FD", "FL", "MX", "MY", "2R", "2A", "PN" }
    },
    {
        "LFO2", true, pvsparams::ParamId::ModAmtLfo2, 10,
        { pvsparams::ParamId::ModLfo2FreqA, pvsparams::ParamId::ModLfo2FreqB,
          pvsparams::ParamId::ModLfo2FreqC, pvsparams::ParamId::ModLfo2FreqD,
          pvsparams::ParamId::ModLfo2Filter, pvsparams::ParamId::ModLfo2MixX,
          pvsparams::ParamId::ModLfo2MixY, pvsparams::ParamId::ModLfo2Lfo1Rate,
          pvsparams::ParamId::ModLfo2Lfo1Amt, pvsparams::ParamId::ModLfo2Pan },
        { "FA", "FB", "FC", "FD", "FL", "MX", "MY", "1R", "1A", "PN" }
    },
    {
        "PRES", true, pvsparams::ParamId::ModAmtPressure, 15,
        { pvsparams::ParamId::ModPresFreqA, pvsparams::ParamId::ModPresFreqB,
          pvsparams::ParamId::ModPresFreqC, pvsparams::ParamId::ModPresFreqD,
          pvsparams::ParamId::ModPresFilter, pvsparams::ParamId::ModPresMixX,
          pvsparams::ParamId::ModPresMixY, pvsparams::ParamId::ModPresLfo1Rate,
          pvsparams::ParamId::ModPresLfo1Amt, pvsparams::ParamId::ModPresLfo2Rate,
          pvsparams::ParamId::ModPresLfo2Amt, pvsparams::ParamId::ModPresAmp,
          pvsparams::ParamId::ModPresPan, pvsparams::ParamId::ModPresChorusRate,
          pvsparams::ParamId::ModPresChorusDepth },
        { "FA", "FB", "FC", "FD", "FL", "MX", "MY", "1R", "1A", "2R", "2A", "AM", "PN", "CR", "CD" }
    },
    {
        "VELO", true, pvsparams::ParamId::ModAmtVelocity, 5,
        { pvsparams::ParamId::ModVelFilter, pvsparams::ParamId::ModVelMixX,
          pvsparams::ParamId::ModVelMixY, pvsparams::ParamId::ModVelAmp,
          pvsparams::ParamId::ModVelPan },
        { "FL", "MX", "MY", "AM", "PN" }
    },
    {
        "KYBD", true, pvsparams::ParamId::ModAmtKeyboard, 4,
        { pvsparams::ParamId::ModKbdFilter, pvsparams::ParamId::ModKbdMixX,
          pvsparams::ParamId::ModKbdMixY, pvsparams::ParamId::ModKbdPan },
        { "FL", "MX", "MY", "PN" }
    },
    {
        "FENV", true, pvsparams::ParamId::ModAmtFilEnv, 2,
        { pvsparams::ParamId::ModFEnvFreq, pvsparams::ParamId::ModFEnvPan },
        { "FQ", "PN" }
    },
    {
        "MWHL", false, pvsparams::ParamId::ModAmtLfo1, 3,
        { pvsparams::ParamId::ModWhlLfo1Amt, pvsparams::ParamId::ModWhlLfo2Amt,
          pvsparams::ParamId::ModWhlChorusDepth },
        { "1A", "2A", "CD" }
    }
}};

void writePadded16(std::array<char, 17>& dst, const char* src) noexcept {
    dst.fill(' ');
    dst[16] = '\0';
    if (src == nullptr)
        return;
    size_t i = 0;
    while (i < 16u && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
}

void drawBlueSectionBar(juce::Graphics& g, juce::Rectangle<float> r, const char* title) {
    g.setColour(col::kSeqBlue);
    g.fillRect(r);
    g.setColour(juce::Colours::white.withAlpha(0.15f));
    g.fillRect(r.getX(), r.getY(), r.getWidth(), 0.8f);
    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::CondBoldItalic, 10.2f));
    g.drawText(title, r.withTrimmedLeft(4.0f).withTrimmedRight(2.0f),
               juce::Justification::centredLeft, false);
}

} // namespace

ProphetVsProgrammer::ProphetVsProgrammer() {
    chassisRect_   = juce::Rectangle<float>(8.0f, kTopY, 1424.0f, kHeight);
    leftEarRect_   = juce::Rectangle<float>(8.0f, kTopY, 36.0f, kHeight);
    rightEarRect_  = juce::Rectangle<float>(1396.0f, kTopY, 36.0f, kHeight);
    faceplateRect_ = juce::Rectangle<float>(44.0f, kTopY, 1352.0f, kHeight);

    colX_ = {
        86.0f,  163.0f, 240.0f, 317.0f,
        405.0f, 489.0f,
        571.0f,
        896.0f, 974.0f,
        1074.0f, 1152.0f, 1230.0f, 1308.0f
    };
    rowY_ = {
        kTopY + 54.0f,
        kTopY + 138.0f,
        kTopY + 226.0f,
        kTopY + 314.0f
    };

    oledRect_ = juce::Rectangle<float>(636.0f, kTopY + 106.0f, 198.0f, 68.0f);

    const std::array<float, 4> centerCols = { 653.0f, 708.0f, 763.0f, 818.0f };
    size_t encIdx = 0;
    while (encIdx < kEncoderCount) {
        const float cx = centerCols[encIdx];
        encoderRects_[encIdx] = juce::Rectangle<float>(cx - 15.5f, rowY_[3] - 15.5f, 31.0f, 31.0f);
        ++encIdx;
    }

    const float topBtnY = kTopY + 32.0f;
    const float btnW = 24.0f;
    const float btnH = 34.0f;
    buttons_[0] = { ButtonKind::SecondLeft,  false, true,  true,  "2ND L",   "2ND L Layer (Mix Envelope Levels & Rates)",
                    juce::Rectangle<float>(centerCols[0] - btnW * 0.5f, topBtnY, btnW, btnH) };
    buttons_[1] = { ButtonKind::Arp,         false, true,  true,  "ARP",     "Arpeggiator Mode (10 Arp Parameters on OLED)",
                    juce::Rectangle<float>(centerCols[1] - btnW * 0.5f, topBtnY, btnW, btnH) };
    buttons_[2] = { ButtonKind::Peek,        false, true,  true,  "PEEK",    "Non-Destructive Peek Mode (Inspect Values Without Editing)",
                    juce::Rectangle<float>(centerCols[2] - btnW * 0.5f, topBtnY, btnW, btnH) };
    buttons_[3] = { ButtonKind::SecondRight, false, true,  true,  "2ND R",   "2ND R Layer (8-Voice Pan, Program Name 1-8 & Link Program)",
                    juce::Rectangle<float>(centerCols[3] - btnW * 0.5f, topBtnY, btnW, btnH) };

    const float leftBtnY = kTopY + 196.0f;
    buttons_[4] = { ButtonKind::Prefs,   false, false, false, "PREFS",   "Programmer Preferences (Bank Target & DAC Mode)",
                    juce::Rectangle<float>(colX_[0] - btnW * 0.5f, leftBtnY, btnW, btnH) };
    buttons_[5] = { ButtonKind::Program, false, false, false, "PROGRAM", "Program Select Mode (Bank, x10, x1 & Init)",
                    juce::Rectangle<float>(colX_[1] - btnW * 0.5f, leftBtnY, btnW, btnH) };
    buttons_[6] = { ButtonKind::Mod,     true,  true,  false, "MOD",     "Modulation Matrix Routing Mode (All 7 Sources x 49 Switches)",
                    juce::Rectangle<float>(colX_[2] - btnW * 0.5f, leftBtnY, btnW, btnH) };

    int idx = 0;
    auto defPot = [&](int row, int col, bool blueCap, bool bipolarMarks, bool lfoIcons, bool loopSel,
                      pvsparams::ParamId prim, SecondaryAction secAct, bool rightSide,
                      pvsparams::ParamId secId, int nameIdx,
                      const char* primTip, const char* secTip) {
        PotSpec p;
        p.index = idx;
        p.row = row;
        p.col = col;
        p.blueCap = blueCap;
        p.bipolarMarks = bipolarMarks;
        p.lfoIcons = lfoIcons;
        p.loopRepeatSelector = loopSel;
        p.primaryId = prim;
        p.secAction = secAct;
        p.rightSide = rightSide;
        p.secondaryId = secId;
        p.nameCharIdx = nameIdx;
        p.primaryTooltip = primTip;
        p.secondaryTooltip = secTip;
        p.center = { colX_[static_cast<size_t>(col)], rowY_[static_cast<size_t>(row)] };
        p.hitRect = juce::Rectangle<float>(p.center.x - 21.0f, p.center.y - 21.0f, 42.0f, 42.0f);
        pots_[static_cast<size_t>(idx)] = p;
        ++idx;
    };

    // Left Row 0: Wave A..D, LFO 1..2 Rate, Glide
    defPot(0, 0, false, false, false, false, pvsparams::ParamId::OscAWave, SecondaryAction::Param, false,
           pvsparams::ParamId::MixX0, -1, "Osc A Wave", "Mix Env Pt 0 X (2ND L)");
    defPot(0, 1, false, false, false, false, pvsparams::ParamId::OscBWave, SecondaryAction::Param, false,
           pvsparams::ParamId::MixX1, -1, "Osc B Wave", "Mix Env Pt 1 X (2ND L)");
    defPot(0, 2, false, false, false, false, pvsparams::ParamId::OscCWave, SecondaryAction::Param, false,
           pvsparams::ParamId::MixX2, -1, "Osc C Wave", "Mix Env Pt 2 X (2ND L)");
    defPot(0, 3, false, false, false, false, pvsparams::ParamId::OscDWave, SecondaryAction::Param, false,
           pvsparams::ParamId::MixX3, -1, "Osc D Wave", "Mix Env Pt 3 X (2ND L)");
    defPot(0, 4, false, false, false, false, pvsparams::ParamId::Lfo1Rate, SecondaryAction::Param, false,
           pvsparams::ParamId::MixX4, -1, "LFO 1 Rate", "Mix Env Pt 4 X (2ND L)");
    defPot(0, 5, false, false, false, false, pvsparams::ParamId::Lfo2Rate, SecondaryAction::None, false,
           pvsparams::ParamId::Lfo2Rate, -1, "LFO 2 Rate", "");
    defPot(0, 6, false, false, false, false, pvsparams::ParamId::Glide, SecondaryAction::None, false,
           pvsparams::ParamId::Glide, -1, "Voice Glide", "");

    // Left Row 1: Freq A..D (Fine + Enc 3 Coarse), LFO 1..2 Shape, Unison Detune
    defPot(1, 0, false, false, false, false, pvsparams::ParamId::OscAFine, SecondaryAction::Param, false,
           pvsparams::ParamId::MixY0, -1, "Osc A Fine Freq (Encoder 3: Coarse Freq)", "Mix Env Pt 0 Y (2ND L)");
    defPot(1, 1, false, false, false, false, pvsparams::ParamId::OscBFine, SecondaryAction::Param, false,
           pvsparams::ParamId::MixY1, -1, "Osc B Fine Freq (Encoder 3: Coarse Freq)", "Mix Env Pt 1 Y (2ND L)");
    defPot(1, 2, false, false, false, false, pvsparams::ParamId::OscCFine, SecondaryAction::Param, false,
           pvsparams::ParamId::MixY2, -1, "Osc C Fine Freq (Encoder 3: Coarse Freq)", "Mix Env Pt 2 Y (2ND L)");
    defPot(1, 3, false, false, false, false, pvsparams::ParamId::OscDFine, SecondaryAction::Param, false,
           pvsparams::ParamId::MixY3, -1, "Osc D Fine Freq (Encoder 3: Coarse Freq)", "Mix Env Pt 3 Y (2ND L)");
    defPot(1, 4, false, false, true,  false, pvsparams::ParamId::Lfo1Shape, SecondaryAction::Param, false,
           pvsparams::ParamId::MixY4, -1, "LFO 1 Shape", "Mix Env Pt 4 Y (2ND L)");
    defPot(1, 5, false, false, true,  false, pvsparams::ParamId::Lfo2Shape, SecondaryAction::None, false,
           pvsparams::ParamId::Lfo2Shape, -1, "LFO 2 Shape", "");
    defPot(1, 6, false, false, false, false, pvsparams::ParamId::UnisonDetune, SecondaryAction::None, false,
           pvsparams::ParamId::UnisonDetune, -1, "Unison Detune", "");

    // Left Row 3: 6 electric-blue MOD AMOUNT pots + Double Delay/Detune
    defPot(3, 0, true,  true,  false, false, pvsparams::ParamId::ModAmtVelocity, SecondaryAction::None, false,
           pvsparams::ParamId::ModAmtVelocity, -1, "Velocity Mod Amount", "");
    defPot(3, 1, true,  true,  false, false, pvsparams::ParamId::ModAmtPressure, SecondaryAction::Param, false,
           pvsparams::ParamId::MixRate1, -1, "Pressure Mod Amount", "Mix Env Rate 1 (2ND L)");
    defPot(3, 2, true,  true,  false, false, pvsparams::ParamId::ModAmtKeyboard, SecondaryAction::Param, false,
           pvsparams::ParamId::MixRate2, -1, "Keyboard Mod Amount", "Mix Env Rate 2 (2ND L)");
    defPot(3, 3, true,  true,  false, false, pvsparams::ParamId::ModAmtFilEnv, SecondaryAction::Param, false,
           pvsparams::ParamId::MixRate3, -1, "Filter Env Mod Amount", "Mix Env Rate 3 (2ND L)");
    defPot(3, 4, true,  false, false, false, pvsparams::ParamId::ModAmtLfo1, SecondaryAction::Param, false,
           pvsparams::ParamId::MixRate4, -1, "LFO 1 Mod Amount", "Mix Env Rate 4 (2ND L; Encoder 3: Rate 4A)");
    defPot(3, 5, true,  false, false, false, pvsparams::ParamId::ModAmtLfo2, SecondaryAction::None, false,
           pvsparams::ParamId::ModAmtLfo2, -1, "LFO 2 Mod Amount", "");
    defPot(3, 6, false, false, false, false, pvsparams::ParamId::DoubleDelay, SecondaryAction::None, false,
           pvsparams::ParamId::DoubleDelay, -1, "Double Delay (Encoder 3: Double Detune)", "");

    // Right Cols 7..8: FILTER + CHORUS & ENVs Loop/Repeat (2ND R = Voice Pan 1..8)
    defPot(0, 7, false, false, false, false, pvsparams::ParamId::FilterCutoff, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan1, -1, "Filter Cutoff", "Voice 1 Pan (2ND R)");
    defPot(0, 8, false, false, false, false, pvsparams::ParamId::FilterRes, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan2, -1, "Filter Resonance", "Voice 2 Pan (2ND R)");
    defPot(1, 7, false, false, false, false, pvsparams::ParamId::FilterEnvAmt, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan3, -1, "Filter Env Amount", "Voice 3 Pan (2ND R)");
    defPot(1, 8, false, false, false, false, pvsparams::ParamId::FilLevel0, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan4, -1, "Filter Env Level 0", "Voice 4 Pan (2ND R)");
    defPot(2, 7, false, false, false, false, pvsparams::ParamId::ChorusRate, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan5, -1, "Chorus Rate (Encoders 2/3: Chorus L/R Mode)", "Voice 5 Pan (2ND R)");
    defPot(2, 8, false, false, false, false, pvsparams::ParamId::ChorusDepth, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan6, -1, "Chorus Depth (Encoders 2/3: Chorus L/R Mode)", "Voice 6 Pan (2ND R)");
    defPot(3, 7, false, false, false, true,  pvsparams::ParamId::FilLoop, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan7, -1, "Envelopes Loop / Repeat (Enc 1: Env, Enc 3: Loop, Enc 4: Repeat)", "Voice 7 Pan (2ND R)");
    defPot(3, 8, false, false, false, false, pvsparams::ParamId::AmpLevel0, SecondaryAction::Param, true,
           pvsparams::ParamId::VoicePan8, -1, "Amp Env Level 0", "Voice 8 Pan (2ND R)");

    // Right Cols 9..12 Rows 0..1: FILTER ENV Rate 1..4 & Level 1..4 (2ND R = Program Name chars 1..8)
    defPot(0, 9,  false, false, false, false, pvsparams::ParamId::FilRate1,  SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilRate1,  0, "Filter Env Rate 1", "Program Name Char 1 (2ND R)");
    defPot(0, 10, false, false, false, false, pvsparams::ParamId::FilRate2,  SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilRate2,  1, "Filter Env Rate 2", "Program Name Char 2 (2ND R)");
    defPot(0, 11, false, false, false, false, pvsparams::ParamId::FilRate3,  SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilRate3,  2, "Filter Env Rate 3", "Program Name Char 3 (2ND R)");
    defPot(0, 12, false, false, false, false, pvsparams::ParamId::FilRate4,  SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilRate4,  3, "Filter Env Rate 4 (Encoder 3: Rate 4A)", "Program Name Char 4 (2ND R)");
    defPot(1, 9,  false, false, false, false, pvsparams::ParamId::FilLevel1, SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilLevel1, 4, "Filter Env Level 1", "Program Name Char 5 (2ND R)");
    defPot(1, 10, false, false, false, false, pvsparams::ParamId::FilLevel2, SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilLevel2, 5, "Filter Env Level 2", "Program Name Char 6 (2ND R)");
    defPot(1, 11, false, false, false, false, pvsparams::ParamId::FilLevel3, SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilLevel3, 6, "Filter Env Level 3", "Program Name Char 7 (2ND R)");
    defPot(1, 12, false, false, false, false, pvsparams::ParamId::FilLevel4, SecondaryAction::NameChar, true,
           pvsparams::ParamId::FilLevel4, 7, "Filter Env Level 4", "Program Name Char 8 (2ND R)");

    // Right Cols 9..12 Rows 2..3: AMP ENV Rate 1..4, Level 1..3 (+ 2ND R Link Program), Volume / Keymode
    defPot(2, 9,  false, false, false, false, pvsparams::ParamId::AmpRate1,   SecondaryAction::None,  true,
           pvsparams::ParamId::AmpRate1,   -1, "Amp Env Rate 1", "");
    defPot(2, 10, false, false, false, false, pvsparams::ParamId::AmpRate2,   SecondaryAction::None,  true,
           pvsparams::ParamId::AmpRate2,   -1, "Amp Env Rate 2", "");
    defPot(2, 11, false, false, false, false, pvsparams::ParamId::AmpRate3,   SecondaryAction::None,  true,
           pvsparams::ParamId::AmpRate3,   -1, "Amp Env Rate 3", "");
    defPot(2, 12, false, false, false, false, pvsparams::ParamId::AmpRate4,   SecondaryAction::None,  true,
           pvsparams::ParamId::AmpRate4,   -1, "Amp Env Rate 4 (Encoder 3: Rate 4A)", "");
    defPot(3, 9,  false, false, false, false, pvsparams::ParamId::AmpLevel1,  SecondaryAction::None,  true,
           pvsparams::ParamId::AmpLevel1,  -1, "Amp Env Level 1", "");
    defPot(3, 10, false, false, false, false, pvsparams::ParamId::AmpLevel2,  SecondaryAction::None,  true,
           pvsparams::ParamId::AmpLevel2,  -1, "Amp Env Level 2", "");
    defPot(3, 11, false, false, false, false, pvsparams::ParamId::AmpLevel3,  SecondaryAction::Param, true,
           pvsparams::ParamId::LinkProgram, -1, "Amp Env Level 3", "Link Program (2ND R)");
    defPot(3, 12, false, false, false, false, pvsparams::ParamId::ProgramVol, SecondaryAction::None,  true,
           pvsparams::ParamId::ProgramVol, -1, "Program Volume (Enc 2: Split Point, Enc 3: Keyboard Mode)", "");
}

void ProphetVsProgrammer::setSecondLeft(bool on) noexcept {
    secondLeft_ = on;
}

void ProphetVsProgrammer::setSecondRight(bool on) noexcept {
    secondRight_ = on;
}

void ProphetVsProgrammer::setPeekActive(bool on) noexcept {
    peekActive_ = on;
}

void ProphetVsProgrammer::setMode(Mode m) noexcept {
    mode_ = m;
}

void ProphetVsProgrammer::setFocusedPot(int potIdx, const OpenAmProphetVsProcessor::UiSnapshot& snap) noexcept {
    const int clamped = std::clamp(potIdx, 0, kPotCount - 1);
    const auto& p = pots_[static_cast<size_t>(clamped)];
    const bool layerChanged = !hasTouchedPot_
                           || (focusedPot_ != clamped)
                           || (focusedSecondL_ != secondLeft_)
                           || (focusedSecondR_ != secondRight_);
    hasTouchedPot_ = true;
    focusedPot_ = clamped;
    focusedSecondL_ = secondLeft_;
    focusedSecondR_ = secondRight_;
    syncedProgram_ = snap.currentProgram;
    syncedCart_ = snap.ledCart;
    if (isPotNameCharActive(p)) {
        focusedOriginVal_ = static_cast<int>(snap.editRam[static_cast<size_t>(0x4E + p.nameCharIdx)] & 31u);
        return;
    }
    if (layerChanged)
        focusedOriginVal_ = snap.getParamValue(activeParamForPot(p));
}

void ProphetVsProgrammer::syncProgramOrigin(const OpenAmProphetVsProcessor::UiSnapshot& snap) noexcept {
    if (syncedProgram_ == snap.currentProgram && syncedCart_ == snap.ledCart)
        return;
    syncedProgram_ = snap.currentProgram;
    syncedCart_ = snap.ledCart;
    const auto& p = pots_[static_cast<size_t>(std::clamp(focusedPot_, 0, kPotCount - 1))];
    if (isPotNameCharActive(p)) {
        focusedOriginVal_ = static_cast<int>(snap.editRam[static_cast<size_t>(0x4E + p.nameCharIdx)] & 31u);
        return;
    }
    focusedOriginVal_ = snap.getParamValue(activeParamForPot(p));
}

void ProphetVsProgrammer::setEnvLoopGroup(int grp0to2) noexcept {
    envLoopGroup_ = std::clamp(grp0to2, 0, 2);
}

void ProphetVsProgrammer::setArpPage(int page0to3) noexcept {
    arpPage_ = std::clamp(page0to3, 0, 3);
}

void ProphetVsProgrammer::setModSource(int src0to6) noexcept {
    modSource_ = std::clamp(src0to6, 0, 6);
    const int pageCount = (kModGroups[static_cast<size_t>(modSource_)].count + 3) / 4;
    modPage_ = std::clamp(modPage_, 0, std::max(0, pageCount - 1));
}

void ProphetVsProgrammer::setModPage(int page) noexcept {
    const int s = std::clamp(modSource_, 0, 6);
    const int pageCount = (kModGroups[static_cast<size_t>(s)].count + 3) / 4;
    modPage_ = std::clamp(page, 0, std::max(0, pageCount - 1));
}

void ProphetVsProgrammer::stepEncoderAngle(int encIdx, float deltaSteps) noexcept {
    if (encIdx < 0 || encIdx >= kEncoderCount)
        return;
    float next = encoderAngles_[static_cast<size_t>(encIdx)] + deltaSteps * 0.28f;
    next = std::fmod(next, juce::MathConstants<float>::twoPi);
    if (next < 0.0f)
        next += juce::MathConstants<float>::twoPi;
    encoderAngles_[static_cast<size_t>(encIdx)] = next;
}

int ProphetVsProgrammer::hitTestPot(juce::Point<float> lp) const noexcept {
    if (!faceplateRect_.contains(lp))
        return -1;
    const auto it = std::find_if(pots_.begin(), pots_.end(), [lp](const PotSpec& p) {
        return p.hitRect.contains(lp);
    });
    if (it == pots_.end())
        return -1;
    return it->index;
}

int ProphetVsProgrammer::hitTestButton(juce::Point<float> lp) const noexcept {
    if (!faceplateRect_.contains(lp))
        return -1;
    size_t i = 0;
    while (i < buttons_.size()) {
        if (buttons_[i].rect.expanded(2.0f, 2.0f).contains(lp))
            return static_cast<int>(i);
        ++i;
    }
    return -1;
}

int ProphetVsProgrammer::hitTestEncoder(juce::Point<float> lp) const noexcept {
    if (!faceplateRect_.contains(lp))
        return -1;
    size_t i = 0;
    while (i < encoderRects_.size()) {
        if (encoderRects_[i].expanded(3.0f, 3.0f).contains(lp))
            return static_cast<int>(i);
        ++i;
    }
    return -1;
}

int ProphetVsProgrammer::hitTestOledColumn(juce::Point<float> lp) const noexcept {
    if (!oledRect_.contains(lp))
        return -1;
    const float relX = (lp.x - oledRect_.getX()) / std::max(1.0f, oledRect_.getWidth());
    return std::clamp(static_cast<int>(relX * 4.0f), 0, 3);
}

bool ProphetVsProgrammer::isPotSecondaryActive(const PotSpec& p) const noexcept {
    if (p.secAction == SecondaryAction::None)
        return false;
    return p.rightSide ? secondRight_ : secondLeft_;
}

bool ProphetVsProgrammer::isPotNameCharActive(const PotSpec& p) const noexcept {
    return isPotSecondaryActive(p) && p.secAction == SecondaryAction::NameChar && p.nameCharIdx >= 0;
}

pvsparams::ParamId ProphetVsProgrammer::activeParamForPot(const PotSpec& p) const noexcept {
    if (isPotSecondaryActive(p) && p.secAction == SecondaryAction::Param)
        return p.secondaryId;
    if (p.loopRepeatSelector && !isPotSecondaryActive(p))
        return kEnvLoopIds[static_cast<size_t>(std::clamp(envLoopGroup_, 0, 2))];
    return p.primaryId;
}

std::vector<juce::String> ProphetVsProgrammer::menuParamIdsForPot(const PotSpec& p) const {
    if (isPotNameCharActive(p))
        return {};
    if (isPotSecondaryActive(p) && p.secAction == SecondaryAction::Param) {
        if (p.secondaryId == pvsparams::ParamId::MixRate4)
            return { pvsparams::spec(pvsparams::ParamId::MixRate4).apvtsId,
                     pvsparams::spec(pvsparams::ParamId::MixRate4A).apvtsId };
        return { pvsparams::spec(p.secondaryId).apvtsId };
    }
    if (p.loopRepeatSelector) {
        return {
            pvsparams::spec(pvsparams::ParamId::FilLoop).apvtsId,
            pvsparams::spec(pvsparams::ParamId::FilRepeat).apvtsId,
            pvsparams::spec(pvsparams::ParamId::AmpLoop).apvtsId,
            pvsparams::spec(pvsparams::ParamId::AmpRepeat).apvtsId,
            pvsparams::spec(pvsparams::ParamId::MixLoop).apvtsId,
            pvsparams::spec(pvsparams::ParamId::MixRepeat).apvtsId
        };
    }
    if (p.primaryId == pvsparams::ParamId::OscAFine)
        return { "oscAFine", "oscACoarse" };
    if (p.primaryId == pvsparams::ParamId::OscBFine)
        return { "oscBFine", "oscBCoarse" };
    if (p.primaryId == pvsparams::ParamId::OscCFine)
        return { "oscCFine", "oscCCoarse" };
    if (p.primaryId == pvsparams::ParamId::OscDFine)
        return { "oscDFine", "oscDCoarse" };
    if (p.primaryId == pvsparams::ParamId::FilRate4)
        return { "filRate4", "filRate4A" };
    if (p.primaryId == pvsparams::ParamId::AmpRate4)
        return { "ampRate4", "ampRate4A" };
    if (p.primaryId == pvsparams::ParamId::DoubleDelay)
        return { "doubleDelay", "doubleDetune" };
    if (p.primaryId == pvsparams::ParamId::ChorusRate)
        return { "chorusRate", "chorusMode" };
    if (p.primaryId == pvsparams::ParamId::ChorusDepth)
        return { "chorusDepth", "chorusMode" };
    if (p.primaryId == pvsparams::ParamId::ProgramVol)
        return { "programVol", "kbMode", "splitPoint" };
    return { pvsparams::spec(p.primaryId).apvtsId };
}

juce::String ProphetVsProgrammer::tooltipForPot(int potIdx) const {
    if (potIdx < 0 || potIdx >= kPotCount)
        return {};
    const auto& p = pots_[static_cast<size_t>(potIdx)];
    if (isPotSecondaryActive(p) && p.secondaryTooltip != nullptr && p.secondaryTooltip[0] != '\0')
        return p.secondaryTooltip;
    return p.primaryTooltip;
}

juce::String ProphetVsProgrammer::tooltipForButton(int btnIdx) const {
    if (btnIdx < 0 || btnIdx >= kButtonCount)
        return {};
    if (mode_ == Mode::Mod && btnIdx < 4) {
        pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
        if (modDestinationAtColumn(btnIdx, destId))
            return juce::String("Toggle ") + pvsparams::spec(destId).fullName;
    }
    return buttons_[static_cast<size_t>(btnIdx)].tooltip;
}

juce::String ProphetVsProgrammer::tooltipForEncoder(int encIdx,
                                                    const OpenAmProphetVsProcessor::UiSnapshot& snap) const {
    if (encIdx < 0 || encIdx >= kEncoderCount)
        return {};
    const auto bindings = currentEncoderBindings(snap);
    const auto& b = bindings[static_cast<size_t>(encIdx)];
    if (b.action == EncoderBinding::Action::Param)
        return juce::String("Encoder ") + juce::String(encIdx + 1) + ": " + pvsparams::spec(b.paramId).fullName;
    if (b.label != nullptr && b.label[0] != '\0')
        return juce::String("Encoder ") + juce::String(encIdx + 1) + ": " + b.label;
    return juce::String("Encoder ") + juce::String(encIdx + 1);
}

bool ProphetVsProgrammer::modDestinationAtColumn(int col0to3, pvsparams::ParamId& outId) const noexcept {
    if (col0to3 < 0 || col0to3 > 3)
        return false;
    const auto& grp = kModGroups[static_cast<size_t>(std::clamp(modSource_, 0, 6))];
    const int bitIdx = modPage_ * 4 + col0to3;
    if (bitIdx < 0 || bitIdx >= grp.count)
        return false;
    outId = grp.bits[static_cast<size_t>(bitIdx)];
    return true;
}

std::array<ProphetVsProgrammer::EncoderBinding, ProphetVsProgrammer::kEncoderCount>
ProphetVsProgrammer::currentEncoderBindings(const OpenAmProphetVsProcessor::UiSnapshot&) const noexcept {
    std::array<EncoderBinding, kEncoderCount> out{};

    if (mode_ == Mode::Arp) {
        out[0] = { EncoderBinding::Action::ArpPage, pvsparams::ParamId::ArpRate, "Arpeggiator Page (1-4)" };
        if (arpPage_ == 0) {
            out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpRate, "Arpeggiator Rate" };
            out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpMode, "Arpeggiator Mode" };
            out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpScan, "Arpeggiator Scan" };
            return out;
        }
        if (arpPage_ == 1) {
            out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpOctaves, "Arpeggiator Octaves" };
            out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpRepeats, "Arpeggiator Repeats" };
            out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpSplit, "Arpeggiator Split" };
            return out;
        }
        if (arpPage_ == 2) {
            out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpVoicing, "Arpeggiator Voicing" };
            out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpVelocity, "Arpeggiator Velocity" };
            out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpLayer, "Arpeggiator Layer" };
            return out;
        }
        out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::ArpRest, "Arpeggiator Rest" };
        return out;
    }

    if (mode_ == Mode::Mod) {
        const auto& grp = kModGroups[static_cast<size_t>(std::clamp(modSource_, 0, 6))];
        out[0] = { EncoderBinding::Action::ModPage, pvsparams::ParamId::ModAmtLfo1, "Modulation Destination Page" };
        out[1] = { EncoderBinding::Action::ModSource, pvsparams::ParamId::ModAmtLfo1, "Modulation Source (1-7)" };
        if (grp.hasAmount)
            out[2] = { EncoderBinding::Action::Param, grp.amountId, "Modulation Amount" };
        out[3] = { EncoderBinding::Action::ModPage, pvsparams::ParamId::ModAmtLfo1, "Modulation Destination Page" };
        return out;
    }

    if (mode_ == Mode::Program) {
        out[0] = { EncoderBinding::Action::ProgBank, pvsparams::ParamId::OscAWave, "Bank Target (Internal / Cartridge)" };
        out[1] = { EncoderBinding::Action::ProgTens, pvsparams::ParamId::OscAWave, "Program Step (+/-10)" };
        out[2] = { EncoderBinding::Action::ProgOnes, pvsparams::ParamId::OscAWave, "Program Step (+/-1)" };
        out[3] = { EncoderBinding::Action::ProgInit, pvsparams::ParamId::OscAWave, "Initialize Basic Patch" };
        return out;
    }

    if (mode_ == Mode::Prefs) {
        out[1] = { EncoderBinding::Action::PrefsCart, pvsparams::ParamId::OscAWave, "Bank Target (Internal / Cartridge)" };
        out[2] = { EncoderBinding::Action::PrefsDac,  pvsparams::ParamId::OscAWave, "DAC Readout Mode (12-Bit / Linear)" };
        return out;
    }

    const auto& p = pots_[static_cast<size_t>(std::clamp(focusedPot_, 0, kPotCount - 1))];
    if (isPotNameCharActive(p))
        return out;

    if (p.loopRepeatSelector && !isPotSecondaryActive(p)) {
        const size_t grpIdx = static_cast<size_t>(std::clamp(envLoopGroup_, 0, 2));
        out[0] = { EncoderBinding::Action::EnvLoopGroup, pvsparams::ParamId::FilLoop, "Select Envelope (Filter / Amp / Mix)" };
        out[2] = { EncoderBinding::Action::Param, kEnvLoopIds[grpIdx],   "Envelope Loop" };
        out[3] = { EncoderBinding::Action::Param, kEnvRepeatIds[grpIdx], "Envelope Repeat" };
        return out;
    }

    const auto activeId = activeParamForPot(p);
    if (activeId == pvsparams::ParamId::OscAFine) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscACoarse, "Osc A Coarse Freq" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscAFine,   "Osc A Fine Freq" };
        return out;
    }
    if (activeId == pvsparams::ParamId::OscBFine) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscBCoarse, "Osc B Coarse Freq" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscBFine,   "Osc B Fine Freq" };
        return out;
    }
    if (activeId == pvsparams::ParamId::OscCFine) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscCCoarse, "Osc C Coarse Freq" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscCFine,   "Osc C Fine Freq" };
        return out;
    }
    if (activeId == pvsparams::ParamId::OscDFine) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscDCoarse, "Osc D Coarse Freq" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::OscDFine,   "Osc D Fine Freq" };
        return out;
    }
    if (activeId == pvsparams::ParamId::FilRate4) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::FilRate4A, "Filter Env Rate 4A" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::FilRate4,  "Filter Env Rate 4" };
        return out;
    }
    if (activeId == pvsparams::ParamId::AmpRate4) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::AmpRate4A, "Amp Env Rate 4A" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::AmpRate4,  "Amp Env Rate 4" };
        return out;
    }
    if (activeId == pvsparams::ParamId::MixRate4) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::MixRate4A, "Mix Env Rate 4A" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::MixRate4,  "Mix Env Rate 4" };
        return out;
    }
    if (activeId == pvsparams::ParamId::DoubleDelay) {
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::DoubleDetune, "Double Detune" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::DoubleDelay,  "Double Delay" };
        return out;
    }
    if (activeId == pvsparams::ParamId::ChorusRate || activeId == pvsparams::ParamId::ChorusDepth) {
        out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::ChorusMode, "Chorus L/R Mode" };
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::ChorusMode, "Chorus L/R Mode" };
        out[3] = { EncoderBinding::Action::Param, activeId, pvsparams::spec(activeId).fullName };
        return out;
    }
    if (activeId == pvsparams::ParamId::ProgramVol) {
        out[1] = { EncoderBinding::Action::Param, pvsparams::ParamId::SplitPoint, "Split Point" };
        out[2] = { EncoderBinding::Action::Param, pvsparams::ParamId::KbMode,     "Keyboard Mode" };
        out[3] = { EncoderBinding::Action::Param, pvsparams::ParamId::ProgramVol, "Program Volume" };
        return out;
    }

    out[3] = { EncoderBinding::Action::Param, activeId, pvsparams::spec(activeId).fullName };
    return out;
}

void ProphetVsProgrammer::formatOledLines(const OpenAmProphetVsProcessor::UiSnapshot& snap,
                                          std::array<char, 17>& line0,
                                          std::array<char, 17>& line1) const noexcept {
    char r0[32]{};
    char r1[32]{};

    if (mode_ == Mode::Arp) {
        if (arpPage_ == 0) {
            std::snprintf(r0, sizeof(r0), "ARP  RAT MOD SCN");
            std::snprintf(r1, sizeof(r1), "1/4  %3s %-3.3s %-3.3s",
                          pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::ArpRate),
                                                 snap.getParamValue(pvsparams::ParamId::ArpRate)).c_str(),
                          pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::ArpMode),
                                                 snap.getParamValue(pvsparams::ParamId::ArpMode)).c_str(),
                          pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::ArpScan),
                                                 snap.getParamValue(pvsparams::ParamId::ArpScan)).c_str());
            writePadded16(line0, r0);
            writePadded16(line1, r1);
            return;
        }
        if (arpPage_ == 1) {
            std::snprintf(r0, sizeof(r0), "ARP  OCT REP SPL");
            std::snprintf(r1, sizeof(r1), "2/4   %d   %d  %-3.3s",
                          snap.getParamValue(pvsparams::ParamId::ArpOctaves) + 1,
                          snap.getParamValue(pvsparams::ParamId::ArpRepeats) + 1,
                          pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::ArpSplit),
                                                 snap.getParamValue(pvsparams::ParamId::ArpSplit)).c_str());
            writePadded16(line0, r0);
            writePadded16(line1, r1);
            return;
        }
        if (arpPage_ == 2) {
            std::snprintf(r0, sizeof(r0), "ARP  VOI VEL LYR");
            std::snprintf(r1, sizeof(r1), "3/4  %-3.3s %-3.3s %-3.3s",
                          snap.getParamValue(pvsparams::ParamId::ArpVoicing) != 0 ? "PLY" : "MON",
                          snap.getParamValue(pvsparams::ParamId::ArpVelocity) != 0 ? "ON" : "OFF",
                          snap.getParamValue(pvsparams::ParamId::ArpLayer) != 0 ? "ON" : "OFF");
            writePadded16(line0, r0);
            writePadded16(line1, r1);
            return;
        }
        std::snprintf(r0, sizeof(r0), "ARP  RST        ");
        std::snprintf(r1, sizeof(r1), "4/4  %-3.3s        ",
                      snap.getParamValue(pvsparams::ParamId::ArpRest) != 0 ? "ON" : "OFF");
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (mode_ == Mode::Mod) {
        const int srcIdx = std::clamp(modSource_, 0, 6);
        const auto& grp = kModGroups[static_cast<size_t>(srcIdx)];
        const int totalPages = (grp.count + 3) / 4;
        const int curPg = std::clamp(modPage_, 0, std::max(0, totalPages - 1));
        std::string amtTxt = "---";
        if (grp.hasAmount)
            amtTxt = pvsparams::formatValue(pvsparams::spec(grp.amountId), snap.getParamValue(grp.amountId));
        std::snprintf(r0, sizeof(r0), "MOD %-4.4s %3s %d/%d",
                      grp.shortName, amtTxt.c_str(), curPg + 1, totalPages);

        line1.fill(' ');
        line1[16] = '\0';
        int c = 0;
        while (c < 4) {
            const int bitIdx = curPg * 4 + c;
            if (bitIdx < grp.count) {
                const char* code = grp.codes[static_cast<size_t>(bitIdx)];
                const bool on = snap.getParamValue(grp.bits[static_cast<size_t>(bitIdx)]) != 0;
                const size_t base = static_cast<size_t>(c * 4);
                line1[base]     = code[0];
                line1[base + 1] = code[1];
                line1[base + 2] = on ? '*' : '-';
                line1[base + 3] = ' ';
            }
            ++c;
        }
        writePadded16(line0, r0);
        return;
    }

    if (mode_ == Mode::Program) {
        std::snprintf(r0, sizeof(r0), "%s%02d %-11.11s",
                      snap.ledCart ? "C" : "I", snap.currentProgram, snap.programName);
        std::snprintf(r1, sizeof(r1), "BNK  x10  x1 INI");
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (mode_ == Mode::Prefs) {
        std::snprintf(r0, sizeof(r0), "PREF BNK DAC ROM");
        std::snprintf(r1, sizeof(r1), "PLAY %s %s %s",
                      snap.ledCart ? "CRT" : "INT",
                      snap.authenticDac ? "12B" : "LIN",
                      snap.romLoaded ? "OK " : "STBY");
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    const auto& p = pots_[static_cast<size_t>(std::clamp(focusedPot_, 0, kPotCount - 1))];
    if (isPotNameCharActive(p)) {
        const uint8_t enc = snap.editRam[static_cast<size_t>(0x4E + p.nameCharIdx)] & 31u;
        const char ch = kNameAlphabet32[enc];
        std::snprintf(r0, sizeof(r0), "%sNAME CHAR %d ",
                      peekActive_ ? "PEEK " : "EDIT ", p.nameCharIdx + 1);
        std::snprintf(r1, sizeof(r1), "\"%-8.8s\"   [%c]", snap.programName, ch);
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (p.loopRepeatSelector && !isPotSecondaryActive(p)) {
        static constexpr const char* kEnvNames[3] = { "F.EN", "A.EN", "M.EN" };
        const size_t grpIdx = static_cast<size_t>(std::clamp(envLoopGroup_, 0, 2));
        const auto loopId = kEnvLoopIds[grpIdx];
        const auto repId  = kEnvRepeatIds[grpIdx];
        std::snprintf(r0, sizeof(r0), "%sENV  LOOP RP", peekActive_ ? "PK  " : "SEL ");
        std::snprintf(r1, sizeof(r1), "%-4.4s    %-5.5s%-3.3s",
                      kEnvNames[grpIdx],
                      pvsparams::formatValue(pvsparams::spec(loopId), snap.getParamValue(loopId)).c_str(),
                      pvsparams::formatValue(pvsparams::spec(repId), snap.getParamValue(repId)).c_str());
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    const auto activeId = activeParamForPot(p);
    if (activeId == pvsparams::ParamId::OscAFine || activeId == pvsparams::ParamId::OscBFine
        || activeId == pvsparams::ParamId::OscCFine || activeId == pvsparams::ParamId::OscDFine) {
        const int osc = static_cast<int>(activeId) - static_cast<int>(pvsparams::ParamId::OscAFine);
        const auto crsId = static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::OscACoarse) + osc);
        static constexpr const char* kOscTag[4] = { "OSCA", "OSCB", "OSCC", "OSCD" };
        std::snprintf(r0, sizeof(r0), "%s %s CRS FIN", kOscTag[osc], peekActive_ ? "PK " : "FRQ");
        std::snprintf(r1, sizeof(r1), "TUNE     %+3d  %02d",
                      snap.getParamValue(crsId), snap.getParamValue(activeId));
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (activeId == pvsparams::ParamId::FilRate4 || activeId == pvsparams::ParamId::AmpRate4
        || activeId == pvsparams::ParamId::MixRate4) {
        pvsparams::ParamId r4aId = pvsparams::ParamId::MixRate4A;
        const char* tag = "MENV";
        if (activeId == pvsparams::ParamId::FilRate4) {
            r4aId = pvsparams::ParamId::FilRate4A;
            tag = "FENV";
        }
        if (activeId == pvsparams::ParamId::AmpRate4) {
            r4aId = pvsparams::ParamId::AmpRate4A;
            tag = "AENV";
        }
        std::snprintf(r0, sizeof(r0), "%s %s R4A  R4", tag, peekActive_ ? "PK " : "REL");
        std::snprintf(r1, sizeof(r1), "RATE      %2d  %2d",
                      snap.getParamValue(r4aId), snap.getParamValue(activeId));
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (activeId == pvsparams::ParamId::DoubleDelay) {
        const int dly = snap.getParamValue(pvsparams::ParamId::DoubleDelay);
        const int det = snap.getParamValue(pvsparams::ParamId::DoubleDetune);
        std::snprintf(r0, sizeof(r0), "DBL  %s DET DLY", peekActive_ ? "PK " : "MOD");
        std::snprintf(r1, sizeof(r1), "%3dms     %2d %3d", dly * 4, det, dly);
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (activeId == pvsparams::ParamId::ChorusRate || activeId == pvsparams::ParamId::ChorusDepth) {
        const int cm = snap.getParamValue(pvsparams::ParamId::ChorusMode);
        const char lMark = ((cm & 1) != 0) ? '*' : '-';
        const char rMark = ((cm & 2) != 0) ? '*' : '-';
        const bool isRate = (activeId == pvsparams::ParamId::ChorusRate);
        std::snprintf(r0, sizeof(r0), "CHOR L%cR%c MOD %s", lMark, rMark, isRate ? "RAT" : "DEP");
        std::snprintf(r1, sizeof(r1), "%s     %-3.3s  %2d",
                      peekActive_ ? "PEEK" : "BBD ",
                      pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::ChorusMode), cm).c_str(),
                      snap.getParamValue(activeId));
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    if (activeId == pvsparams::ParamId::ProgramVol) {
        const auto spTxt = pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::SplitPoint),
                                                  snap.getParamValue(pvsparams::ParamId::SplitPoint));
        const auto kmTxt = pvsparams::formatValue(pvsparams::spec(pvsparams::ParamId::KbMode),
                                                  snap.getParamValue(pvsparams::ParamId::KbMode));
        std::snprintf(r0, sizeof(r0), "%s SPL MOD VOL", peekActive_ ? "PEEK" : "OUT ");
        std::snprintf(r1, sizeof(r1), "KEY  %-3.3s %-3.3s  %2d",
                      spTxt.c_str(), kmTxt.c_str(), snap.getParamValue(pvsparams::ParamId::ProgramVol));
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }

    const auto& s = pvsparams::spec(activeId);
    const int curVal = snap.getParamValue(activeId);
    const auto curTxt = pvsparams::formatValue(s, curVal);
    const int origClamped = pvsparams::clampParam(s, focusedOriginVal_);
    const auto origTxt = pvsparams::formatValue(s, origClamped);
    if (peekActive_) {
        std::snprintf(r0, sizeof(r0), "PEEK %-11.11s", s.fullName);
        std::snprintf(r1, sizeof(r1), "VAL: %-11.11s", curTxt.c_str());
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }
    if (!hasTouchedPot_ && curVal == origClamped) {
        const int valLen = std::min(14, static_cast<int>(curTxt.size()));
        const int nameWidth = std::max(1, 15 - valLen);
        std::snprintf(r0, sizeof(r0), "%s%02d %-12.12s",
                      snap.ledCart ? "C" : "P", snap.currentProgram, snap.programName);
        std::snprintf(r1, sizeof(r1), "%-*.*s %s", nameWidth, nameWidth, s.fullName, curTxt.c_str());
        writePadded16(line0, r0);
        writePadded16(line1, r1);
        return;
    }
    std::snprintf(r0, sizeof(r0), "%-16.16s", s.fullName);
    std::snprintf(r1, sizeof(r1), "OLD:%-4.4s NOW:%-3.3s", origTxt.c_str(), curTxt.c_str());
    writePadded16(line0, r0);
    writePadded16(line1, r1);
}

uint64_t ProphetVsProgrammer::stateHash() const noexcept {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(mode_));
    mix(secondLeft_ ? 1ull : 0ull);
    mix(secondRight_ ? 1ull : 0ull);
    mix(peekActive_ ? 1ull : 0ull);
    mix(static_cast<uint64_t>(focusedPot_));
    mix(static_cast<uint64_t>(focusedOriginVal_ + 256));
    mix(hasTouchedPot_ ? 1ull : 0ull);
    mix(static_cast<uint64_t>(envLoopGroup_));
    mix(static_cast<uint64_t>(arpPage_));
    mix(static_cast<uint64_t>(modSource_));
    mix(static_cast<uint64_t>(modPage_));
    size_t i = 0;
    while (i < kEncoderCount) {
        mix(static_cast<uint64_t>(std::lround(encoderAngles_[i] * 100.0f)));
        ++i;
    }
    return h;
}

void ProphetVsProgrammer::paintStatic(juce::Graphics& g, const juce::Image& steelTile) const {
    // Recessed horizontal seam separating the 1986 Prophet VS upper panel from the 3U Synth Programmer bay
    g.setColour(juce::Colour(0xFF07080B));
    g.fillRect(chassisRect_.getX(), kTopY - 2.0f, chassisRect_.getWidth(), kHeight + 4.0f);

    // 3U 19-inch rack-mount steel chassis & faceplate
    {
        juce::Graphics::ScopedSaveState ss(g);
        juce::Path clip;
        clip.addRoundedRectangle(chassisRect_, 2.5f);
        g.reduceClipRegion(clip);

        if (steelTile.isValid()) {
            g.setTiledImageFill(steelTile, 17, static_cast<int>(kTopY), 1.0f);
            g.fillRect(chassisRect_);
        }
        if (!steelTile.isValid()) {
            g.setColour(col::kChassisBase);
            g.fillRect(chassisRect_);
        }

        juce::ColourGradient light(juce::Colour(0x22FFFFFF), faceplateRect_.getX(), faceplateRect_.getY(),
                                   juce::Colour(0x3E000000), faceplateRect_.getRight(), faceplateRect_.getBottom(), false);
        light.addColour(0.30, juce::Colour(0x08FFFFFF));
        g.setGradientFill(light);
        g.fillRect(faceplateRect_);

        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillRect(leftEarRect_);
        g.fillRect(rightEarRect_);

        const std::array<juce::Point<float>, 4> rackSlots = {{
            { leftEarRect_.getCentreX(),  kTopY + 24.0f },
            { leftEarRect_.getCentreX(),  kBottomY - 24.0f },
            { rightEarRect_.getCentreX(), kTopY + 24.0f },
            { rightEarRect_.getCentreX(), kBottomY - 24.0f }
        }};
        size_t sIdx = 0;
        while (sIdx < rackSlots.size()) {
            const auto sp = rackSlots[sIdx];
            const juce::Rectangle<float> slot(sp.x - 8.5f, sp.y - 4.5f, 17.0f, 9.0f);
            g.setColour(col::kChassisDeep);
            g.fillRoundedRectangle(slot, 4.5f);
            g.setColour(juce::Colours::black.withAlpha(0.85f));
            g.drawRoundedRectangle(slot, 4.5f, 1.0f);
            g.setColour(juce::Colours::white.withAlpha(0.16f));
            g.drawLine(slot.getX() + 3.0f, slot.getBottom() + 0.6f, slot.getRight() - 3.0f, slot.getBottom() + 0.6f, 0.8f);
            ++sIdx;
        }

        g.setColour(juce::Colours::black.withAlpha(0.75f));
        g.drawLine(faceplateRect_.getX(), kTopY, faceplateRect_.getX(), kBottomY, 1.4f);
        g.drawLine(faceplateRect_.getRight(), kTopY, faceplateRect_.getRight(), kBottomY, 1.4f);
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.drawLine(faceplateRect_.getX() + 1.2f, kTopY + 1.0f, faceplateRect_.getX() + 1.2f, kBottomY - 1.0f, 0.9f);
        g.drawLine(faceplateRect_.getX() + 2.0f, kTopY + 0.9f, faceplateRect_.getRight() - 2.0f, kTopY + 0.9f, 1.0f);
    }

    const float hdrTopY = kTopY + 8.0f;
    const float hdrH = 14.0f;

    // 1. OSCILLATOR GROUP silkscreen & blue structural rules
    drawBlueSectionBar(g, { colX_[0] - 26.0f, hdrTopY, (colX_[3] + 26.0f) - (colX_[0] - 26.0f), hdrH }, "OSCILLATOR GROUP");
    const float oscMidX = (colX_[1] + colX_[2]) * 0.5f;
    const float oscLineBotY = rowY_[1] + 28.0f;
    g.setColour(col::kSeqBlue);
    g.fillRect(oscMidX - 1.0f, hdrTopY + hdrH, 2.0f, (rowY_[0] + 22.0f) - (hdrTopY + hdrH));
    g.fillRect(oscMidX - 1.0f, rowY_[1] - 10.0f, 2.0f, oscLineBotY - (rowY_[1] - 10.0f));
    g.fillRect(colX_[0] - 26.0f, oscLineBotY, (colX_[3] + 26.0f) - (colX_[0] - 26.0f), 2.2f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 10.2f));
    g.drawText("Wave", juce::Rectangle<float>(oscMidX - 24.0f, rowY_[0] + 22.0f, 48.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Freq", juce::Rectangle<float>(oscMidX - 24.0f, rowY_[0] + 36.0f, 48.0f, 13.0f), juce::Justification::centred, false);

    static constexpr const char* kOscLetters[4] = { "A", "B", "C", "D" };
    g.setFont(FontStore::get(FontRole::BoldItalic, 11.0f));
    size_t oscIdx = 0;
    while (oscIdx < 4u) {
        g.drawText(kOscLetters[oscIdx], juce::Rectangle<float>(colX_[oscIdx] - 16.0f, oscLineBotY + 3.0f, 32.0f, 13.0f),
                   juce::Justification::centred, false);
        ++oscIdx;
    }

    // 2. LFO GROUP silkscreen, blue dividers & 5-position radial waveform icons
    drawBlueSectionBar(g, { colX_[4] - 26.0f, hdrTopY, (colX_[5] + 26.0f) - (colX_[4] - 26.0f), hdrH }, "LFO GROUP");
    const float lfoMidX = (colX_[4] + colX_[5]) * 0.5f;
    g.setColour(col::kSeqBlue);
    g.fillRect(lfoMidX - 1.0f, hdrTopY + hdrH, 2.0f, (rowY_[0] + 24.0f) - (hdrTopY + hdrH));
    g.fillRect(lfoMidX - 1.0f, rowY_[0] + 40.0f, 2.0f, oscLineBotY - (rowY_[0] + 40.0f));
    g.fillRect(colX_[4] - 26.0f, oscLineBotY, (colX_[5] + 26.0f) - (colX_[4] - 26.0f), 2.2f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 10.2f));
    g.drawText("Rate", juce::Rectangle<float>(lfoMidX - 24.0f, rowY_[0] + 25.0f, 48.0f, 13.0f), juce::Justification::centred, false);
    g.setFont(FontStore::get(FontRole::BoldItalic, 11.0f));
    g.drawText("1", juce::Rectangle<float>(colX_[4] - 16.0f, oscLineBotY + 3.0f, 32.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("2", juce::Rectangle<float>(colX_[5] - 16.0f, oscLineBotY + 3.0f, 32.0f, 13.0f), juce::Justification::centred, false);

    size_t lfoIdx = 0;
    while (lfoIdx < 2u) {
        const juce::Point<float> center(colX_[4u + lfoIdx], rowY_[1]);
        const float r = 25.2f;
        const float kDegToRad = juce::MathConstants<float>::pi / 180.0f;
        g.setColour(col::kInkBright.withAlpha(0.92f));

        // 0: TRI (-135 deg)
        {
            const float rad = -135.0f * kDegToRad;
            const juce::Point<float> p(center.x + std::sin(rad) * r, center.y - std::cos(rad) * r);
            juce::Path tri;
            tri.startNewSubPath(p.x - 4.2f, p.y + 2.4f);
            tri.lineTo(p.x, p.y - 3.0f);
            tri.lineTo(p.x + 4.2f, p.y + 2.4f);
            g.strokePath(tri, juce::PathStrokeType(1.1f));
        }
        // 1: SQR (-67.5 deg)
        {
            const float rad = -67.5f * kDegToRad;
            const juce::Point<float> p(center.x + std::sin(rad) * r, center.y - std::cos(rad) * r);
            juce::Path sq;
            sq.startNewSubPath(p.x - 4.2f, p.y + 2.3f);
            sq.lineTo(p.x - 2.3f, p.y + 2.3f);
            sq.lineTo(p.x - 2.3f, p.y - 2.5f);
            sq.lineTo(p.x + 2.1f, p.y - 2.5f);
            sq.lineTo(p.x + 2.1f, p.y + 2.3f);
            sq.lineTo(p.x + 4.2f, p.y + 2.3f);
            g.strokePath(sq, juce::PathStrokeType(1.1f));
        }
        // 2: SAW (0 deg)
        {
            const juce::Point<float> p(center.x, center.y - r);
            juce::Path saw;
            saw.startNewSubPath(p.x - 3.4f, p.y + 2.4f);
            saw.lineTo(p.x - 3.4f, p.y - 2.6f);
            saw.lineTo(p.x + 3.8f, p.y + 2.4f);
            g.strokePath(saw, juce::PathStrokeType(1.1f));
        }
        // 3: RAMP (+67.5 deg)
        {
            const float rad = 67.5f * kDegToRad;
            const juce::Point<float> p(center.x + std::sin(rad) * r, center.y - std::cos(rad) * r);
            juce::Path rmp;
            rmp.startNewSubPath(p.x - 3.8f, p.y + 2.4f);
            rmp.lineTo(p.x + 3.4f, p.y - 2.6f);
            rmp.lineTo(p.x + 3.4f, p.y + 2.4f);
            g.strokePath(rmp, juce::PathStrokeType(1.1f));
        }
        // 4: RND (+135 deg — clear of lower-right knob shadow, horizontally level with TRI)
        {
            const float rad = 135.0f * kDegToRad;
            const juce::Point<float> p(center.x + std::sin(rad) * r, center.y - std::cos(rad) * r);
            g.setFont(FontStore::get(FontRole::CondBoldItalic, 7.6f));
            g.drawText("RND",
                       juce::Rectangle<float>(p.x - 1.5f, p.y - 5.5f, 22.0f, 10.0f),
                       juce::Justification::centredLeft, false);
        }
        ++lfoIdx;
    }

    // 3. Column 6 standalone white labels (Glide, Unison Detune, Double Delay/Detune)
    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 9.8f));
    g.drawText("Glide", juce::Rectangle<float>(colX_[6] - 28.0f, rowY_[0] + 22.0f, 56.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Unison Detune", juce::Rectangle<float>(colX_[6] - 38.0f, rowY_[1] + 22.0f, 76.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Double", juce::Rectangle<float>(colX_[6] - 36.0f, rowY_[3] + 21.0f, 72.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("Delay / Detune", juce::Rectangle<float>(colX_[6] - 42.0f, rowY_[3] + 31.0f, 84.0f, 11.0f), juce::Justification::centred, false);

    // 4. Row 2 Left button legends, clean-room OPENAM programmer badge & MOD AMOUNT header
    const float modBarY = kTopY + 240.0f;
    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::CondBoldItalic, 10.4f));
    g.drawText("PREFS",   juce::Rectangle<float>(colX_[0] - 26.0f, modBarY, 52.0f, 14.0f), juce::Justification::centred, false);
    g.drawText("PROGRAM", juce::Rectangle<float>(colX_[1] - 32.0f, modBarY, 64.0f, 14.0f), juce::Justification::centred, false);

    const juce::Rectangle<float> modPill(colX_[2] - 18.0f, modBarY, 36.0f, 14.0f);
    g.setColour(col::kSeqBlue);
    g.fillRect(modPill);
    g.setColour(col::kInkBright);
    g.drawText("MOD", modPill, juce::Justification::centred, false);

    const juce::Rectangle<float> amtBar(colX_[2] + 24.0f, modBarY, 132.0f, 14.0f);
    drawBlueSectionBar(g, amtBar, "AMOUNT");
    size_t stripe = 0;
    while (stripe < 3u) {
        g.setColour(col::kSeqBlue);
        g.fillRect(amtBar.getRight() + 4.0f + static_cast<float>(stripe) * 6.0f, modBarY, 3.2f, 14.0f);
        ++stripe;
    }

    const juce::Rectangle<float> brandPill(286.0f, kTopY + 205.0f, 84.0f, 20.0f);
    g.setColour(col::kInkBright.withAlpha(0.92f));
    g.drawRoundedRectangle(brandPill, 4.0f, 1.35f);
    g.setFont(FontStore::get(FontRole::SemiCondBold, 11.2f));
    g.drawText("OPENAM", brandPill, juce::Justification::centred, false);

    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::Italic, 10.2f));
    g.drawText("Synth Programmer for", juce::Rectangle<float>(382.0f, kTopY + 193.0f, 146.0f, 13.0f), juce::Justification::centredRight, false);
    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::BoldItalic, 19.0f));
    g.drawText("Prophet VS", juce::Rectangle<float>(382.0f, kTopY + 206.0f, 146.0f, 21.0f), juce::Justification::centredRight, false);
    g.setColour(col::kSeqBlue);
    g.fillRect(384.0f, kTopY + 229.0f, 144.0f, 3.8f);

    const float modBotY = rowY_[3] + 24.0f;
    const float modSplitX = (colX_[2] + colX_[3]) * 0.5f;
    g.setColour(col::kSeqBlue);
    g.fillRect(modSplitX - 1.0f, modBarY + 14.0f, 2.0f, modBotY - (modBarY + 14.0f));
    g.fillRect(colX_[0] - 26.0f, modBotY, (colX_[5] + 26.0f) - (colX_[0] - 26.0f), 2.2f);

    static constexpr const char* kModAmtLabels[6] = {
        "Velocity", "Pressure", "Keyboard", "Filter Env", "Lfo 1", "Lfo 2"
    };
    g.setColour(col::kInkBright);
    size_t mIdx = 0;
    while (mIdx < 6u) {
        g.setFont(FontStore::get(FontRole::SemiBoldItalic, 9.8f));
        g.drawText(kModAmtLabels[mIdx], juce::Rectangle<float>(colX_[mIdx] - 34.0f, modBotY + 3.0f, 68.0f, 13.0f),
                   juce::Justification::centred, false);
        if (mIdx < 4u) {
            g.setFont(FontStore::get(FontRole::BoldItalic, 10.2f));
            g.drawText("-", juce::Rectangle<float>(colX_[mIdx] - 26.0f, rowY_[3] + 8.0f, 12.0f, 12.0f), juce::Justification::centred, false);
            g.drawText("+", juce::Rectangle<float>(colX_[mIdx] + 14.0f, rowY_[3] + 8.0f, 12.0f, 12.0f), juce::Justification::centred, false);
        }
        ++mIdx;
    }

    // 5. Center top button headers & authentic twin-stem electric-blue OLED -> Encoder frame
    const std::array<float, 4> centerCols = { 653.0f, 708.0f, 763.0f, 818.0f };
    g.setFont(FontStore::get(FontRole::CondBoldItalic, 10.2f));
    g.setColour(col::kInkBright);
    g.drawText("2ND L", juce::Rectangle<float>(centerCols[0] - 22.0f, hdrTopY, 44.0f, hdrH), juce::Justification::centred, false);

    const juce::Rectangle<float> arpHdr(centerCols[1] - 19.0f, hdrTopY, 38.0f, hdrH);
    g.setColour(col::kSeqBlue);
    g.fillRect(arpHdr);
    g.setColour(col::kInkBright);
    g.drawText("ARP", arpHdr, juce::Justification::centred, false);

    g.drawText("PEEK", juce::Rectangle<float>(centerCols[2] - 20.0f, hdrTopY, 40.0f, hdrH - 2.0f), juce::Justification::centred, false);
    g.setColour(col::kSeqBlue);
    g.fillRect(centerCols[2] - 16.0f, hdrTopY + hdrH - 1.8f, 32.0f, 1.8f);

    g.setColour(col::kInkBright);
    g.drawText("2ND R", juce::Rectangle<float>(centerCols[3] - 22.0f, hdrTopY, 44.0f, hdrH), juce::Justification::centred, false);

    const float frameL = oledRect_.getX() - 9.0f;
    const float frameR = oledRect_.getRight() + 9.0f;
    const float frameTop = oledRect_.getY() - 9.0f;
    const float frameMidY = oledRect_.getBottom() + 10.0f;
    const float encStopY = rowY_[3] - 23.0f;
    const float centerMidX = oledRect_.getCentreX();
    const float stemL = centerMidX - 6.5f;
    const float stemR = centerMidX + 4.3f;
    g.setColour(col::kSeqBlue);
    g.fillRect(frameL, frameTop, 88.0f, 2.2f);
    g.fillRect(frameL, frameTop, 2.2f, encStopY - frameTop);
    g.fillRect(frameR - 88.0f, frameTop, 88.0f, 2.2f);
    g.fillRect(frameR - 2.2f, frameTop, 2.2f, encStopY - frameTop);
    g.fillRect(frameL + 8.0f, frameMidY, (stemL + 2.2f) - (frameL + 8.0f), 2.2f);
    g.fillRect(stemL, frameMidY, 2.2f, encStopY - frameMidY);
    g.fillRect(stemR, frameMidY, (frameR - 8.0f) - stemR, 2.2f);
    g.fillRect(stemR, frameMidY, 2.2f, encStopY - frameMidY);

    // 6. Right Half: FILTER + FILTER ENV (Rows 0..1) and CHORUS + AMP ENV (Rows 2..3)
    drawBlueSectionBar(g, { colX_[7] - 26.0f, hdrTopY, (colX_[8] + 26.0f) - (colX_[7] - 26.0f), hdrH }, "FILTER");
    drawBlueSectionBar(g, { colX_[9] - 26.0f, hdrTopY, (colX_[12] + 26.0f) - (colX_[9] - 26.0f), hdrH }, "FILTER ENV");

    const float envMidX = (colX_[10] + colX_[11]) * 0.5f;
    const float filEnvBotY = rowY_[1] + 28.0f;
    g.setColour(col::kSeqBlue);
    g.fillRect(envMidX - 1.0f, hdrTopY + hdrH, 2.0f, (rowY_[0] + 22.0f) - (hdrTopY + hdrH));
    g.fillRect(envMidX - 1.0f, rowY_[1] - 10.0f, 2.0f, filEnvBotY - (rowY_[1] - 10.0f));
    g.fillRect(colX_[8] - 16.0f, filEnvBotY, (colX_[12] + 26.0f) - (colX_[8] - 16.0f), 2.2f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 10.0f));
    g.drawText("Cutoff",   juce::Rectangle<float>(colX_[7] - 28.0f, rowY_[0] + 22.0f, 56.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Reso",     juce::Rectangle<float>(colX_[8] - 28.0f, rowY_[0] + 22.0f, 56.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("0",        juce::Rectangle<float>(colX_[8] - 14.0f, rowY_[1] - 38.0f, 28.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("Env Amnt", juce::Rectangle<float>(colX_[7] - 32.0f, rowY_[1] + 21.0f, 64.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Rate",     juce::Rectangle<float>(envMidX - 24.0f, rowY_[0] + 22.0f, 48.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Level",    juce::Rectangle<float>(envMidX - 24.0f, rowY_[0] + 36.0f, 48.0f, 13.0f), juce::Justification::centred, false);

    size_t stg = 0;
    while (stg < 4u) {
        g.drawText(juce::String(static_cast<int>(stg + 1)),
                   juce::Rectangle<float>(colX_[9u + stg] - 14.0f, rowY_[0] + 29.0f, 28.0f, 13.0f),
                   juce::Justification::centred, false);
        ++stg;
    }

    const float lowerHdrY = rowY_[1] + 38.0f;
    drawBlueSectionBar(g, { colX_[7] - 26.0f, lowerHdrY, (colX_[8] + 26.0f) - (colX_[7] - 26.0f), hdrH }, "CHORUS");
    drawBlueSectionBar(g, { colX_[9] - 26.0f, lowerHdrY, (colX_[12] + 26.0f) - (colX_[9] - 26.0f), hdrH }, "AMP ENV");

    // Hardware-exact stepped blue baseline: runs under Amp Level 0..2 at ampEnvBotY, then steps down 17 px at envMidX to underline Link Program
    const float ampEnvBotY = rowY_[3] + 24.0f;
    const float linkBotY = ampEnvBotY + 17.0f;
    g.setColour(col::kSeqBlue);
    g.fillRect(envMidX - 1.0f, lowerHdrY + hdrH, 2.0f, (rowY_[2] + 22.0f) - (lowerHdrY + hdrH));
    g.fillRect(colX_[8] - 16.0f, ampEnvBotY, (envMidX + 1.0f) - (colX_[8] - 16.0f), 2.2f);
    g.fillRect(envMidX - 1.0f, rowY_[3] - 10.0f, 2.0f, (linkBotY + 2.2f) - (rowY_[3] - 10.0f));
    g.fillRect(envMidX - 1.0f, linkBotY, (colX_[11] + 28.0f) - (envMidX - 1.0f), 2.2f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 10.0f));
    g.drawText("Rate",  juce::Rectangle<float>(colX_[7] - 28.0f, rowY_[2] + 22.0f, 56.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Depth", juce::Rectangle<float>(colX_[8] - 28.0f, rowY_[2] + 22.0f, 56.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("0",     juce::Rectangle<float>(colX_[8] - 14.0f, rowY_[3] - 38.0f, 28.0f, 12.0f), juce::Justification::centred, false);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 9.3f));
    g.drawText("ENVs Loop / Repeat", juce::Rectangle<float>(colX_[7] - 46.0f, rowY_[3] + 23.0f, 96.0f, 13.0f), juce::Justification::centred, false);

    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 10.0f));
    g.drawText("Rate",  juce::Rectangle<float>(envMidX - 24.0f, rowY_[2] + 22.0f, 48.0f, 13.0f), juce::Justification::centred, false);
    g.drawText("Level", juce::Rectangle<float>(envMidX - 24.0f, rowY_[2] + 36.0f, 48.0f, 13.0f), juce::Justification::centred, false);

    stg = 0;
    while (stg < 4u) {
        g.drawText(juce::String(static_cast<int>(stg + 1)),
                   juce::Rectangle<float>(colX_[9u + stg] - 14.0f, rowY_[2] + 29.0f, 28.0f, 13.0f),
                   juce::Justification::centred, false);
        ++stg;
    }

    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 9.6f));
    g.drawText("Volume",  juce::Rectangle<float>(colX_[12] - 34.0f, rowY_[3] + 21.0f, 68.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("Keymode", juce::Rectangle<float>(colX_[12] - 34.0f, rowY_[3] + 31.0f, 68.0f, 11.0f), juce::Justification::centred, false);

    g.setColour(juce::Colour(0xFF090B0E));
    g.drawRoundedRectangle(chassisRect_.reduced(0.5f), 2.5f, 1.1f);
}

void ProphetVsProgrammer::paintDynamic(juce::Graphics& g,
                                       const OpenAmProphetVsProcessor::UiSnapshot& snap,
                                       int hoverPot,
                                       int dragPot,
                                       int hoverBtn,
                                       int heldBtn,
                                       int hoverEnc,
                                       int dragEnc,
                                       int hoverOledCol) const {
    // 1. Dynamic 2ND L & 2ND R secondary silkscreen legends (cool grey when inactive, glowing aqua when layer active)
    juce::Colour secLeftCol(0xFF8C97A6);
    if (secondLeft_)
        secLeftCol = col::kLcdLitCenter;
    juce::Colour secRightCol(0xFF8C97A6);
    if (secondRight_)
        secRightCol = col::kLcdLitCenter;

    g.setColour(secLeftCol);
    g.setFont(FontStore::get(FontRole::Italic, 8.8f));
    const float mixAxisX = (colX_[0] + colX_[1]) * 0.5f;
    g.drawText("X",         juce::Rectangle<float>(mixAxisX - 10.0f, rowY_[0] + 10.0f, 20.0f, 11.0f), juce::Justification::centred, false);
    g.drawLine(mixAxisX, rowY_[0] + 22.0f, mixAxisX, rowY_[0] + 32.0f, 0.85f);
    g.drawText("Mix Level", juce::Rectangle<float>(mixAxisX - 28.0f, rowY_[0] + 33.0f, 56.0f, 12.0f), juce::Justification::centred, false);
    g.drawLine(mixAxisX, rowY_[0] + 46.0f, mixAxisX, rowY_[0] + 56.0f, 0.85f);
    g.drawText("Y",         juce::Rectangle<float>(mixAxisX - 10.0f, rowY_[0] + 57.0f, 20.0f, 11.0f), juce::Justification::centred, false);

    size_t pt = 0;
    while (pt < 5u) {
        g.drawText(juce::String(static_cast<int>(pt)),
                   juce::Rectangle<float>(colX_[pt] - 12.0f, rowY_[0] + 33.0f, 24.0f, 12.0f),
                   juce::Justification::centred, false);
        ++pt;
    }

    const float mixRateY = rowY_[3] - 32.0f;
    g.drawText("Mix Rate", juce::Rectangle<float>((colX_[0] + colX_[1]) * 0.5f - 26.0f, mixRateY, 52.0f, 12.0f),
               juce::Justification::centred, false);
    size_t mr = 0;
    while (mr < 4u) {
        g.drawText(juce::String(static_cast<int>(mr + 1)),
                   juce::Rectangle<float>(colX_[1u + mr] + 6.0f, mixRateY, 18.0f, 12.0f),
                   juce::Justification::centred, false);
        ++mr;
    }

    g.setColour(secRightCol);
    const float panMidX = (colX_[7] + colX_[8]) * 0.5f;
    g.drawText("Voice Pan", juce::Rectangle<float>(panMidX - 28.0f, rowY_[0] + 36.0f, 56.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("1", juce::Rectangle<float>(colX_[7] + 13.0f, rowY_[0] + 11.0f, 14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("2", juce::Rectangle<float>(colX_[8] - 27.0f, rowY_[0] + 11.0f, 14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("3", juce::Rectangle<float>(colX_[7] + 13.0f, rowY_[1] + 9.0f,  14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("4", juce::Rectangle<float>(colX_[8] - 27.0f, rowY_[1] + 9.0f,  14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("5", juce::Rectangle<float>(colX_[7] + 13.0f, rowY_[2] + 11.0f, 14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("6", juce::Rectangle<float>(colX_[8] - 27.0f, rowY_[2] + 11.0f, 14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("7", juce::Rectangle<float>(colX_[7] + 13.0f, rowY_[3] + 10.0f, 14.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("8", juce::Rectangle<float>(colX_[8] - 27.0f, rowY_[3] + 10.0f, 14.0f, 11.0f), juce::Justification::centred, false);

    const float nameMidX = (colX_[9] + colX_[10]) * 0.5f;
    g.drawText("Name 1 - 4", juce::Rectangle<float>(nameMidX - 28.0f, rowY_[0] + 22.0f, 56.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("Name 5 - 8", juce::Rectangle<float>(nameMidX - 28.0f, rowY_[0] + 36.0f, 56.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("Link Program", juce::Rectangle<float>(colX_[11] - 34.0f, rowY_[3] + 25.0f, 74.0f, 12.0f), juce::Justification::centred, false);

    // 2. All 45 Hardware Rotary Pots
    size_t pIdx = 0;
    while (pIdx < pots_.size()) {
        const auto& pot = pots_[pIdx];
        const bool secOn = isPotSecondaryActive(pot);
        const bool hovered = (static_cast<int>(pIdx) == hoverPot);
        const bool dragging = (static_cast<int>(pIdx) == dragPot);
        float norm01 = 0.0f;
        bool bipolar = false;
        if (isPotNameCharActive(pot)) {
            const uint8_t enc = snap.editRam[static_cast<size_t>(0x4E + pot.nameCharIdx)] & 31u;
            norm01 = static_cast<float>(enc) / 31.0f;
        }
        if (!isPotNameCharActive(pot)) {
            const auto pid = activeParamForPot(pot);
            const auto& s = pvsparams::spec(pid);
            norm01 = pvsparams::paramToNorm(s, snap.getParamValue(pid));
            bipolar = s.bipolar;
        }

        const float radius = 15.8f;
        const auto center = pot.center;
        const float clamped = std::clamp(norm01, 0.0f, 1.0f);
        const float startAng = -2.3561945f;
        const float endAng   =  2.3561945f;
        const float angle    = startAng + clamped * (endAng - startAng);

        g.setColour(juce::Colours::black.withAlpha(0.50f));
        g.fillEllipse(center.x - radius + 2.0f, center.y - radius + 3.0f, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colours::black.withAlpha(0.22f));
        g.fillEllipse(center.x - radius + 3.6f, center.y - radius + 5.0f, radius * 2.0f, radius * 2.0f);

        juce::ColourGradient skirt(juce::Colour(0xFF2D3138), center.x - radius * 0.7f, center.y - radius * 0.7f,
                                   juce::Colour(0xFF090B0E), center.x + radius * 0.8f, center.y + radius * 0.8f, false);
        g.setGradientFill(skirt);
        g.fillEllipse(center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f);

        int fl = 0;
        while (fl < 14) {
            const float a = angle + static_cast<float>(fl) * (juce::MathConstants<float>::twoPi / 14.0f);
            const float sx = std::sin(a);
            const float cy = -std::cos(a);
            const float lit = std::max(0.0f, -(sx * kLightX + cy * kLightY));
            g.setColour(juce::Colours::white.withAlpha(0.03f + lit * 0.12f));
            g.drawLine(center.x + sx * (radius * 0.76f), center.y + cy * (radius * 0.76f),
                       center.x + sx * (radius * 0.97f), center.y + cy * (radius * 0.97f), 1.0f);
            ++fl;
        }

        const float capR = radius * 0.73f;
        if (pot.blueCap) {
            juce::ColourGradient blueTop(juce::Colour(0xFF44A6FA), center.x - capR * 0.65f, center.y - capR * 0.65f,
                                         juce::Colour(0xFF1563AE), center.x + capR * 0.75f, center.y + capR * 0.75f, false);
            g.setGradientFill(blueTop);
            g.fillEllipse(center.x - capR, center.y - capR, capR * 2.0f, capR * 2.0f);
        }
        if (!pot.blueCap) {
            juce::ColourGradient blkTop(juce::Colour(0xFF414751), center.x - capR * 0.65f, center.y - capR * 0.65f,
                                        juce::Colour(0xFF16191E), center.x + capR * 0.75f, center.y + capR * 0.75f, false);
            g.setGradientFill(blkTop);
            g.fillEllipse(center.x - capR, center.y - capR, capR * 2.0f, capR * 2.0f);
        }
        g.setColour(juce::Colours::white.withAlpha(pot.blueCap ? 0.34f : 0.24f));
        g.drawEllipse(center.x - capR, center.y - capR, capR * 2.0f, capR * 2.0f, 0.85f);

        if (bipolar) {
            g.setColour(col::kInkMuted.withAlpha(0.55f));
            g.drawLine(center.x, center.y - radius - 1.5f, center.x, center.y - radius - 4.2f, 1.0f);
        }

        const float px = std::sin(angle);
        const float py = -std::cos(angle);
        if (pot.blueCap) {
            g.setColour(juce::Colours::white.withAlpha(0.26f));
            g.drawLine(center.x + px * (capR * 0.12f) + 0.5f, center.y + py * (capR * 0.12f) + 0.5f,
                       center.x + px * (capR * 0.98f) + 0.5f, center.y + py * (capR * 0.98f) + 0.5f, 2.2f);
            g.setColour(juce::Colour(dragging ? 0xFF041418u : 0xFF0B1017u));
            g.drawLine(center.x + px * (capR * 0.10f), center.y + py * (capR * 0.10f),
                       center.x + px * (capR * 0.99f), center.y + py * (capR * 0.99f), 2.3f);
        }
        if (!pot.blueCap) {
            g.setColour(dragging ? col::kLcdLitCenter : col::kInkBright);
            g.drawLine(center.x + px * (capR * 0.18f),
                       center.y + py * (capR * 0.18f),
                       center.x + px * (radius * 0.95f),
                       center.y + py * (radius * 0.95f),
                       1.95f);
        }

        if (secOn || hovered || dragging) {
            juce::Colour ringCol = col::kLcdLitCenter;
            float ringAlpha = 0.36f;
            if (hovered) {
                ringCol = col::kSeqBlueLit;
                ringAlpha = 0.62f;
            }
            if (dragging) {
                ringCol = col::kLcdLitCenter;
                ringAlpha = 0.80f;
            }
            g.setColour(ringCol.withAlpha(ringAlpha));
            g.drawEllipse(center.x - radius - 1.3f, center.y - radius - 1.3f,
                          (radius + 1.3f) * 2.0f, (radius + 1.3f) * 2.0f, 1.15f);
        }
        ++pIdx;
    }

    // 3. All 7 Hardware Pushbuttons
    size_t bIdx = 0;
    while (bIdx < buttons_.size()) {
        const auto& btn = buttons_[bIdx];
        const bool hovered = (static_cast<int>(bIdx) == hoverBtn);
        const bool pressed = (static_cast<int>(bIdx) == heldBtn);
        bool ledOn = false;
        if (mode_ == Mode::Mod && bIdx < 4u) {
            pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
            if (modDestinationAtColumn(static_cast<int>(bIdx), destId))
                ledOn = snap.getParamValue(destId) != 0;
        }
        if (!(mode_ == Mode::Mod && bIdx < 4u)) {
            if (btn.kind == ButtonKind::SecondLeft)  ledOn = secondLeft_;
            if (btn.kind == ButtonKind::Arp)         ledOn = (mode_ == Mode::Arp);
            if (btn.kind == ButtonKind::Peek)        ledOn = peekActive_;
            if (btn.kind == ButtonKind::SecondRight) ledOn = secondRight_;
            if (btn.kind == ButtonKind::Prefs)       ledOn = (mode_ == Mode::Prefs);
            if (btn.kind == ButtonKind::Program)     ledOn = (mode_ == Mode::Program);
            if (btn.kind == ButtonKind::Mod)         ledOn = (mode_ == Mode::Mod);
        }

        const float shift = pressed ? 1.1f : 0.0f;
        const auto r = btn.rect.translated(shift * 0.5f, shift);

        g.setColour(juce::Colour(0xD8060709));
        g.fillRoundedRectangle(btn.rect.expanded(1.0f), 2.2f);
        if (!pressed) {
            g.setColour(juce::Colours::black.withAlpha(0.52f));
            g.fillRoundedRectangle(btn.rect.translated(1.6f, 2.2f), 2.2f);
        }

        juce::Colour topCol = btn.blueCap ? col::kSeqBlue : col::kCapBlackTop;
        juce::Colour litCol(0xFF3E434B);
        if (btn.blueCap)
            litCol = col::kSeqBlueLit;
        const juce::Colour skirtCol = btn.blueCap ? col::kSeqBlueDark : col::kCapBlackSkirt;
        if (hovered)
            topCol = topCol.brighter(0.14f);

        juce::ColourGradient bodyG(litCol, r.getX(), r.getY(), skirtCol, r.getRight(), r.getBottom(), false);
        g.setGradientFill(bodyG);
        g.fillRoundedRectangle(r, 2.0f);

        const auto inner = r.reduced(1.8f, 1.8f);
        const float stepY = inner.getY() + inner.getHeight() * 0.34f;
        g.setColour(topCol.darker(0.12f));
        g.fillRoundedRectangle(inner.getX(), inner.getY(), inner.getWidth(), stepY - inner.getY(), 1.2f);

        juce::ColourGradient lowerG(topCol.brighter(0.08f), inner.getX(), stepY,
                                    topCol.darker(0.22f), inner.getRight(), inner.getBottom(), false);
        g.setGradientFill(lowerG);
        g.fillRoundedRectangle(inner.getX(), stepY + 0.6f, inner.getWidth(), inner.getBottom() - stepY - 0.6f, 1.2f);

        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.drawLine(inner.getX() + 0.5f, stepY, inner.getRight() - 0.5f, stepY, 0.8f);
        g.setColour(juce::Colours::white.withAlpha(hovered ? 0.34f : 0.20f));
        g.drawLine(r.getX() + 1.5f, r.getY() + 0.8f, r.getRight() - 1.5f, r.getY() + 0.8f, 0.85f);

        if (btn.hasLed || ledOn) {
            const juce::Point<float> ledPos(r.getCentreX(), (inner.getY() + stepY) * 0.5f);
            if (!btn.blueCap)
                drawRubyLedDome(g, ledPos, 2.75f, ledOn);
            if (btn.blueCap) {
                const float lr = 2.75f;
                g.setColour(juce::Colour(0xFF0A1D2E));
                g.fillEllipse(ledPos.x - lr - 0.8f, ledPos.y - lr - 0.8f, (lr + 0.8f) * 2.0f, (lr + 0.8f) * 2.0f);
                if (ledOn) {
                    g.setColour(col::kLcdLitCenter.withAlpha(0.42f));
                    g.fillEllipse(ledPos.x - lr * 2.2f, ledPos.y - lr * 2.2f, lr * 4.4f, lr * 4.4f);
                }
                const juce::Colour coreTop(ledOn ? 0xFFE6FFFFu : 0xFF8CC4DEu);
                const juce::Colour coreBot(ledOn ? 0xFF4CD6EEu : 0xFF28536Bu);
                juce::ColourGradient dome(coreTop, ledPos.x - lr * 0.4f, ledPos.y - lr * 0.5f,
                                          coreBot, ledPos.x + lr * 0.7f, ledPos.y + lr * 0.7f, true);
                g.setGradientFill(dome);
                g.fillEllipse(ledPos.x - lr, ledPos.y - lr, lr * 2.0f, lr * 2.0f);
                g.setColour(juce::Colours::white.withAlpha(ledOn ? 0.85f : 0.45f));
                g.fillEllipse(ledPos.x - lr * 0.45f, ledPos.y - lr * 0.55f, lr * 0.65f, lr * 0.50f);
            }
        }
        ++bIdx;
    }

    // 4. Central 16x2 Character OLED Display
    {
        const auto r = oledRect_;
        g.setColour(juce::Colour(0xFF040507));
        g.fillRoundedRectangle(r.expanded(2.5f), 2.5f);
        g.setColour(juce::Colour(0xFF070B10));
        g.fillRoundedRectangle(r, 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawLine(r.getX() - 1.5f, r.getBottom() + 2.0f, r.getRight() + 1.5f, r.getBottom() + 2.0f, 0.85f);

        if (hoverOledCol >= 0 && hoverOledCol < 4) {
            const float colW = r.getWidth() * 0.25f;
            g.setColour(col::kSeqBlueLit.withAlpha(0.14f));
            g.fillRect(r.getX() + static_cast<float>(hoverOledCol) * colW, r.getY() + 2.0f, colW, r.getHeight() - 4.0f);
        }

        std::array<char, 17> line0{};
        std::array<char, 17> line1{};
        formatOledLines(snap, line0, line1);

        const std::array<uint8_t, 64> emptyCgram{};
        const float padX = 9.0f;
        const float padY = 10.0f;
        const float cellW = (r.getWidth() - padX * 2.0f) / 16.0f;
        const float cellH = (r.getHeight() - padY * 2.0f) * 0.5f;
        const float dotW = std::max(1.0f, (cellW - 2.0f) / 5.0f);
        const float dotH = std::max(1.2f, (cellH - 4.0f) / 7.0f);
        const juce::Colour litOled(0xFFA6F8FF);
        const juce::Colour glowOled(0x3664E2F5);
        const juce::Colour dimGrid(0x12304452);

        int row = 0;
        while (row < 2) {
            const auto& line = (row == 0) ? line0 : line1;
            int colIdx = 0;
            while (colIdx < 16) {
                const uint8_t ch = static_cast<uint8_t>(line[static_cast<size_t>(colIdx)]);
                const uint8_t* glyph = hd44780Glyph5x7(ch, emptyCgram);
                const float cx = r.getX() + padX + static_cast<float>(colIdx) * cellW;
                const float cy = r.getY() + padY + static_cast<float>(row) * cellH;
                int gy = 0;
                while (gy < 7) {
                    const uint8_t bits = glyph[gy];
                    int gx = 0;
                    while (gx < 5) {
                        const bool set = ((bits >> (4 - gx)) & 1u) != 0u;
                        const float px = cx + static_cast<float>(gx) * dotW;
                        const float py = cy + static_cast<float>(gy) * dotH;
                        if (set) {
                            g.setColour(glowOled);
                            g.fillRect(px - 0.5f, py - 0.5f, dotW + 1.0f, dotH + 1.0f);
                            g.setColour(litOled);
                            g.fillRect(px, py, dotW * 0.88f, dotH * 0.86f);
                        }
                        if (!set) {
                            g.setColour(dimGrid);
                            g.fillRect(px, py, dotW * 0.72f, dotH * 0.72f);
                        }
                        ++gx;
                    }
                    ++gy;
                }
                ++colIdx;
            }
            ++row;
        }

        juce::Path glass;
        glass.startNewSubPath(r.getX(), r.getY());
        glass.lineTo(r.getX() + r.getWidth() * 0.48f, r.getY());
        glass.lineTo(r.getX() + r.getWidth() * 0.20f, r.getBottom());
        glass.lineTo(r.getX(), r.getBottom());
        glass.closeSubPath();
        g.setColour(juce::Colours::white.withAlpha(0.045f));
        g.fillPath(glass);
    }

    // 5. 4 Matte-Black Endless Rotary Encoders
    const auto bindings = currentEncoderBindings(snap);
    size_t eIdx = 0;
    while (eIdx < kEncoderCount) {
        const auto r = encoderRects_[eIdx];
        const float angleRad = encoderAngles_[eIdx];
        const bool active = bindings[eIdx].action != EncoderBinding::Action::None;
        const bool hovered = (static_cast<int>(eIdx) == hoverEnc);
        const bool dragging = (static_cast<int>(eIdx) == dragEnc);

        const auto c = r.getCentre();
        const float radius = r.getWidth() * 0.5f;

        g.setColour(juce::Colours::black.withAlpha(0.54f));
        g.fillEllipse(c.x - radius + 2.0f, c.y - radius + 3.0f, radius * 2.0f, radius * 2.0f);

        juce::ColourGradient barrel(juce::Colour(0xFF333840), c.x - radius * 0.7f, c.y - radius * 0.7f,
                                    juce::Colour(0xFF0C0E12), c.x + radius * 0.8f, c.y + radius * 0.8f, false);
        g.setGradientFill(barrel);
        g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);

        int k = 0;
        while (k < 20) {
            const float a = angleRad + static_cast<float>(k) * (juce::MathConstants<float>::twoPi / 20.0f);
            const float sx = std::sin(a);
            const float cy = -std::cos(a);
            const float lit = std::max(0.0f, -(sx * kLightX + cy * kLightY));
            g.setColour(juce::Colours::white.withAlpha(0.04f + lit * 0.14f));
            g.drawLine(c.x + sx * (radius * 0.78f), c.y + cy * (radius * 0.78f),
                       c.x + sx * (radius * 0.98f), c.y + cy * (radius * 0.98f), 1.0f);
            ++k;
        }

        const float capR = radius * 0.76f;
        juce::ColourGradient topFace(juce::Colour(0xFF353B45), c.x - capR * 0.65f, c.y - capR * 0.65f,
                                     juce::Colour(0xFF171B21), c.x + capR * 0.75f, c.y + capR * 0.75f, false);
        g.setGradientFill(topFace);
        g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.drawEllipse(c.x - capR - 0.8f, c.y - capR - 0.8f, (capR + 0.8f) * 2.0f, (capR + 0.8f) * 2.0f, 1.0f);
        g.setColour(juce::Colours::white.withAlpha(active ? 0.24f : 0.14f));
        g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 0.85f);

        if (hovered || dragging) {
            const juce::Colour colRing = dragging ? col::kLcdLitCenter : col::kSeqBlueLit;
            g.setColour(colRing.withAlpha(dragging ? 0.82f : 0.62f));
            g.drawEllipse(c.x - radius - 1.2f, c.y - radius - 1.2f,
                          (radius + 1.2f) * 2.0f, (radius + 1.2f) * 2.0f, 1.25f);
        }
        ++eIdx;
    }
}

} // namespace pvsui
