#include "ProphetVsPanel.h"
#include "Hd44780Font5x7.h"
#include <algorithm>
#include <cmath>

namespace pvsui {

namespace {

// Authentic 7-segment bitmasks: bit0=a, bit1=b, bit2=c, bit3=d, bit4=e, bit5=f, bit6=g.
constexpr uint8_t kSeg7Mask[10] = {
    0x3Fu, // 0
    0x06u, // 1
    0x5Bu, // 2
    0x4Fu, // 3
    0x66u, // 4
    0x6Du, // 5
    0x7Du, // 6
    0x07u, // 7
    0x7Fu, // 8
    0x6Fu  // 9
};

// Authentic asymmetrical black-key horizontal offsets per pitch class (from OpenAM-SP).
constexpr float kBlackKeyShift[12] = {
    0.0f, -0.14f, 0.0f,  0.14f, 0.0f,
    0.0f, -0.16f, 0.0f,  0.00f, 0.0f,  0.16f, 0.0f
};

// 25-key 1:1 QWERTY map (C3..C5, MIDI 48..72; comma intentionally omitted to avoid duplicate C4).
struct QwertyKeyEntry {
    int keyCode;
    int midiNote;
};

constexpr QwertyKeyEntry kQwertyMap[25] = {
    { 'Z', 48 }, { 'S', 49 }, { 'X', 50 }, { 'D', 51 }, { 'C', 52 },
    { 'V', 53 }, { 'G', 54 }, { 'B', 55 }, { 'H', 56 }, { 'N', 57 },
    { 'J', 58 }, { 'M', 59 },
    { 'Q', 60 }, { '2', 61 }, { 'W', 62 }, { '3', 63 }, { 'E', 64 },
    { 'R', 65 }, { '5', 66 }, { 'T', 67 }, { '6', 68 }, { 'Y', 69 },
    { '7', 70 }, { 'U', 71 }, { 'I', 72 }
};

// 28 exact intersection dots on the 1986 Prophet VS 7x7 Modulation/Control Routing chart.
// Columns: 0=Freq, 1=Filter, 2=Mix, 3=LFO, 4=Amp, 5=Pan, 6=Chorus.
constexpr bool kRoutingDotExists[7][7] = {
    { true,  true,  true,  true,  false, true,  false }, // LFO 1 (5)
    { true,  true,  true,  true,  false, true,  false }, // LFO 2 (5)
    { true,  true,  true,  true,  true,  true,  true  }, // Pressure (7)
    { false, true,  true,  false, true,  true,  false }, // Velocity (4)
    { false, true,  true,  false, false, true,  false }, // Keyboard (3)
    { true,  false, false, false, false, true,  false }, // Filter Env (2)
    { false, false, false, true,  false, false, true  }  // Mod Wheel (2)
};

constexpr int kTopActionCount = 11;
// Indices for right-side studio utility bar buttons.
enum TopAction : int {
    ActLoadRom = 0,
    ActImportSyx,
    ActSaveSyx,
    ActDacMode,
    ActVector,
    ActAbA,
    ActAbB,
    ActUndo,
    ActRedo,
    ActSettings,
    ActPanic
};

uint64_t hashVisualSnapshot(const OpenAmProphetVsProcessor::UiSnapshot& s,
                            bool expanded, bool deterministic, uint64_t progHash) noexcept {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(progHash);
    mix(static_cast<uint64_t>(s.romLoaded ? 1 : 0));
    mix(static_cast<uint64_t>(s.currentProgram));
    mix(static_cast<uint64_t>(s.activeBankIdx));
    mix(static_cast<uint64_t>(s.activeCartBankIdx));
    mix(static_cast<uint64_t>(s.segLeft * 10 + s.segRight));
    mix(static_cast<uint64_t>(s.lcdBacklightOn ? 1 : 0));
    mix(static_cast<uint64_t>(s.lcdCursorOn ? (s.lcdCursorRow * 32 + s.lcdCursorCol + 1) : 0));
    uint64_t ledBits = 0;
    ledBits |= (s.ledSplit ? 1ull : 0ull) << 0u;
    ledBits |= (s.ledDouble ? 1ull : 0ull) << 1u;
    ledBits |= (s.ledWrite ? 1ull : 0ull) << 2u;
    ledBits |= (s.ledChorusL ? 1ull : 0ull) << 3u;
    ledBits |= (s.ledChorusR ? 1ull : 0ull) << 4u;
    ledBits |= (s.ledCart ? 1ull : 0ull) << 5u;
    ledBits |= (s.ledArpHold ? 1ull : 0ull) << 6u;
    ledBits |= (s.ledArpOn ? 1ull : 0ull) << 7u;
    ledBits |= (s.ledCompare ? 1ull : 0ull) << 8u;
    ledBits |= (s.ledWaveform ? 1ull : 0ull) << 9u;
    ledBits |= (s.authenticDac ? 1ull : 0ull) << 10u;
    ledBits |= (expanded ? 1ull : 0ull) << 11u;
    mix(ledBits);
    for (uint8_t c : s.lcdLine0) mix(c);
    for (uint8_t c : s.lcdLine1) mix(c);
    for (uint8_t b : s.editRam) mix(b);
    mix(static_cast<uint64_t>(std::lround(s.joyX * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.joyY * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.pitchWheel * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.modWheel * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.dataSlider * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.masterVol * 1000.0f)));
    mix(static_cast<uint64_t>(std::lround(s.stereoBal * 1000.0f)));
    for (int n = 36; n <= 96; ++n) {
        if (s.heldNotes[static_cast<size_t>(n)])
            mix(static_cast<uint64_t>(n + 1000));
    }
    if (!deterministic) {
        mix(static_cast<uint64_t>(std::lround(s.peakL * 200.0f)));
        mix(static_cast<uint64_t>(std::lround(s.peakR * 200.0f)));
        mix(static_cast<uint64_t>(s.activeVoiceMask));
    }
    return h;
}

bool isBlackPitchClass(int pc) noexcept {
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

suite::AnalogUnisonStrip::Theme makeProphetUnisonTheme() {
    suite::AnalogUnisonStrip::Theme t;
    t.layout = suite::AnalogUnisonStrip::LayoutKind::WideStrip;
    t.controlKind = suite::AnalogUnisonStrip::ControlKind::HorizontalFader;
    t.drawWell = true;
    t.roundLed = true;
    t.cornerRadius = 3.0f;

    t.wellTop = juce::Colour(0xFF1F2227);
    t.wellBot = juce::Colour(0xFF15171B);
    t.wellBorder = col::kSeqBlue.withAlpha(0.58f);
    t.ruleCol = col::kSeqBlue;
    t.headerInk = col::kInkBright;
    t.labelInk = col::kInkMain;
    t.valueInk = col::kLcdLitCenter;

    t.btnOffTop = col::kCapBlackTop;
    t.btnOffBot = col::kCapBlackSkirt;
    t.btnOnTop = col::kCapStoreTop;
    t.btnOnBot = col::kCapStoreSkirt;
    t.analogOnTop = col::kCapTealLit;
    t.analogOnBot = col::kCapTealSkirt;
    t.btnInkDark = juce::Colour(0xFF0E1114);
    t.btnInkLight = col::kInkBright;

    t.ledOff = col::kRubyUnlit;
    t.ledOn = col::kRubyMid;
    t.ledCore = col::kRubyCore;

    t.slotBg = juce::Colour(0xFF08090C);
    t.trackFill = col::kSeqBlueLit;
    t.capTop = juce::Colour(0xFF343840);
    t.capBot = juce::Colour(0xFF131519);
    t.capAccent = col::kChromeLight;
    return t;
}

} // namespace

ProphetVsPanel::ProphetVsPanel(OpenAmProphetVsProcessor& proc)
    : proc_(proc),
      unisonStrip_(proc.apvts(), makeProphetUnisonTheme()) {
    setOpaque(true);
    setWantsKeyboardFocus(true);
    editorExpanded_ = proc_.isEditorExpanded();
    steelTile_ = createSteelGrainTile(256, 0x19860501u);
    buildFaceplateGeometry();
    unisonStrip_.fontProvider = [](float h, bool mono) {
        return FontStore::get(mono ? FontRole::Mono : FontRole::SemiBoldItalic, h);
    };
    unisonStrip_.onParamContextMenu = [this](const juce::String& pid, juce::Component&, const juce::MouseEvent&) {
        openUnifiedParamMenu({ pid }, unisonRect_);
    };
    unisonStrip_.onParamGroupMenu = [this](const std::vector<juce::String>& ids) {
        openUnifiedParamMenu(ids, unisonRect_);
    };
    unisonStrip_.onResetOverride = [this](const char* id) {
        proc_.midiCc().clearOverride(id);
    };
    addAndMakeVisible(unisonStrip_);
    unisonStrip_.syncFromProcessor();
    layoutUnisonStrip();
    snap_ = proc_.getUiSnapshot();
    programmer_.syncProgramOrigin(snap_);
    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
    startTimerHz(30);
}

ProphetVsPanel::~ProphetVsPanel() {
    isDestroying_ = true;
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
    releaseAllPerformanceInputs();
}

void ProphetVsPanel::setDeterministicRenderMode(bool deterministic) noexcept {
    deterministicRender_ = deterministic;
    repaint();
}

void ProphetVsPanel::refreshSnapshot() {
    unisonStrip_.syncFromProcessor();
    const bool learningNow = proc_.midiCc().isLearning();
    if (learningNow != wasLearning_) {
        wasLearning_ = learningNow;
        if (auto* parent = getParentComponent())
            parent->repaint();
    }
    if (snapshotOverrideActive_)
        return;
    snap_ = proc_.getUiSnapshot();
    programmer_.syncProgramOrigin(snap_);
    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
    repaint();
}

void ProphetVsPanel::setSnapshotOverride(const OpenAmProphetVsProcessor::UiSnapshot& snap) {
    snapshotOverrideActive_ = true;
    snap_ = snap;
    programmer_.syncProgramOrigin(snap_);
    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
    repaint();
}

void ProphetVsPanel::setEditorExpanded(bool expanded) {
    if (editorExpanded_ == expanded)
        return;
    // End any active editor drag gesture cleanly before collapsing.
    if (!expanded && (dragEditorSlot_ >= 0 || dragMixPt_ >= 0)) {
        endActiveGestures();
        dragEditorSlot_ = -1;
        dragMixPt_ = -1;
        hoverEditorSlot_ = -1;
    }
    editorExpanded_ = expanded;
    proc_.setEditorExpanded(expanded);
    layoutUnisonStrip();
    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
    if (callbacks_.onEditorExpandedChanged)
        callbacks_.onEditorExpandedChanged(expanded);
    repaint();
}

void ProphetVsPanel::releaseAllPerformanceInputs() {
    unisonStrip_.cancelActiveGesture();
    endActiveGestures();
    if (dragPitchWheel_ || std::abs(snap_.pitchWheel) > 1e-4f) {
        dragPitchWheel_ = false;
        snap_.pitchWheel = 0.0f;
        proc_.uiSetPitchWheel(0.0f);
    }
    dragJoystick_ = false;
    dragBalance_ = false;
    dragMasterVol_ = false;
    dragDataSlider_ = false;
    dragModWheel_ = false;
    dragEditorSlot_ = -1;
    dragMixPt_ = -1;
    dragProgPot_ = -1;
    dragProgEnc_ = -1;
    heldProgBtn_ = -1;

    if (heldSwitchIdx_ >= 0 && heldSwitchIdx_ < static_cast<int>(switches_.size())) {
        proc_.uiSetButtonHeld(switches_[static_cast<size_t>(heldSwitchIdx_)].id, false);
        heldSwitchIdx_ = -1;
    }
    heldPatchStep_ = -1;
    patchStepHoldTicks_ = 0;

    if (mouseMidiNote_ >= 0) {
        proc_.uiNoteOff(mouseMidiNote_);
        snap_.heldNotes[static_cast<size_t>(mouseMidiNote_)] = false;
        mouseMidiNote_ = -1;
    }
    for (size_t i = 0; i < 25; ++i) {
        if (qwertyHeld_[i]) {
            qwertyHeld_[i] = false;
            proc_.uiNoteOff(kQwertyMap[i].midiNote);
            snap_.heldNotes[static_cast<size_t>(kQwertyMap[i].midiNote)] = false;
        }
    }
    if (!isDestroying_)
        repaint();
}

void ProphetVsPanel::setOverlayBlockingQwerty(bool blocked) {
    if (overlayBlockingQwerty_ == blocked)
        return;
    overlayBlockingQwerty_ = blocked;
    if (!blocked)
        return;
    bool changed = false;
    for (size_t i = 0; i < 25; ++i) {
        if (qwertyHeld_[i]) {
            qwertyHeld_[i] = false;
            proc_.uiNoteOff(kQwertyMap[i].midiNote);
            snap_.heldNotes[static_cast<size_t>(kQwertyMap[i].midiNote)] = false;
            changed = true;
        }
    }
    if (changed && !isDestroying_)
        repaint();
}

void ProphetVsPanel::syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn,
                                    juce::ModifierKeys mods) {
    if (!qwertyEnabled_)
        return;
    const bool focusBlocked = overlayBlockingQwerty_
        || (dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        || (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0);
    const bool blockNewNotes = focusBlocked || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
    bool changed = false;
    for (size_t i = 0; i < 25; ++i) {
        const bool down = focusBlocked ? false : isKeyDownFn(kQwertyMap[i].keyCode);
        const int note = kQwertyMap[i].midiNote;
        if (qwertyHeld_[i] && !down) {
            qwertyHeld_[i] = false;
            proc_.uiNoteOff(note);
            snap_.heldNotes[static_cast<size_t>(note)] = false;
            changed = true;
            continue;
        }
        if (!qwertyHeld_[i] && down && !blockNewNotes) {
            qwertyHeld_[i] = true;
            proc_.uiNoteOn(note, 108);
            snap_.heldNotes[static_cast<size_t>(note)] = true;
            changed = true;
        }
    }
    if (changed && !isDestroying_)
        repaint();
}

bool ProphetVsPanel::isQwertyNoteHeldForTesting(int midiNote) const noexcept {
    for (size_t i = 0; i < 25; ++i) {
        if (kQwertyMap[i].midiNote == midiNote)
            return qwertyHeld_[i];
    }
    return false;
}

void ProphetVsPanel::focusLost(FocusChangeType) {
    releaseAllPerformanceInputs();
}

void ProphetVsPanel::timerCallback() {
    if (isDestroying_)
        return;

    // Hold-to-repeat on < / > patch stepper buttons.
    if (heldPatchStep_ >= 0) {
        ++patchStepHoldTicks_;
        if (patchStepHoldTicks_ >= 12 && (patchStepHoldTicks_ % 4) == 0) {
            const int cur = proc_.getCurrentProgram();
            const int next = (heldPatchStep_ == 1) ? ((cur + 1) % 100) : ((cur + 99) % 100);
            proc_.uiSelectProgram(next);
            if (callbacks_.onPatchOrBankChanged)
                callbacks_.onPatchOrBankChanged();
        }
    }

    // Live QWERTY scanning when this window owns focus (or releasing held notes if focus shifted).
    const bool anyHeld = std::any_of(qwertyHeld_.begin(), qwertyHeld_.end(), [](bool h) { return h; });
    if (qwertyEnabled_ && (hasKeyboardFocus(true) || anyHeld)) {
        const bool hasFocus = hasKeyboardFocus(true);
        syncQwertyKeys([hasFocus](int code) { return hasFocus && juce::KeyPress::isKeyCurrentlyDown(code); },
                       juce::ModifierKeys::getCurrentModifiersRealtime());
    }

    unisonStrip_.syncFromProcessor();
    const bool learningNow = proc_.midiCc().isLearning();
    if (learningNow != wasLearning_) {
        wasLearning_ = learningNow;
        if (auto* parent = getParentComponent())
            parent->repaint();
    }
    if (snapshotOverrideActive_)
        return;

    const auto nextSnap = proc_.getUiSnapshot();
    programmer_.syncProgramOrigin(nextSnap);
    const uint64_t nextHash = hashVisualSnapshot(nextSnap, editorExpanded_, deterministicRender_, programmer_.stateHash());
    if (nextHash == lastVisualHash_)
        return;
    snap_ = nextSnap;
    lastVisualHash_ = nextHash;
    repaint();
}

void ProphetVsPanel::buildFaceplateGeometry() {
    chassisRect_ = juce::Rectangle<float>(8.0f, 38.0f, 1424.0f, 1026.0f);
    auto px = [this](float nx) { return chassisRect_.getX() + nx * chassisRect_.getWidth(); };
    auto py = [this](float ny) { return chassisRect_.getY() + ny * chassisRect_.getHeight(); };
    auto pw = [this](float nw) { return nw * chassisRect_.getWidth(); };

    panelFoldY_ = 808.0f;
    upperBlueBar_ = juce::Rectangle<float>(px(0.0223f), 105.5f, pw(0.9568f), 5.5f);
    lowerBlueBar_ = juce::Rectangle<float>(264.0f, 385.5f, 946.5f, 5.5f);
    unisonRect_   = juce::Rectangle<float>(300.0f, 48.0f, 404.0f, 51.0f);

    // Punched-aperture 16x2 EL LCD & inline smoky-red 2-digit 7-segment display.
    lcdRect_  = juce::Rectangle<float>(254.0f, 134.0f, 112.0f, 36.0f);
    seg7Rect_ = juce::Rectangle<float>(552.0f, 300.0f, 48.0f, 32.0f);

    // Left performance & analog controls.
    joystickRect_      = juce::Rectangle<float>(34.0f, 190.0f, 114.0f, 114.0f);
    balanceKnobRect_   = juce::Rectangle<float>(169.0f, 140.0f, 56.0f, 56.0f);
    masterVolKnobRect_ = juce::Rectangle<float>(169.0f, 282.0f, 56.0f, 56.0f);
    dataSliderRect_    = juce::Rectangle<float>(258.0f, 198.0f, 46.0f, 134.0f);

    // Top-row 5-stage Envelope schematic & Far-Right bay (Cartridge Port + 7x7 Routing Matrix).
    envSchematicRect_  = juce::Rectangle<float>(674.0f, 134.0f, 102.0f, 38.0f);
    cartPortRect_      = juce::Rectangle<float>(1244.0f, 131.0f, 128.0f, 34.0f);
    routingMatrixRect_ = juce::Rectangle<float>(1242.0f, 224.0f, 158.0f, 148.0f);

    // Lower folded sheet-steel cheeks, authentic wheel slots, and 61-key black-felt keybed.
    leftCheekRect_  = juce::Rectangle<float>(chassisRect_.getX(), panelFoldY_, 125.0f, chassisRect_.getBottom() - panelFoldY_);
    rightCheekRect_ = juce::Rectangle<float>(1401.0f, panelFoldY_, chassisRect_.getRight() - 1401.0f, chassisRect_.getBottom() - panelFoldY_);
    pitchWheelRect_ = juce::Rectangle<float>(40.0f, 878.0f, 24.0f, 122.0f);
    modWheelRect_   = juce::Rectangle<float>(88.0f, 878.0f, 24.0f, 122.0f);
    keybedRect_     = juce::Rectangle<float>(134.0f, 814.0f, 1266.0f, 244.0f);

    // All 12 electric-blue solid group header bars (exact width of each switch group).
    groupHeaders_.clear();
    const float hdr1Y = 186.0f;
    const float hdr2Y = 283.0f;
    const float hdrH  = 13.0f;
    auto addHdr = [&](const char* title, float nx, float nw, float y) {
        groupHeaders_.push_back({ title, juce::Rectangle<float>(px(nx), y, pw(nw), hdrH) });
    };
    addHdr("OSCILLATOR GROUP", 0.2636f, 0.0551f, hdr1Y);
    addHdr("FILTER",           0.3455f, 0.0544f, hdr1Y);
    addHdr("ENVELOPE GROUP",   0.4281f, 0.0961f, hdr1Y);
    addHdr("LFO GROUP",        0.5503f, 0.0335f, hdr1Y);
    addHdr("MODULATION",       0.6106f, 0.0335f, hdr1Y);
    addHdr("VOICE CONTROL",    0.6888f, 0.0745f, hdr1Y);
    addHdr("CHORUS",           0.7900f, 0.0544f, hdr1Y);

    addHdr("KEYBOARD MODE",    0.3172f, 0.0514f, hdr2Y);
    addHdr("PROGRAM SELECT",   0.4289f, 0.1981f, hdr2Y);
    addHdr("ARPEGGIATOR",      0.6880f, 0.0544f, hdr2Y);
    addHdr("MIDI",             0.7595f, 0.0335f, hdr2Y);
    addHdr("PITCH",            0.8101f, 0.0335f, hdr2Y);

    // Exact all-51 Omron B3J hardware switch matrix (measured from 1986 61-key photo).
    switches_.clear();
    switches_.reserve(kSwitchCount);
    const float swW = 18.2f;
    const float swH = 28.5f;
    const float row0Y = 140.0f;
    const float row1Y = 206.0f;
    const float row2Y = 303.0f;
    auto addSw = [&](pvs::ButtonId id, CapStyle cap, bool hasLed,
                     const char* label, const char* bracket, float nx, float y) {
        switches_.push_back({ id, cap, hasLed, label, bracket, juce::Rectangle<float>(px(nx), y, swW, swH) });
    };

    // Row 0: 3 top selectors with blue right-side T-brackets
    addSw(pvs::ButtonId::SelectOsc, CapStyle::Black, false, "Select", "A\nB\nC\nD",          0.2636f, row0Y);
    addSw(pvs::ButtonId::SelectEnv, CapStyle::Black, false, "Select", "Mix\nFilter\nAmp",    0.4281f, row0Y);
    addSw(pvs::ButtonId::SelectLfo, CapStyle::Black, false, "Select", "1\n2",                0.5503f, row0Y);

    // Row 1: 23 black caps (2 RED LEDs on Chorus Left/Right)
    addSw(pvs::ButtonId::Enter,         CapStyle::Black, false, "Enter",            "", 0.2256f, row1Y);
    addSw(pvs::ButtonId::OscWave,       CapStyle::Black, false, "Wave #",           "", 0.2636f, row1Y);
    addSw(pvs::ButtonId::OscCoarse,     CapStyle::Black, false, "Coarse\nFreq",     "", 0.2844f, row1Y);
    addSw(pvs::ButtonId::OscFine,       CapStyle::Black, false, "Fine\nFreq",       "", 0.3060f, row1Y);
    addSw(pvs::ButtonId::FilterCutoff,  CapStyle::Black, false, "Cutoff",           "", 0.3455f, row1Y);
    addSw(pvs::ButtonId::FilterRes,     CapStyle::Black, false, "Reso-\nnance",     "", 0.3663f, row1Y);
    addSw(pvs::ButtonId::FilterEnvAmt,  CapStyle::Black, false, "Env\nAmount",      "", 0.3872f, row1Y);
    addSw(pvs::ButtonId::EnvPoint,      CapStyle::Black, false, "Point\nSelect",    "", 0.4281f, row1Y);
    addSw(pvs::ButtonId::EnvRate,       CapStyle::Black, false, "Rate",             "", 0.4490f, row1Y);
    addSw(pvs::ButtonId::EnvLevel,      CapStyle::Black, false, "Level",            "", 0.4698f, row1Y);
    addSw(pvs::ButtonId::EnvLoop,       CapStyle::Black, false, "Loop",             "", 0.4907f, row1Y);
    addSw(pvs::ButtonId::EnvRepeat,     CapStyle::Black, false, "Repeat",           "", 0.5115f, row1Y);
    addSw(pvs::ButtonId::LfoShape,      CapStyle::Black, false, "Shape",            "", 0.5503f, row1Y);
    addSw(pvs::ButtonId::LfoRate,       CapStyle::Black, false, "Rate",             "", 0.5711f, row1Y);
    addSw(pvs::ButtonId::ModSource,     CapStyle::Black, false, "Source\nSelect",   "", 0.6106f, row1Y);
    addSw(pvs::ButtonId::ModDest,       CapStyle::Black, false, "Dest\nSelect",     "", 0.6314f, row1Y);
    addSw(pvs::ButtonId::Unison,        CapStyle::Black, false, "Unison/\nDetune",  "", 0.6888f, row1Y);
    addSw(pvs::ButtonId::Glide,         CapStyle::Black, false, "Glide",            "", 0.7096f, row1Y);
    addSw(pvs::ButtonId::VoicePan,      CapStyle::Black, false, "Voice\nPan",       "", 0.7305f, row1Y);
    addSw(pvs::ButtonId::ProgramVol,    CapStyle::Black, false, "Program\nVolume",  "", 0.7513f, row1Y);
    addSw(pvs::ButtonId::ChorusLeft,    CapStyle::Black, true,  "Left",             "", 0.7900f, row1Y);
    addSw(pvs::ButtonId::ChorusRight,   CapStyle::Black, true,  "Right",            "", 0.8109f, row1Y);
    addSw(pvs::ButtonId::ChorusRateDep, CapStyle::Black, false, "Rate/\nDepth",     "", 0.8317f, row1Y);

    // Row 2: 25 caps (13 black [5 RED LEDs], 1 vermilion Store [RED LED], 10 pine-teal 0..9, 1 pine-teal Cartridge [RED LED])
    addSw(pvs::ButtonId::EditWaveform,  CapStyle::Black,     true,  "Edit\nWaveform",       "", 0.2256f, row2Y);
    addSw(pvs::ButtonId::Name,          CapStyle::Black,     false, "Name",                 "", 0.2539f, row2Y);
    addSw(pvs::ButtonId::CompareMix,    CapStyle::Black,     true,  "Review",               "", 0.2725f, row2Y);
    addSw(pvs::ButtonId::Store,         CapStyle::Vermilion, true,  "Store",                "", 0.2911f, row2Y);
    addSw(pvs::ButtonId::Split,         CapStyle::Black,     true,  "Split",                "", 0.3172f, row2Y);
    addSw(pvs::ButtonId::Link,          CapStyle::Black,     false, "Link\nSelect",         "", 0.3366f, row2Y);
    addSw(pvs::ButtonId::Double,        CapStyle::Black,     true,  "Double",               "", 0.3559f, row2Y);
    addSw(pvs::ButtonId::Key0,          CapStyle::Teal,      false, "0",                    "", 0.4289f, row2Y);
    addSw(pvs::ButtonId::Key1,          CapStyle::Teal,      false, "1",                    "", 0.4497f, row2Y);
    addSw(pvs::ButtonId::Key2,          CapStyle::Teal,      false, "2",                    "", 0.4706f, row2Y);
    addSw(pvs::ButtonId::Key3,          CapStyle::Teal,      false, "3",                    "", 0.4914f, row2Y);
    addSw(pvs::ButtonId::Key4,          CapStyle::Teal,      false, "4",                    "", 0.5123f, row2Y);
    addSw(pvs::ButtonId::Key5,          CapStyle::Teal,      false, "5",                    "", 0.5331f, row2Y);
    addSw(pvs::ButtonId::Key6,          CapStyle::Teal,      false, "6",                    "", 0.5532f, row2Y);
    addSw(pvs::ButtonId::Key7,          CapStyle::Teal,      false, "7",                    "", 0.5741f, row2Y);
    addSw(pvs::ButtonId::Key8,          CapStyle::Teal,      false, "8",                    "", 0.5942f, row2Y);
    addSw(pvs::ButtonId::Key9,          CapStyle::Teal,      false, "9",                    "", 0.6150f, row2Y);
    addSw(pvs::ButtonId::CartInt,       CapStyle::Teal,      true,  "Cartridge",            "", 0.6478f, row2Y);
    addSw(pvs::ButtonId::ArpOn,         CapStyle::Black,     true,  "On-Off/\nRate",        "", 0.6880f, row2Y);
    addSw(pvs::ButtonId::ArpHold,       CapStyle::Black,     true,  "Latch/\nTranspose",    "", 0.7089f, row2Y);
    addSw(pvs::ButtonId::ArpOptions,    CapStyle::Black,     false, "Option\nSelect",       "", 0.7297f, row2Y);
    addSw(pvs::ButtonId::MidiChannels,  CapStyle::Black,     false, "Channel\nL/R",         "", 0.7595f, row2Y);
    addSw(pvs::ButtonId::MidiOptions,   CapStyle::Black,     false, "Option\nSelect",       "", 0.7803f, row2Y);
    addSw(pvs::ButtonId::PitchWheelRng, CapStyle::Black,     false, "Pitch\nWheel\nRange",  "", 0.8101f, row2Y);
    addSw(pvs::ButtonId::MasterTune,    CapStyle::Black,     false, "Master\nTune",         "", 0.8310f, row2Y);
    (void)py;
}

juce::Point<float> ProphetVsPanel::toLogical(juce::Point<float> p) const noexcept {
    const float sx = static_cast<float>(kLogicalW) / static_cast<float>(std::max(1, getWidth()));
    const float sy = static_cast<float>(currentLogicalH()) / static_cast<float>(std::max(1, getHeight()));
    return { p.x * sx, p.y * sy };
}

juce::Rectangle<int> ProphetVsPanel::logicalToScreenRect(juce::Rectangle<float> lr) const {
    const float sx = static_cast<float>(getWidth()) / static_cast<float>(kLogicalW);
    const float sy = static_cast<float>(getHeight()) / static_cast<float>(currentLogicalH());
    const juce::Rectangle<int> localRect(
        static_cast<int>(std::floor(lr.getX() * sx)),
        static_cast<int>(std::floor(lr.getY() * sy)),
        std::max(1, static_cast<int>(std::ceil(lr.getWidth() * sx))),
        std::max(1, static_cast<int>(std::ceil(lr.getHeight() * sy))));
    return localAreaToGlobal(localRect);
}

juce::Rectangle<float> ProphetVsPanel::getSwitchRect(pvs::ButtonId id) const noexcept {
    for (const auto& sw : switches_) {
        if (sw.id == id)
            return sw.rect;
    }
    return {};
}

juce::Rectangle<float> ProphetVsPanel::getBankButtonRect() const noexcept {
    return { 146.0f, 5.0f, 186.0f, 24.0f };
}

juce::Rectangle<float> ProphetVsPanel::getPatchStepRect(bool next) const noexcept {
    if (next)
        return { 544.0f, 5.0f, 22.0f, 24.0f };
    return { 338.0f, 5.0f, 22.0f, 24.0f };
}

juce::Rectangle<float> ProphetVsPanel::getPatchBannerRect() const noexcept {
    return { 362.0f, 5.0f, 180.0f, 24.0f };
}

juce::Rectangle<float> ProphetVsPanel::getEditorToggleRect() const noexcept {
    return { 1134.0f, 5.0f, 80.0f, 24.0f };
}

juce::Rectangle<float> ProphetVsPanel::getTopActionRect(int idx) const noexcept {
    static constexpr float kX[kTopActionCount] = {
        652.0f, 722.0f, 798.0f, 868.0f, 946.0f,
        1004.0f, 1028.0f, 1056.0f, 1094.0f, 1220.0f, 1286.0f
    };
    static constexpr float kW[kTopActionCount] = {
        66.0f, 72.0f, 66.0f, 74.0f, 54.0f,
        22.0f, 22.0f, 36.0f, 36.0f, 62.0f, 48.0f
    };
    if (idx < 0 || idx >= kTopActionCount)
        return {};
    return { kX[idx], 5.0f, kW[idx], 24.0f };
}

// Cache static faceplate strictly per physical pixel scale (never multiply by getTransform()).
void ProphetVsPanel::ensureStaticCache(float physicalScale) const {
    const float clampedScale = std::clamp(physicalScale, 1.0f, 3.0f);
    if (staticBg_.isValid() && std::abs(staticBgScale_ - clampedScale) < 0.01f)
        return;
    staticBgScale_ = clampedScale;
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(kLogicalW) * clampedScale)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(kCompactH) * clampedScale)));
    staticBg_ = juce::Image(juce::Image::ARGB, pw, ph, true);
    juce::Graphics bg(staticBg_);
    bg.addTransform(juce::AffineTransform::scale(clampedScale));
    paintStaticFaceplate(bg);
}

void ProphetVsPanel::paintStaticFaceplate(juce::Graphics& g) const {
    // Deep studio backdrop behind folded sheet-steel instrument
    g.fillAll(col::kChassisDeep);

    // Outer ambient shadow under sheet-steel chassis
    g.setColour(juce::Colours::black.withAlpha(0.75f));
    g.fillRoundedRectangle(chassisRect_.expanded(2.0f, 2.0f).translated(1.0f, 2.0f), 4.0f);

    // Main matte charcoal-black pebble powder-coated steel chassis (zero wood cheeks)
    {
        juce::Graphics::ScopedSaveState ss(g);
        juce::Path clipPath;
        clipPath.addRoundedRectangle(chassisRect_, 3.0f);
        g.reduceClipRegion(clipPath);

        if (steelTile_.isValid()) {
            g.setTiledImageFill(steelTile_, 0, 0, 1.0f);
            g.fillRect(chassisRect_);
        }
        if (!steelTile_.isValid()) {
            g.setColour(col::kChassisBase);
            g.fillRect(chassisRect_);
        }

        // Studio directional 11 o'clock overhead lighting across upper 1986 Prophet VS panel
        const float upperPanelBotY = ProphetVsProgrammer::kTopY - 2.0f;
        juce::ColourGradient topLight(juce::Colour(0x28FFFFFF), chassisRect_.getX(), chassisRect_.getY(),
                                      juce::Colour(0x42000000), chassisRect_.getRight() * 0.85f, upperPanelBotY, false);
        topLight.addColour(0.24, juce::Colour(0x0BFFFFFF));
        topLight.addColour(0.84, juce::Colour(0x16000000));
        g.setGradientFill(topLight);
        g.fillRect(chassisRect_.getX(), chassisRect_.getY(), chassisRect_.getWidth(), upperPanelBotY - chassisRect_.getY());

        // Soft bent-sheet-steel upper hood reflection strip along top chassis crease
        juce::ColourGradient hoodSpec(juce::Colour(0x20FFFFFF), chassisRect_.getX(), chassisRect_.getY(),
                                      juce::Colour(0x00FFFFFF), chassisRect_.getX(), chassisRect_.getY() + 10.0f, false);
        g.setGradientFill(hoodSpec);
        g.fillRect(chassisRect_.getX(), chassisRect_.getY(), chassisRect_.getWidth(), 10.0f);

        // Crisp 1px top-left steel bevel catchlight & dark bottom-right seam
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawLine(chassisRect_.getX() + 2.0f, chassisRect_.getY() + 0.8f,
                   chassisRect_.getRight() - 2.0f, chassisRect_.getY() + 0.8f, 1.1f);
        g.drawLine(chassisRect_.getX() + 0.8f, chassisRect_.getY() + 2.0f,
                   chassisRect_.getX() + 0.8f, chassisRect_.getBottom() - 2.0f, 1.0f);

        // Folded steel bevel separating upper 1986 Prophet VS panel from the 3U Synth Programmer
        g.setColour(juce::Colours::white.withAlpha(0.13f));
        g.fillRect(chassisRect_.getX(), upperPanelBotY - 1.3f, chassisRect_.getWidth(), 1.2f);
        programmer_.paintStatic(g, steelTile_);

        // Lower cheek blocks (same matte powder-coat steel, angled deeper into shadow)
        juce::ColourGradient cheekShade(juce::Colour(0x2C000000), chassisRect_.getX(), panelFoldY_,
                                        juce::Colour(0x52000000), chassisRect_.getX(), chassisRect_.getBottom(), false);
        g.setGradientFill(cheekShade);
        g.fillRect(leftCheekRect_);
        g.fillRect(rightCheekRect_);

        // Sharp horizontal steel panel fold crease spanning left cheek, keybed brow, and right cheek
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.fillRect(chassisRect_.getX(), panelFoldY_ - 1.5f, chassisRect_.getWidth(), 1.3f);
        g.setColour(juce::Colours::black.withAlpha(0.85f));
        g.fillRect(chassisRect_.getX(), panelFoldY_, chassisRect_.getWidth(), 3.0f);
        juce::ColourGradient browShadow(juce::Colours::black.withAlpha(0.70f), 0.0f, panelFoldY_ + 2.5f,
                                        juce::Colours::transparentBlack, 0.0f, panelFoldY_ + 14.0f, false);
        g.setGradientFill(browShadow);
        g.fillRect(chassisRect_.getX(), panelFoldY_ + 2.5f, chassisRect_.getWidth(), 12.0f);

        // Subtle recessed steel cheek bevel edge framing the keybed opening
        g.setColour(juce::Colours::black.withAlpha(0.88f));
        g.fillRect(keybedRect_.getX() - 2.0f, panelFoldY_ + 2.0f, keybedRect_.getWidth() + 4.0f,
                   chassisRect_.getBottom() - panelFoldY_ - 4.0f);
        g.setColour(juce::Colours::white.withAlpha(0.10f));
        g.drawLine(leftCheekRect_.getRight() - 0.5f, panelFoldY_ + 3.0f,
                   leftCheekRect_.getRight() - 0.5f, chassisRect_.getBottom() - 4.0f, 1.0f);
        g.drawLine(rightCheekRect_.getX() + 0.5f, panelFoldY_ + 3.0f,
                   rightCheekRect_.getX() + 0.5f, chassisRect_.getBottom() - 4.0f, 1.0f);

        // Twin asymmetric matte electric-blue horizontal accent bars (zero self-glow)
        g.setColour(col::kSeqBlue);
        g.fillRect(upperBlueBar_);
        g.fillRect(lowerBlueBar_);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.fillRect(upperBlueBar_.getX(), upperBlueBar_.getY(), upperBlueBar_.getWidth(), 0.8f);
        g.fillRect(lowerBlueBar_.getX(), lowerBlueBar_.getY(), lowerBlueBar_.getWidth(), 0.8f);

        // Top-edge rear-jack silkscreen & Prophet VS bold italic wordmark
        drawRearJackSilkscreen(g);
        drawProphetEmblem(g);

        // All 12 electric-blue solid group header bars (flush-left bold italic uppercase)
        for (const auto& hdr : groupHeaders_) {
            g.setColour(col::kSeqBlue);
            g.fillRect(hdr.rect);
            g.setColour(juce::Colours::white.withAlpha(0.14f));
            g.fillRect(hdr.rect.getX(), hdr.rect.getY(), hdr.rect.getWidth(), 0.7f);
            auto hf = FontStore::get(FontRole::CondBoldItalic, 8.9f);
            const float availW = hdr.rect.getWidth() - 5.0f;
            const float rawW = measureTextWidth(hf, hdr.title);
            if (rawW > availW && rawW > 1.0f)
                hf = hf.withHorizontalScale(std::max(0.72f, availW / rawW));
            g.setColour(col::kInkBright);
            g.setFont(hf);
            g.drawText(hdr.title, hdr.rect.withTrimmedLeft(2.5f).withTrimmedRight(2.0f),
                       juce::Justification::centredLeft, false);
        }

        // Row 0 blue right-side T-brackets + italic legends (A/B/C/D, Mix/Filter/Amp, 1/2)
        for (int i = 0; i < 3; ++i) {
            const auto& sw = switches_[static_cast<size_t>(i)];
            const float bx = sw.rect.getRight() + 4.0f;
            const float by = sw.rect.getY() + 1.0f;
            const float bh = sw.rect.getHeight() - 2.0f;
            g.setColour(col::kSeqBlue);
            g.fillRect(bx, by, 1.8f, bh);
            g.fillRect(bx, by, 5.0f, 1.6f);
            g.fillRect(bx, by + bh - 1.6f, 5.0f, 1.6f);

            const auto lines = juce::StringArray::fromLines(sw.bracket);
            const float lineH = bh / static_cast<float>(std::max(1, lines.size()));
            g.setColour(col::kInkMain);
            g.setFont(FontStore::get(FontRole::Italic, lines.size() >= 4 ? 7.2f : 8.2f));
            for (int li = 0; li < lines.size(); ++li) {
                g.drawText(lines[li],
                           juce::Rectangle<float>(bx + 6.5f, by + static_cast<float>(li) * lineH - 1.0f, 44.0f, lineH + 2.0f),
                           juce::Justification::centredLeft, false);
            }
        }

        // Exact 5-stage Envelope schematic beside Select Mix/Filter/Amp
        drawEnvelopeSchematic(g);

        // Waveform Mix 4 electric-blue concave-backed curved arrowheads + gimbal well
        drawJoystickArrows(g);

        // Balance & Master Volume italic labels + L/R and 0/10 end ticks
        g.setColour(col::kInkMain);
        g.setFont(FontStore::get(FontRole::Italic, 9.2f));
        g.drawText("L", juce::Rectangle<float>(balanceKnobRect_.getX() - 4.0f, balanceKnobRect_.getBottom() - 6.0f, 14.0f, 12.0f),
                   juce::Justification::centred, false);
        g.drawText("R", juce::Rectangle<float>(balanceKnobRect_.getRight() - 10.0f, balanceKnobRect_.getBottom() - 6.0f, 14.0f, 12.0f),
                   juce::Justification::centred, false);
        g.drawText("Balance", juce::Rectangle<float>(balanceKnobRect_.getX() - 8.0f, balanceKnobRect_.getBottom() + 7.0f,
                                                     balanceKnobRect_.getWidth() + 16.0f, 13.0f),
                   juce::Justification::centred, false);

        g.drawText("0", juce::Rectangle<float>(masterVolKnobRect_.getX() - 4.0f, masterVolKnobRect_.getBottom() - 6.0f, 14.0f, 12.0f),
                   juce::Justification::centred, false);
        g.drawText("10", juce::Rectangle<float>(masterVolKnobRect_.getRight() - 12.0f, masterVolKnobRect_.getBottom() - 6.0f, 18.0f, 12.0f),
                   juce::Justification::centred, false);
        g.drawText("Master Volume", juce::Rectangle<float>(masterVolKnobRect_.getX() - 18.0f, masterVolKnobRect_.getBottom() + 7.0f,
                                                           masterVolKnobRect_.getWidth() + 36.0f, 13.0f),
                   juce::Justification::centred, false);

        // Data Entry recessed slot + exact 7 equal-width white ticks + italic label
        drawDataEntryTicks(g);

        // All 51 flush-left italic white switch legends directly beneath each cap (pitch-aware fit).
        for (size_t i = 0; i < switches_.size(); ++i) {
            const auto& sw = switches_[i];
            const auto lines = juce::StringArray::fromLines(sw.label);
            const bool isDigit = (lines.size() == 1 && lines[0].length() == 1 && lines[0][0] >= '0' && lines[0][0] <= '9');

            // Compute clean horizontal clearance to the next switch on the same row.
            float maxLabelW = 46.0f;
            for (size_t j = 0; j < switches_.size(); ++j) {
                if (i == j)
                    continue;
                const auto& other = switches_[j];
                if (std::abs(other.rect.getY() - sw.rect.getY()) > 4.0f)
                    continue;
                const float dx = other.rect.getX() - sw.rect.getX();
                if (dx > 0.0f)
                    maxLabelW = std::min(maxLabelW, dx - 2.5f);
            }
            if (isDigit)
                maxLabelW = sw.rect.getWidth();

            g.setColour(col::kInkMain);
            for (int li = 0; li < lines.size(); ++li) {
                auto sf = FontStore::get(isDigit ? FontRole::SemiBoldItalic : FontRole::Italic, isDigit ? 10.0f : 8.1f);
                if (!isDigit) {
                    const float tw = measureTextWidth(sf, lines[li]);
                    if (tw > maxLabelW && tw > 1.0f)
                        sf = sf.withHorizontalScale(std::max(0.68f, maxLabelW / tw));
                }
                g.setFont(sf);
                const float ly = sw.rect.getBottom() + 2.5f + static_cast<float>(li) * 8.8f;
                const float lx = isDigit ? sw.rect.getX() : (sw.rect.getX() - 0.5f);
                g.drawText(lines[li], juce::Rectangle<float>(lx, ly, maxLabelW, 10.0f),
                           isDigit ? juce::Justification::centred : juce::Justification::centredLeft, false);
            }
        }

        // Centered italic "Program" below inline 2-digit 7-segment window
        g.setColour(col::kInkMain);
        g.setFont(FontStore::get(FontRole::Italic, 9.2f));
        g.drawText("Program", juce::Rectangle<float>(seg7Rect_.getX() - 8.0f, seg7Rect_.getBottom() + 3.0f,
                                                     seg7Rect_.getWidth() + 16.0f, 12.0f),
                   juce::Justification::centred, false);

        // Far-right Cartridge Port recessed steel aperture & italic label
        g.setColour(juce::Colour(0xFF0A0B0D));
        g.fillRoundedRectangle(cartPortRect_, 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawLine(cartPortRect_.getX(), cartPortRect_.getBottom() + 0.6f,
                   cartPortRect_.getRight(), cartPortRect_.getBottom() + 0.6f, 0.9f);
        g.setColour(col::kInkMain);
        g.setFont(FontStore::get(FontRole::Italic, 9.2f));
        g.drawText("Cartridge Port", juce::Rectangle<float>(cartPortRect_.getX(), cartPortRect_.getBottom() + 3.0f,
                                                            cartPortRect_.getWidth(), 13.0f),
                   juce::Justification::centred, false);

        // Far-right 7x7 Modulation/Control Routing static silkscreen grid
        drawRoutingMatrixStatic(g);
    }

    // Crisp dark metallic chassis rim
    g.setColour(juce::Colour(0xFF090A0D));
    g.drawRoundedRectangle(chassisRect_.reduced(0.5f), 3.0f, 1.2f);
}

void ProphetVsPanel::drawRearJackSilkscreen(juce::Graphics& g) const {
    const float topY = 48.0f;
    const float subY = 61.0f;
    g.setColour(col::kInkMain.withAlpha(0.86f));
    auto drawHeaderRule = [&](float x0, float x1, const char* title) {
        const auto f = FontStore::get(FontRole::SemiBoldItalic, 8.2f);
        g.setFont(f);
        const float tw = measureTextWidth(f, title) + 8.0f;
        const float cx = (x0 + x1) * 0.5f;
        g.drawLine(x0, topY + 5.0f, cx - tw * 0.5f, topY + 5.0f, 0.8f);
        g.drawLine(cx + tw * 0.5f, topY + 5.0f, x1, topY + 5.0f, 0.8f);
        g.drawText(title, juce::Rectangle<float>(cx - tw * 0.5f, topY, tw, 11.0f),
                   juce::Justification::centred, false);
    };

    drawHeaderRule(728.0f, 892.0f, "FOOTSWITCHES");
    drawHeaderRule(928.0f, 1152.0f, "MIDI");
    drawHeaderRule(1188.0f, 1368.0f, "OUTPUT");

    g.setFont(FontStore::get(FontRole::Italic, 7.8f));
    auto drawJack = [&](float x, const char* txt) {
        g.fillEllipse(x, subY + 3.2f, 3.2f, 3.2f);
        g.drawText(txt, juce::Rectangle<float>(x + 5.0f, subY, 96.0f, 11.0f),
                   juce::Justification::centredLeft, false);
    };
    drawJack(734.0f, "AUX");
    drawJack(782.0f, "ALTERNATE RELEASE");

    drawJack(932.0f, "OUT/THRU");
    g.drawText("OUT", juce::Rectangle<float>(992.0f, subY, 22.0f, 11.0f), juce::Justification::centredRight, false);
    g.drawRect(1016.0f, subY + 2.6f, 8.0f, 5.2f, 0.8f);
    g.drawText("THRU", juce::Rectangle<float>(1026.0f, subY, 28.0f, 11.0f), juce::Justification::centredLeft, false);
    drawJack(1068.0f, "OUT");
    drawJack(1112.0f, "IN");

    drawJack(1192.0f, "LEFT/PHONES");
    drawJack(1284.0f, "RIGHT/MONO");
}

void ProphetVsPanel::drawProphetEmblem(juce::Graphics& g) const {
    const float x = upperBlueBar_.getX();
    g.setColour(col::kSeqBlueLit);
    g.fillRoundedRectangle(x, 44.0f, 3.6f, 10.2f, 1.2f);
    g.setColour(col::kSeqBlueLit);
    g.setFont(FontStore::get(FontRole::BoldItalic, 10.2f));
    g.drawText("OPENAM", juce::Rectangle<float>(x + 7.0f, 43.0f, 96.0f, 12.0f),
               juce::Justification::centredLeft, false);

    const auto fProphet = FontStore::get(FontRole::BoldItalic, 31.0f);
    const auto fVs      = FontStore::get(FontRole::Italic, 31.0f);
    g.setColour(col::kInkBright);
    g.setFont(fProphet);
    g.drawText("Prophet", juce::Rectangle<float>(x, 54.5f, 144.0f, 34.0f),
               juce::Justification::centredLeft, false);
    const float vsX = x + measureTextWidth(fProphet, "Prophet") + 7.5f;
    g.setFont(fVs);
    g.drawText("VS", juce::Rectangle<float>(vsX, 54.5f, 60.0f, 34.0f),
               juce::Justification::centredLeft, false);
    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::BoldItalic, 10.6f));
    g.drawText("DIGITAL VECTOR SYNTHESIZER", juce::Rectangle<float>(x + 2.0f, 88.5f, 240.0f, 13.5f),
               juce::Justification::centredLeft, false);
}

void ProphetVsPanel::drawEnvelopeSchematic(juce::Graphics& g) const {
    const auto r = envSchematicRect_;
    const float baseY = r.getBottom() - 6.0f;
    const float topLoopY = r.getY() + 3.0f;
    const float midLoopY = r.getY() + 7.5f;
    const float lowLoopY = r.getY() + 12.0f;

    const float x0 = r.getX() + 14.0f;
    const float x1 = r.getX() + 30.0f;
    const float x2 = r.getX() + 44.0f;
    const float x3 = r.getX() + 58.0f;
    const float xOff = r.getX() + 74.0f;
    const float x4 = r.getRight() - 10.0f;

    const float y0 = baseY - 6.0f;
    const float y1 = r.getY() + 14.0f;
    const float y2 = r.getY() + 21.0f;
    const float y3 = r.getY() + 17.5f;

    g.setColour(col::kInkMain.withAlpha(0.86f));
    // Baseline & Key-on vertical riser passing through (0) straight up to top Loop bar
    g.drawLine(r.getX() + 4.0f, baseY, r.getRight() - 4.0f, baseY, 0.85f);
    g.drawLine(x0, baseY + 2.0f, x0, topLoopY, 0.85f);

    // 3 right-aligned stacked horizontal Loop bars aligning with (0), (1), (2) -> (3)
    g.drawLine(x0, topLoopY, x3, topLoopY, 0.85f);
    g.drawLine(x1, midLoopY, x3, midLoopY, 0.85f);
    g.drawLine(x2, lowLoopY, x3, lowLoopY, 0.85f);
    g.drawLine(x3, topLoopY, x3, y3, 0.75f);

    // Envelope segments (0)->(1)->(2)->(3)->sustain plateau -> concave exponential release to baseline left of (4)
    juce::Path env;
    env.startNewSubPath(x0, y0);
    env.lineTo(x1, y1);
    env.lineTo(x2, y2);
    env.lineTo(x3, y3);
    env.lineTo(xOff, y3);
    env.quadraticTo(xOff + 4.5f, baseY - 1.5f, x4 - 4.0f, baseY);
    g.strokePath(env, juce::PathStrokeType(1.05f));

    // 3-dash vertical Key off marker
    for (int d = 0; d < 3; ++d) {
        const float dy = r.getY() + 13.0f + static_cast<float>(d) * 6.0f;
        g.drawLine(xOff, dy, xOff, dy + 3.2f, 0.8f);
    }

    // Circled point markers (0)..(4)
    const std::array<juce::Point<float>, 5> pts = {{
        { x0, y0 }, { x1, y1 }, { x2, y2 }, { x3, y3 }, { x4, baseY - 2.0f }
    }};
    g.setFont(FontStore::get(FontRole::SemiCondBold, 6.8f));
    for (int i = 0; i < 5; ++i) {
        const auto p = pts[static_cast<size_t>(i)];
        g.setColour(col::kChassisBase);
        g.fillEllipse(p.x - 4.1f, p.y - 4.1f, 8.2f, 8.2f);
        g.setColour(col::kInkBright);
        g.drawEllipse(p.x - 4.1f, p.y - 4.1f, 8.2f, 8.2f, 0.75f);
        g.drawText(juce::String(i), juce::Rectangle<float>(p.x - 4.1f, p.y - 4.2f, 8.2f, 8.4f),
                   juce::Justification::centred, false);
    }

    g.setFont(FontStore::get(FontRole::Italic, 7.0f));
    g.drawText("Loop", juce::Rectangle<float>(x3 + 3.0f, topLoopY - 2.5f, 26.0f, 9.0f),
               juce::Justification::centredLeft, false);
    g.drawText("Key on", juce::Rectangle<float>(x0 - 12.0f, baseY + 0.5f, 34.0f, 8.5f),
               juce::Justification::centredLeft, false);
    g.drawText("Key off", juce::Rectangle<float>(xOff - 14.0f, baseY + 0.5f, 34.0f, 8.5f),
               juce::Justification::centredLeft, false);
}

void ProphetVsPanel::drawJoystickArrows(juce::Graphics& g) const {
    const auto c = joystickRect_.getCentre();
    const float wellR = 23.0f;

    // 4 electric-blue concave-backed curved arrowheads (A left, B top, C right, D bottom)
    static constexpr float kAngles[4] = {
        -juce::MathConstants<float>::halfPi, // A left
        0.0f,                                // B top
        juce::MathConstants<float>::halfPi,  // C right
        juce::MathConstants<float>::pi       // D bottom
    };
    static constexpr const char* kLetters[4] = { "A", "B", "C", "D" };
    const float tipR = 45.0f;
    const float wingR = 32.0f;
    const float notchR = 35.5f;

    for (int i = 0; i < 4; ++i) {
        const float a = kAngles[i];
        auto polar = [&](float ang, float rad) -> juce::Point<float> {
            return { c.x + std::sin(ang) * rad, c.y - std::cos(ang) * rad };
        };
        juce::Path arrow;
        arrow.startNewSubPath(polar(a, tipR));
        arrow.lineTo(polar(a + 0.25f, wingR));
        arrow.quadraticTo(polar(a, notchR), polar(a - 0.25f, wingR));
        arrow.closeSubPath();
        g.setColour(col::kSeqBlue);
        g.fillPath(arrow);

        const auto lp = polar(a, tipR + 9.5f);
        g.setColour(col::kInkBright);
        g.setFont(FontStore::get(FontRole::BoldItalic, 10.5f));
        g.drawText(kLetters[i], juce::Rectangle<float>(lp.x - 8.0f, lp.y - 7.0f, 16.0f, 14.0f),
                   juce::Justification::centred, false);
    }

    // Sharp circular dark gimbal aperture in powder-coated steel
    g.setColour(juce::Colours::black.withAlpha(0.75f));
    g.fillEllipse(c.x - wellR - 1.5f, c.y - wellR - 1.5f, (wellR + 1.5f) * 2.0f, (wellR + 1.5f) * 2.0f);
    g.setColour(juce::Colour(0xFF07080A));
    g.fillEllipse(c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawEllipse(c.x - wellR - 0.8f, c.y - wellR - 0.8f, (wellR + 0.8f) * 2.0f, (wellR + 0.8f) * 2.0f, 0.9f);

    // Italic "Waveform Mix" label directly beneath D arrow
    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::Italic, 9.4f));
    g.drawText("Waveform Mix", juce::Rectangle<float>(joystickRect_.getX() - 6.0f, joystickRect_.getBottom() + 12.0f,
                                                      joystickRect_.getWidth() + 12.0f, 14.0f),
               juce::Justification::centred, false);
}

void ProphetVsPanel::drawDataEntryTicks(juce::Graphics& g) const {
    const float cx = dataSliderRect_.getCentreX();
    const float slotTop = dataSliderRect_.getY() + 10.0f;
    const float slotBot = dataSliderRect_.getBottom() - 12.0f;
    const float slotW = 5.4f;
    const float tickHalf = 13.5f;

    // Exact 7 evenly spaced equal-width white horizontal ticks:
    // top tick at slot top, 5 split ticks straddling slot, bottom tick continuous below slot.
    g.setColour(col::kInkMain.withAlpha(0.88f));
    for (int i = 0; i < 7; ++i) {
        const float t = static_cast<float>(i) / 6.0f;
        const float ty = slotTop + t * (slotBot - slotTop);
        if (i == 0) {
            g.drawLine(cx - tickHalf, slotTop - 2.5f, cx + tickHalf, slotTop - 2.5f, 1.15f);
            continue;
        }
        if (i == 6) {
            g.drawLine(cx - tickHalf, slotBot + 3.0f, cx + tickHalf, slotBot + 3.0f, 1.15f);
            continue;
        }
        g.drawLine(cx - tickHalf, ty, cx - slotW * 0.5f - 2.5f, ty, 1.05f);
        g.drawLine(cx + slotW * 0.5f + 2.5f, ty, cx + tickHalf, ty, 1.05f);
    }

    // Deep vertical dust-sealed steel slot
    const juce::Rectangle<float> slot(cx - slotW * 0.5f, slotTop, slotW, slotBot - slotTop);
    g.setColour(juce::Colour(0xFF07080A));
    g.fillRoundedRectangle(slot, 1.5f);
    g.setColour(juce::Colours::white.withAlpha(0.16f));
    g.drawLine(slot.getRight() + 0.5f, slot.getY(), slot.getRight() + 0.5f, slot.getBottom(), 0.8f);

    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::Italic, 9.2f));
    g.drawText("Data Entry", juce::Rectangle<float>(dataSliderRect_.getX() - 10.0f, dataSliderRect_.getBottom() + 5.0f,
                                                    dataSliderRect_.getWidth() + 20.0f, 13.0f),
               juce::Justification::centred, false);
}

void ProphetVsPanel::drawRoutingMatrixStatic(juce::Graphics& g) const {
    const auto r = routingMatrixRect_;
    const float gridX = r.getX() + 58.0f;
    const float gridY = r.getY() + 48.0f;
    const float cellW = 14.0f;
    const float cellH = 12.5f;
    const float gridW = cellW * 7.0f;
    const float gridH = cellH * 7.0f;

    // Title above chart
    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 8.6f));
    g.drawText("Modulation/Control Routing", juce::Rectangle<float>(r.getX(), r.getY() - 2.0f, r.getWidth(), 12.0f),
               juce::Justification::centred, false);

    g.setFont(FontStore::get(FontRole::Italic, 7.0f));
    g.setColour(col::kInkMuted);
    g.drawText("DESTINATION", juce::Rectangle<float>(gridX, r.getY() + 10.0f, gridW, 10.0f),
               juce::Justification::centred, false);

    static constexpr const char* kDestNames[7] = { "Freq", "Filter", "Mix", "LFO", "Amp", "Pan", "Chorus" };
    static constexpr const char* kSrcNames[7]  = { "LFO 1", "LFO 2", "Pressure", "Velocity", "Keyboard", "Filter Env", "Mod Wheel" };

    // 45-degree angled column labels & crisp leader ticks
    g.setFont(FontStore::get(FontRole::Italic, 7.6f));
    for (int c = 0; c < 7; ++c) {
        const float cx = gridX + (static_cast<float>(c) + 0.5f) * cellW;
        g.setColour(col::kInkMain.withAlpha(0.75f));
        g.drawLine(cx, gridY, cx, gridY - 5.0f, 0.65f);
        juce::Graphics::ScopedSaveState ss(g);
        g.addTransform(juce::AffineTransform::rotation(-0.785398f, cx, gridY - 6.0f));
        g.setColour(col::kInkMain);
        g.drawText(kDestNames[c], juce::Rectangle<float>(cx - 2.0f, gridY - 14.0f, 40.0f, 10.0f),
                   juce::Justification::centredLeft, false);
    }

    // Vertical "S O U R C E" on far left + 7 row names
    static constexpr const char* kSrcLetters = "SOURCE";
    g.setFont(FontStore::get(FontRole::Italic, 6.8f));
    g.setColour(col::kInkMuted);
    for (int k = 0; k < 6; ++k) {
        g.drawText(juce::String::charToString(static_cast<juce::juce_wchar>(kSrcLetters[k])),
                   juce::Rectangle<float>(r.getX(), gridY + 4.0f + static_cast<float>(k) * 13.5f, 10.0f, 11.0f),
                   juce::Justification::centred, false);
    }

    g.setFont(FontStore::get(FontRole::Italic, 7.8f));
    for (int row = 0; row < 7; ++row) {
        const float ry = gridY + static_cast<float>(row) * cellH;
        g.setColour(col::kInkMain);
        g.drawText(kSrcNames[row], juce::Rectangle<float>(r.getX() + 10.0f, ry, 45.0f, cellH),
                   juce::Justification::centredRight, false);
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawLine(gridX, ry, gridX + gridW, ry, 0.55f);
    }
    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.drawLine(gridX, gridY + gridH, gridX + gridW, gridY + gridH, 0.55f);
    for (int c = 0; c <= 7; ++c) {
        const float gx = gridX + static_cast<float>(c) * cellW;
        g.drawLine(gx, gridY, gx, gridY + gridH, 0.55f);
    }

    // Base silkscreen dots for all 28 valid intersections
    for (int row = 0; row < 7; ++row) {
        for (int colIdx = 0; colIdx < 7; ++colIdx) {
            if (!kRoutingDotExists[row][colIdx])
                continue;
            const float cx = gridX + (static_cast<float>(colIdx) + 0.5f) * cellW;
            const float cy = gridY + (static_cast<float>(row) + 0.5f) * cellH;
            g.setColour(col::kInkMain.withAlpha(0.65f));
            g.fillEllipse(cx - 2.0f, cy - 2.0f, 4.0f, 4.0f);
        }
    }
}

void ProphetVsPanel::drawUtilityBar(juce::Graphics& g) const {
    const juce::Rectangle<float> bar(0.0f, 0.0f, static_cast<float>(kLogicalW), static_cast<float>(kUtilityH));
    juce::ColourGradient bg(col::kUtilityBarTop, 0.0f, 0.0f, col::kUtilityBarBot, 0.0f, bar.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRect(bar);
    g.setColour(col::kSeqBlue.withAlpha(0.55f));
    g.fillRect(0.0f, bar.getBottom() - 1.2f, bar.getWidth(), 1.2f);

    // Left badge
    g.setColour(col::kSeqBlueLit);
    g.fillRoundedRectangle(10.0f, 8.0f, 4.0f, 18.0f, 1.5f);
    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::BoldItalic, 12.2f));
    g.drawText("OpenAM-ProphetVS", juce::Rectangle<float>(19.0f, 5.0f, 122.0f, 24.0f),
               juce::Justification::centredLeft, false);

    auto drawPill = [&](juce::Rectangle<float> r, const juce::String& text,
                        bool active, bool hovered, juce::Colour accent = col::kSeqBlue) {
        g.setColour(active ? accent.withAlpha(0.88f)
                           : (hovered ? juce::Colour(0xFF282D36) : juce::Colour(0xFF1D2026)));
        g.fillRoundedRectangle(r, 3.0f);
        g.setColour(active ? accent.brighter(0.25f)
                           : (hovered ? accent.withAlpha(0.80f) : juce::Colour(0xFF333944)));
        g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 0.9f);
        g.setColour(active ? juce::Colours::white : col::kInkMain);
        g.setFont(FontStore::get(FontRole::SemiCondBold, 10.6f));
        g.drawText(text, r.reduced(4.0f, 0.0f), juce::Justification::centred, false);
    };

    auto drawChevron = [&](float cx, float cy, bool up, juce::Colour c) {
        juce::Path tri;
        if (up) {
            tri.startNewSubPath(cx - 3.2f, cy + 1.8f);
            tri.lineTo(cx, cy - 2.0f);
            tri.lineTo(cx + 3.2f, cy + 1.8f);
        }
        if (!up) {
            tri.startNewSubPath(cx - 3.2f, cy - 1.8f);
            tri.lineTo(cx, cy + 2.0f);
            tri.lineTo(cx + 3.2f, cy - 1.8f);
        }
        tri.closeSubPath();
        g.setColour(c);
        g.fillPath(tri);
    };

    // Bank selector button (strip parenthetical suffixes so title never clips awkwardly)
    const auto& banks = OpenAmProphetVsProcessor::bundledBanks();
    const int activeIdx = snap_.ledCart ? snap_.activeCartBankIdx : snap_.activeBankIdx;
    juce::String bankLabel = "VS Factory Set 1";
    if (activeIdx >= 0 && activeIdx < static_cast<int>(banks.size()))
        bankLabel = banks[static_cast<size_t>(activeIdx)].displayName;
    const int parenPos = bankLabel.indexOfChar('(');
    if (parenPos > 0)
        bankLabel = bankLabel.substring(0, parenPos).trim();
    const auto bankR = getBankButtonRect();
    drawPill(bankR, "", false, hoverBankBtn_);
    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::SemiCondBold, 10.5f));
    g.drawText((snap_.ledCart ? "CRT: " : "INT: ") + bankLabel,
               bankR.withTrimmedLeft(7.0f).withTrimmedRight(16.0f), juce::Justification::centredLeft, true);
    drawChevron(bankR.getRight() - 9.0f, bankR.getCentreY(), false, col::kInkMuted);

    // Patch stepper < [INT 00] ZENNY 1 >
    drawPill(getPatchStepRect(false), "<", heldPatchStep_ == 0, hoverPatchStep_ == 0);
    drawPill(getPatchStepRect(true),  ">", heldPatchStep_ == 1, hoverPatchStep_ == 1);

    const auto banner = getPatchBannerRect();
    g.setColour(hoverPatchBanner_ ? juce::Colour(0xFF142229) : juce::Colour(0xFF0D1419));
    g.fillRoundedRectangle(banner, 3.0f);
    g.setColour(hoverPatchBanner_ ? col::kLcdLitCenter.withAlpha(0.80f) : col::kSeqBlue.withAlpha(0.55f));
    g.drawRoundedRectangle(banner.reduced(0.5f), 3.0f, 0.9f);
    const juce::String progNum = juce::String(snap_.currentProgram).paddedLeft('0', 2);
    const juce::String patchTxt = juce::String(snap_.ledCart ? "[CRT " : "[INT ") + progNum + "] "
                                + juce::String(snap_.programName).trim()
                                + (proc_.isPatchDirty() ? "*" : "");
    g.setColour(col::kLcdLitCenter);
    g.setFont(FontStore::get(FontRole::Mono, 10.8f));
    g.drawText(patchTxt, banner.reduced(6.0f, 0.0f), juce::Justification::centredLeft, false);

    // Compact ROM status indicator pill
    const juce::Rectangle<float> romPill(572.0f, 7.0f, 74.0f, 20.0f);
    g.setColour(snap_.romLoaded ? juce::Colour(0xFF132A24) : juce::Colour(0xFF2B2214));
    g.fillRoundedRectangle(romPill, 10.0f);
    g.setColour(snap_.romLoaded ? col::kLcdLitCenter.withAlpha(0.75f) : juce::Colour(0xFFE8AD4A).withAlpha(0.85f));
    g.drawRoundedRectangle(romPill.reduced(0.5f), 10.0f, 0.85f);
    g.fillEllipse(romPill.getX() + 7.0f, romPill.getCentreY() - 3.0f, 6.0f, 6.0f);
    g.setColour(snap_.romLoaded ? col::kLcdLitCenter : juce::Colour(0xFFF3C670));
    g.setFont(FontStore::get(FontRole::Mono, 8.9f));
    g.drawText(snap_.romLoaded ? "ROM OK" : "NO ROM",
               romPill.withTrimmedLeft(15.0f).withTrimmedRight(4.0f), juce::Justification::centred, false);

    // Right studio action pills
    drawPill(getTopActionRect(ActLoadRom),   "LOAD ROM",  false, hoverTopAction_ == ActLoadRom);
    drawPill(getTopActionRect(ActImportSyx), "IMPORT",    false, hoverTopAction_ == ActImportSyx);
    drawPill(getTopActionRect(ActSaveSyx),   "SAVE .SYX", false, hoverTopAction_ == ActSaveSyx);
    drawPill(getTopActionRect(ActDacMode),   snap_.authenticDac ? "12-BIT" : "LIN DAC",
             snap_.authenticDac, hoverTopAction_ == ActDacMode, col::kCapTealTop);
    drawPill(getTopActionRect(ActVector),    "VECTOR",    false, hoverTopAction_ == ActVector);
    drawPill(getTopActionRect(ActAbA),       "A",         proc_.abActiveSlot() == 0, hoverTopAction_ == ActAbA);
    drawPill(getTopActionRect(ActAbB),       "B",         proc_.abActiveSlot() == 1, hoverTopAction_ == ActAbB);
    drawPill(getTopActionRect(ActUndo),      "UNDO",      false, hoverTopAction_ == ActUndo && proc_.canUndo());
    drawPill(getTopActionRect(ActRedo),      "REDO",      false, hoverTopAction_ == ActRedo && proc_.canRedo());

    // EDITOR collapsible deck toggle pill + vector chevron (ignores Right-click / Alt-click)
    const auto edR = getEditorToggleRect();
    drawPill(edR, "", editorExpanded_, hoverEditorToggle_, col::kSeqBlue);
    g.setColour(editorExpanded_ ? juce::Colours::white : col::kInkMain);
    g.setFont(FontStore::get(FontRole::SemiCondBold, 10.6f));
    g.drawText("EDITOR", edR.withTrimmedLeft(6.0f).withTrimmedRight(16.0f), juce::Justification::centred, false);
    drawChevron(edR.getRight() - 10.0f, edR.getCentreY(), editorExpanded_,
                editorExpanded_ ? juce::Colours::white : col::kInkMuted);

    drawPill(getTopActionRect(ActSettings), "SETTINGS", false, hoverTopAction_ == ActSettings);
    drawPill(getTopActionRect(ActPanic),    "PANIC",    false, hoverTopAction_ == ActPanic, col::kCapStoreSkirt);

    // Compact stereo peak meter + micro-oscilloscope (strictly frozen in deterministic render mode)
    const juce::Rectangle<float> meterRect(1340.0f, 5.0f, 90.0f, 24.0f);
    g.setColour(juce::Colour(0xFF0A0D11));
    g.fillRoundedRectangle(meterRect, 3.0f);
    g.setColour(juce::Colour(0xFF2B323D));
    g.drawRoundedRectangle(meterRect.reduced(0.4f), 3.0f, 0.8f);

    const float pL = deterministicRender_ ? 0.0f : std::clamp(snap_.peakL, 0.0f, 1.0f);
    const float pR = deterministicRender_ ? 0.0f : std::clamp(snap_.peakR, 0.0f, 1.0f);
    const float barW = 46.0f;
    g.setColour(juce::Colour(0xFF1A222A));
    g.fillRect(meterRect.getX() + 4.0f, meterRect.getY() + 5.0f, barW, 5.0f);
    g.fillRect(meterRect.getX() + 4.0f, meterRect.getY() + 13.0f, barW, 5.0f);
    g.setColour(pL > 0.90f ? col::kRubyMid : col::kLcdLitCenter);
    g.fillRect(meterRect.getX() + 4.0f, meterRect.getY() + 5.0f, barW * pL, 5.0f);
    g.setColour(pR > 0.90f ? col::kRubyMid : col::kLcdLitCenter);
    g.fillRect(meterRect.getX() + 4.0f, meterRect.getY() + 13.0f, barW * pR, 5.0f);

    const juce::Rectangle<float> scopeR(meterRect.getX() + 54.0f, meterRect.getY() + 3.0f, 32.0f, 18.0f);
    g.setColour(col::kLcdLitCenter.withAlpha(0.20f));
    g.drawHorizontalLine(static_cast<int>(scopeR.getCentreY()), scopeR.getX(), scopeR.getRight());
    if (!deterministicRender_) {
        juce::Path sp;
        for (int i = 0; i < 32; ++i) {
            const float sample = std::clamp(snap_.scope[static_cast<size_t>((snap_.scopePos + i * 4) & 255)], -1.0f, 1.0f);
            const float sx = scopeR.getX() + static_cast<float>(i);
            const float sy = scopeR.getCentreY() - sample * (scopeR.getHeight() * 0.45f);
            if (i == 0) {
                sp.startNewSubPath(sx, sy);
                continue;
            }
            sp.lineTo(sx, sy);
        }
        g.setColour(col::kLcdLitCenter.withAlpha(0.90f));
        g.strokePath(sp, juce::PathStrokeType(1.0f));
    }
}

void ProphetVsPanel::drawLcdDisplay(juce::Graphics& g) const {
    const auto r = lcdRect_;
    const bool lit = snap_.lcdBacklightOn;

    // 2-tier seafoam-aqua optical bloom spilling onto the sharp punched steel aperture bevel
    if (lit) {
        const auto bloomOuter = r.expanded(13.0f, 11.0f);
        juce::ColourGradient outerG(col::kLcdLitCenter.withAlpha(0.18f), r.getCentreX(), r.getCentreY(),
                                    col::kLcdLitEdge.withAlpha(0.0f), bloomOuter.getRight(), bloomOuter.getBottom(), true);
        outerG.addColour(0.55, col::kLcdLitEdge.withAlpha(0.08f));
        g.setGradientFill(outerG);
        g.fillRoundedRectangle(bloomOuter, 10.0f);

        const auto bloomInner = r.expanded(4.5f, 4.0f);
        juce::ColourGradient innerG(col::kLcdLitCenter.withAlpha(0.28f), r.getCentreX(), r.getCentreY(),
                                    col::kLcdLitCenter.withAlpha(0.0f), bloomInner.getRight(), bloomInner.getBottom(), true);
        g.setGradientFill(innerG);
        g.fillRoundedRectangle(bloomInner, 4.0f);
    }

    // Sharp punched aperture recess in folded steel (no plastic bezel or mounting screws)
    g.setColour(juce::Colour(0xFF07080A));
    g.fillRect(r.expanded(1.5f));
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawLine(r.getX() - 1.5f, r.getBottom() + 1.5f, r.getRight() + 1.5f, r.getBottom() + 1.5f, 0.9f);
    g.drawLine(r.getRight() + 1.5f, r.getY() - 1.5f, r.getRight() + 1.5f, r.getBottom() + 1.5f, 0.9f);

    // Luminous seafoam-aqua EL foil (or dark olive-grey reflective LCD when BKLT EN = 0)
    if (lit) {
        juce::ColourGradient foil(col::kLcdLitCenter, r.getX() + r.getWidth() * 0.35f, r.getCentreY(),
                                  col::kLcdLitEdge, r.getRight(), r.getBottom(), true);
        g.setGradientFill(foil);
        g.fillRect(r);
    }
    if (!lit) {
        g.setColour(col::kLcdDimBg);
        g.fillRect(r);
    }

    // 16x2 HD44780 5x7 dot-matrix characters + live CGRAM glyphs
    const float padX = 5.5f;
    const float padY = 4.5f;
    const float cellW = (r.getWidth() - padX * 2.0f) / 16.0f;
    const float cellH = (r.getHeight() - padY * 2.0f) * 0.5f;
    const float dotW = std::max(0.85f, (cellW - 1.25f) / 5.0f);
    const float dotH = std::max(1.0f, (cellH - 2.3f) / 7.0f);
    const juce::Colour onCol = lit ? col::kLcdPixelLit : col::kLcdPixelDim;
    const juce::Colour ghostCol = lit ? col::kLcdGhostLit.withAlpha(0.30f) : juce::Colour(0x18000000);

    for (int row = 0; row < 2; ++row) {
        const auto& line = (row == 0) ? snap_.lcdLine0 : snap_.lcdLine1;
        for (int colIdx = 0; colIdx < 16; ++colIdx) {
            const uint8_t ch = line[static_cast<size_t>(colIdx)];
            const uint8_t* glyph = hd44780Glyph5x7(ch, snap_.lcdCgram);
            const float cx = r.getX() + padX + static_cast<float>(colIdx) * cellW;
            const float cy = r.getY() + padY + static_cast<float>(row) * cellH;
            for (int gy = 0; gy < 7; ++gy) {
                const uint8_t bits = glyph[gy];
                for (int gx = 0; gx < 5; ++gx) {
                    const bool set = ((bits >> (4 - gx)) & 1u) != 0u;
                    g.setColour(set ? onCol : ghostCol);
                    g.fillRect(cx + static_cast<float>(gx) * dotW,
                               cy + static_cast<float>(gy) * dotH,
                               dotW * 0.86f, dotH * 0.84f);
                }
            }
            if (snap_.lcdCursorOn && snap_.lcdCursorRow == row && snap_.lcdCursorCol == colIdx) {
                g.setColour(onCol);
                g.fillRect(cx, cy + 7.0f * dotH, 5.0f * dotW, 1.2f);
            }
        }
    }

    // Recessed 2.5mm steel top-left inner cast shadow + subtle diagonal smoked-glass reflection
    juce::ColourGradient topSh(juce::Colours::black.withAlpha(0.42f), r.getX(), r.getY(),
                               juce::Colours::transparentBlack, r.getX(), r.getY() + 4.0f, false);
    g.setGradientFill(topSh);
    g.fillRect(r.getX(), r.getY(), r.getWidth(), 4.0f);
    juce::ColourGradient leftSh(juce::Colours::black.withAlpha(0.32f), r.getX(), r.getY(),
                                juce::Colours::transparentBlack, r.getX() + 3.5f, r.getY(), false);
    g.setGradientFill(leftSh);
    g.fillRect(r.getX(), r.getY(), 3.5f, r.getHeight());
    if (lit) {
        g.setColour(col::kLcdLitCenter.withAlpha(0.35f));
        g.drawRect(r.expanded(0.6f), 0.7f);
    }

    juce::Path sheen;
    sheen.startNewSubPath(r.getX(), r.getY());
    sheen.lineTo(r.getX() + r.getWidth() * 0.58f, r.getY());
    sheen.lineTo(r.getX() + r.getWidth() * 0.24f, r.getBottom());
    sheen.lineTo(r.getX(), r.getBottom());
    sheen.closeSubPath();
    g.setColour(juce::Colours::white.withAlpha(lit ? 0.09f : 0.05f));
    g.fillPath(sheen);
}

void ProphetVsPanel::drawSlanted7SegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t mask) const {
    const float w = r.getWidth();
    const float h = r.getHeight();
    const float t = std::max(2.1f, w * 0.16f);
    const float slant = 1.9f;
    const float midY = r.getCentreY();

    auto makeHoriz = [&](float y, float slantShift) {
        const float x0 = r.getX() + slantShift + t * 0.65f;
        const float x1 = r.getRight() + slantShift - t * 0.65f;
        juce::Path p;
        p.startNewSubPath(x0, y);
        p.lineTo(x0 + t * 0.55f, y - t * 0.5f);
        p.lineTo(x1 - t * 0.55f, y - t * 0.5f);
        p.lineTo(x1, y);
        p.lineTo(x1 - t * 0.55f, y + t * 0.5f);
        p.lineTo(x0 + t * 0.55f, y + t * 0.5f);
        p.closeSubPath();
        return p;
    };

    auto makeVert = [&](float x, float y0, float y1, float sTop, float sBot) {
        juce::Path p;
        p.startNewSubPath(x + sTop, y0 + t * 0.55f);
        p.lineTo(x + sTop + t * 0.5f, y0 + t);
        p.lineTo(x + sBot + t * 0.5f, y1 - t);
        p.lineTo(x + sBot, y1 - t * 0.55f);
        p.lineTo(x + sBot - t * 0.5f, y1 - t);
        p.lineTo(x + sTop - t * 0.5f, y0 + t);
        p.closeSubPath();
        return p;
    };

    const std::array<juce::Path, 7> segs = {{
        makeHoriz(r.getY() + t * 0.6f, slant),                                       // a
        makeVert(r.getRight() - t * 0.55f, r.getY(), midY, slant, 0.0f),             // b
        makeVert(r.getRight() - t * 0.55f, midY, r.getBottom(), 0.0f, -slant),       // c
        makeHoriz(r.getBottom() - t * 0.6f, -slant),                                 // d
        makeVert(r.getX() + t * 0.55f, midY, r.getBottom(), 0.0f, -slant),           // e
        makeVert(r.getX() + t * 0.55f, r.getY(), midY, slant, 0.0f),                 // f
        makeHoriz(midY, 0.0f)                                                        // g
    }};

    // Unlit maroon segments + unlit decimal point
    g.setColour(col::kSegUnlit);
    for (int i = 0; i < 7; ++i) {
        if ((mask & (1u << i)) == 0u)
            g.fillPath(segs[static_cast<size_t>(i)]);
    }
    g.fillEllipse(r.getRight() + 0.5f, r.getBottom() - 3.2f, 2.5f, 2.5f);

    // 3-tier ruby-crimson optical bloom on lit segments
    for (int i = 0; i < 7; ++i) {
        if ((mask & (1u << i)) == 0u)
            continue;
        const auto& seg = segs[static_cast<size_t>(i)];
        g.setColour(col::kRubyMid.withAlpha(0.24f));
        g.strokePath(seg, juce::PathStrokeType(5.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col::kRubyMid.withAlpha(0.56f));
        g.strokePath(seg, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col::kRubyHot);
        g.fillPath(seg);
        g.setColour(col::kRubyCore.withAlpha(0.70f));
        g.strokePath(seg, juce::PathStrokeType(0.55f));
    }
    (void)h;
}

void ProphetVsPanel::draw7SegProgramDisplay(juce::Graphics& g) const {
    const auto r = seg7Rect_;
    // Tier 3 wide ruby cavity wall spill
    {
        const auto spill = r.expanded(11.0f, 9.0f);
        juce::ColourGradient sg(col::kRubyMid.withAlpha(0.16f), r.getCentreX(), r.getCentreY(),
                                col::kRubyDeep.withAlpha(0.0f), spill.getRight(), spill.getBottom(), true);
        g.setGradientFill(sg);
        g.fillRoundedRectangle(spill, 6.0f);
    }

    // Recessed dark smoky-red acrylic window
    g.setColour(juce::Colour(0xFF070507));
    g.fillRoundedRectangle(r.expanded(1.4f), 2.5f);
    g.setColour(col::kSegWindowBg);
    g.fillRoundedRectangle(r, 2.0f);

    const uint8_t tensMask = (snap_.segLeft >= 0 && snap_.segLeft <= 9) ? kSeg7Mask[snap_.segLeft] : 0u;
    const uint8_t onesMask = (snap_.segRight >= 0 && snap_.segRight <= 9) ? kSeg7Mask[snap_.segRight] : 0u;
    const float digW = (r.getWidth() - 14.0f) * 0.5f;
    const float digH = r.getHeight() - 8.0f;
    drawSlanted7SegDigit(g, { r.getX() + 5.0f, r.getY() + 4.0f, digW, digH }, tensMask);
    drawSlanted7SegDigit(g, { r.getX() + 9.0f + digW, r.getY() + 4.0f, digW, digH }, onesMask);

    // Subtle smoked-acrylic bezel reflection
    g.setColour(juce::Colours::white.withAlpha(0.09f));
    g.drawLine(r.getX() + 1.0f, r.getBottom() + 1.0f, r.getRight() - 1.0f, r.getBottom() + 1.0f, 0.8f);
}

bool ProphetVsPanel::ledStateForSwitch(pvs::ButtonId id) const noexcept {
    switch (id) {
        case pvs::ButtonId::ChorusLeft:   return snap_.ledChorusL;
        case pvs::ButtonId::ChorusRight:  return snap_.ledChorusR;
        case pvs::ButtonId::EditWaveform: return snap_.ledWaveform;
        case pvs::ButtonId::CompareMix:   return snap_.ledCompare;
        case pvs::ButtonId::Store:        return snap_.ledWrite;
        case pvs::ButtonId::Split:        return snap_.ledSplit;
        case pvs::ButtonId::Double:       return snap_.ledDouble;
        case pvs::ButtonId::CartInt:      return snap_.ledCart;
        case pvs::ButtonId::ArpOn:        return snap_.ledArpOn;
        case pvs::ButtonId::ArpHold:      return snap_.ledArpHold;
        default:                          return false;
    }
}

void ProphetVsPanel::drawOmronSwitches(juce::Graphics& g) const {
    for (size_t i = 0; i < switches_.size(); ++i) {
        const auto& sw = switches_[i];
        const bool pressed = (static_cast<int>(i) == heldSwitchIdx_);
        const bool hovered = (static_cast<int>(i) == hoverSwitch_);
        const float pressShift = pressed ? 1.2f : 0.0f;
        const auto r = sw.rect.translated(pressShift * 0.6f, pressShift);

        // Recessed mounting cutout + down-right 11 o'clock cast shadow
        g.setColour(juce::Colour(0xD8060709));
        g.fillRoundedRectangle(sw.rect.expanded(0.9f), 2.2f);
        if (!pressed) {
            g.setColour(juce::Colours::black.withAlpha(0.54f));
            g.fillRoundedRectangle(sw.rect.translated(1.8f, 2.4f), 2.2f);
        }

        juce::Colour topCol = col::kCapBlackTop;
        juce::Colour litCol = juce::Colour(0xFF3E434B);
        juce::Colour skirtCol = col::kCapBlackSkirt;
        if (sw.cap == CapStyle::Teal) {
            topCol = col::kCapTealTop;
            litCol = col::kCapTealLit;
            skirtCol = col::kCapTealSkirt;
        }
        if (sw.cap == CapStyle::Vermilion) {
            topCol = col::kCapStoreTop;
            litCol = col::kCapStoreLit;
            skirtCol = col::kCapStoreSkirt;
        }
        if (hovered)
            topCol = topCol.brighter(0.14f);

        // 4-sided chamfered Omron B3J cap body
        juce::ColourGradient bodyGrad(litCol, r.getX(), r.getY(), skirtCol, r.getRight(), r.getBottom(), false);
        g.setGradientFill(bodyGrad);
        g.fillRoundedRectangle(r, 2.0f);

        // Inner sculpted two-tier keycap plateau (~28% upper LED tier + lower finger concave)
        const auto inner = r.reduced(1.8f, 1.8f);
        const float stepY = inner.getY() + inner.getHeight() * 0.30f;

        g.setColour(topCol.darker(0.12f));
        g.fillRoundedRectangle(inner.getX(), inner.getY(), inner.getWidth(), stepY - inner.getY(), 1.2f);

        juce::ColourGradient lowerFace(topCol.brighter(0.08f), inner.getX(), stepY,
                                       topCol.darker(0.24f), inner.getRight(), inner.getBottom(), false);
        lowerFace.addColour(0.50, topCol.darker(0.10f));
        g.setGradientFill(lowerFace);
        g.fillRoundedRectangle(inner.getX(), stepY + 0.6f, inner.getWidth(), inner.getBottom() - stepY - 0.6f, 1.2f);

        // Subtle concave finger-dish highlight along bottom lip of Omron B3J keycap
        g.setColour(juce::Colours::white.withAlpha(0.11f));
        g.drawLine(inner.getX() + 1.5f, inner.getBottom() - 1.2f, inner.getRight() - 1.5f, inner.getBottom() - 1.2f, 0.7f);

        // Horizontal molded step ridge line between upper 28% tier and lower body
        g.setColour(juce::Colours::black.withAlpha(0.42f));
        g.drawLine(inner.getX() + 0.5f, stepY, inner.getRight() - 0.5f, stepY, 0.8f);
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.drawLine(inner.getX() + 0.5f, stepY + 0.9f, inner.getRight() - 0.5f, stepY + 0.9f, 0.7f);

        // Top-left bevel catchlight
        g.setColour(juce::Colours::white.withAlpha(hovered ? 0.34f : 0.20f));
        g.drawLine(r.getX() + 1.5f, r.getY() + 0.8f, r.getRight() - 1.5f, r.getY() + 0.8f, 0.85f);
        g.drawLine(r.getX() + 0.8f, r.getY() + 1.5f, r.getX() + 0.8f, r.getBottom() - 1.5f, 0.75f);

        // All 10 LED caps house a uniform round 3mm ruby-red LED dome centered in upper 28% tier
        if (sw.hasLed) {
            const juce::Point<float> ledPos(r.getCentreX(), (inner.getY() + stepY) * 0.5f);
            drawRubyLedDome(g, ledPos, 2.75f, ledStateForSwitch(sw.id));
        }
    }
}

void ProphetVsPanel::drawVectorJoystick(juce::Graphics& g) const {
    const auto c = joystickRect_.getCentre();
    const float maxTravel = 15.0f;
    const float jx = std::clamp(snap_.joyX, -1.0f, 1.0f);
    const float jy = std::clamp(snap_.joyY, -1.0f, 1.0f);

    // Subtle optional Mix Envelope trajectory & active voice dots when hovering or dragging joystick
    if (hoverJoystick_ || dragJoystick_) {
        const float trajR = 26.0f;
        juce::Path tp;
        for (int pt = 0; pt < 5; ++pt) {
            const float tx = c.x + snap_.mixEnvX[static_cast<size_t>(pt)] * trajR;
            const float ty = c.y - snap_.mixEnvY[static_cast<size_t>(pt)] * trajR;
            if (pt == 0) {
                tp.startNewSubPath(tx, ty);
                continue;
            }
            tp.lineTo(tx, ty);
        }
        g.setColour(col::kLcdLitCenter.withAlpha(0.45f));
        g.strokePath(tp, juce::PathStrokeType(1.1f));
    }

    // Polished chrome spherical gimbal ball seated inside dark circular steel well
    const float ballR = 15.6f;
    {
        juce::ColourGradient ballG(juce::Colour(0xFFF0F4F9), c.x - ballR * 0.48f, c.y - ballR * 0.56f,
                                   juce::Colour(0xFF171A20), c.x + ballR * 0.80f, c.y + ballR * 0.80f, true);
        ballG.addColour(0.32, col::kChromeLight);
        ballG.addColour(0.62, juce::Colour(0xFF6B7380));
        g.setGradientFill(ballG);
        g.fillEllipse(c.x - ballR, c.y - ballR, ballR * 2.0f, ballR * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.60f));
        g.fillEllipse(c.x - ballR * 0.52f, c.y - ballR * 0.58f, ballR * 0.44f, ballR * 0.28f);
    }

    // Offset tip of slender chrome rod & upward-tapering brushed-aluminum frustum cone
    const juce::Point<float> baseCenter(c.x + jx * (maxTravel * 0.52f), c.y - jy * (maxTravel * 0.52f));
    const juce::Point<float> tipCenter(c.x + jx * (maxTravel * 1.15f), c.y - jy * (maxTravel * 1.15f));

    // Soft cast shadow down-right onto gimbal well & steel panel
    g.setColour(juce::Colours::black.withAlpha(0.48f));
    g.fillEllipse(tipCenter.x - 10.5f + 5.0f, tipCenter.y - 10.5f + 7.2f, 21.0f, 21.0f);

    // Slender specular chrome rod connecting spherical gimbal ball to aluminum frustum base
    g.setColour(juce::Colour(0xFF2B3038));
    g.drawLine(c.x, c.y, baseCenter.x, baseCenter.y, 4.4f);
    g.setColour(col::kChromeLight);
    g.drawLine(c.x - 0.8f, c.y - 0.8f, baseCenter.x - 0.8f, baseCenter.y - 0.8f, 1.6f);

    // Upward-tapering brushed-aluminum frustum cone (wider cylindrical base collar tapering narrower upward)
    const float baseR = 11.4f;
    const float topR  = 6.9f;
    {
        juce::ColourGradient collarG(col::kChromeLight, baseCenter.x - baseR * 0.7f, baseCenter.y - baseR * 0.7f,
                                     juce::Colour(0xFF3E444E), baseCenter.x + baseR * 0.85f, baseCenter.y + baseR * 0.85f, false);
        collarG.addColour(0.36, juce::Colour(0xFFBCC4CF));
        collarG.addColour(0.74, juce::Colour(0xFF636B78));
        g.setGradientFill(collarG);
        g.fillEllipse(baseCenter.x - baseR, baseCenter.y - baseR, baseR * 2.0f, baseR * 2.0f);
        g.setColour(juce::Colours::black.withAlpha(0.62f));
        g.drawEllipse(baseCenter.x - baseR, baseCenter.y - baseR, baseR * 2.0f, baseR * 2.0f, 0.9f);
    }

    // Tangential conical wall bridging wider base collar to smaller top circular disc
    {
        const float dx = tipCenter.x - baseCenter.x;
        const float dy = tipCenter.y - baseCenter.y;
        const float dist = std::hypot(dx, dy);
        if (dist > 0.4f) {
            const float nx = -dy / dist;
            const float ny =  dx / dist;
            juce::Path coneBody;
            coneBody.startNewSubPath(baseCenter.x + nx * baseR, baseCenter.y + ny * baseR);
            coneBody.lineTo(tipCenter.x + nx * topR, tipCenter.y + ny * topR);
            coneBody.lineTo(tipCenter.x - nx * topR, tipCenter.y - ny * topR);
            coneBody.lineTo(baseCenter.x - nx * baseR, baseCenter.y - ny * baseR);
            coneBody.closeSubPath();
            juce::ColourGradient flankG(juce::Colour(0xFFE2E8F0), baseCenter.x - baseR, baseCenter.y - baseR,
                                        juce::Colour(0xFF454C58), baseCenter.x + baseR, baseCenter.y + baseR, false);
            flankG.addColour(0.45, juce::Colour(0xFFA2ABB8));
            g.setGradientFill(flankG);
            g.fillPath(coneBody);
        }
    }

    // Narrower flat chamfered brushed-aluminum top circular disc with lathe highlight
    {
        juce::ColourGradient topG(juce::Colour(0xFFF3F6FA), tipCenter.x - topR * 0.7f, tipCenter.y - topR * 0.7f,
                                  juce::Colour(0xFF838C9A), tipCenter.x + topR * 0.8f, tipCenter.y + topR * 0.8f, false);
        topG.addColour(0.45, juce::Colour(0xFFC8D0DA));
        g.setGradientFill(topG);
        g.fillEllipse(tipCenter.x - topR, tipCenter.y - topR, topR * 2.0f, topR * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.72f));
        g.drawEllipse(tipCenter.x - topR, tipCenter.y - topR, topR * 2.0f, topR * 2.0f, 0.95f);
        g.setColour(juce::Colours::black.withAlpha(0.18f));
        g.drawEllipse(tipCenter.x - topR * 0.65f, tipCenter.y - topR * 0.65f, topR * 1.30f, topR * 1.30f, 0.65f);
    }

    if (hoverJoystick_ || dragJoystick_) {
        g.setColour((dragJoystick_ ? col::kLcdLitCenter : col::kSeqBlueLit).withAlpha(0.55f));
        g.drawEllipse(tipCenter.x - baseR - 1.5f, tipCenter.y - baseR - 1.5f,
                      (baseR + 1.5f) * 2.0f, (baseR + 1.5f) * 2.0f, 1.1f);
    }
}

void ProphetVsPanel::drawDataEntryPaddle(juce::Graphics& g) const {
    const float cx = dataSliderRect_.getCentreX();
    const float slotTop = dataSliderRect_.getY() + 14.0f;
    const float slotBot = dataSliderRect_.getBottom() - 16.0f;
    const float norm = std::clamp(snap_.dataSlider, 0.0f, 1.0f);
    const float py = slotBot - norm * (slotBot - slotTop);
    const juce::Rectangle<float> cap(cx - 14.5f, py - 9.5f, 29.0f, 19.0f);

    // Down-right studio cast shadow
    g.setColour(juce::Colours::black.withAlpha(0.58f));
    g.fillRoundedRectangle(cap.translated(2.4f, 3.6f), 2.5f);

    // Wide matte-black wedge paddle handle
    juce::ColourGradient body(juce::Colour(0xFF343840), cap.getX(), cap.getY(),
                              juce::Colour(0xFF101215), cap.getX(), cap.getBottom(), false);
    body.addColour(0.46, juce::Colour(0xFF21242A));
    body.addColour(0.54, juce::Colour(0xFF0E1013));
    g.setGradientFill(body);
    g.fillRoundedRectangle(cap, 2.2f);

    // Signature twin bright silver/white horizontal top ridge lines on the Prophet VS paddle
    g.setColour(col::kChromeLight.withAlpha(0.86f));
    g.fillRect(cap.getX() + 2.5f, cap.getCentreY() - 2.2f, cap.getWidth() - 5.0f, 1.2f);
    g.setColour(col::kChromeMid.withAlpha(0.76f));
    g.fillRect(cap.getX() + 2.5f, cap.getCentreY() + 1.0f, cap.getWidth() - 5.0f, 1.2f);

    g.setColour((dragDataSlider_ ? col::kLcdLitCenter : (hoverDataSlider_ ? col::kSeqBlueLit : juce::Colours::white.withAlpha(0.18f))));
    g.drawRoundedRectangle(cap.reduced(0.4f), 2.2f, (dragDataSlider_ || hoverDataSlider_) ? 1.1f : 0.7f);
}

void ProphetVsPanel::drawCartridgePortDynamic(juce::Graphics& g) const {
    // Deep recessed metal slot housing with seated 1986 molded RAM Cartridge spine
    g.setColour(juce::Colour(0xFF050608));
    g.fillRoundedRectangle(cartPortRect_.reduced(1.0f), 2.0f);

    const auto cart = cartPortRect_.reduced(5.5f, 4.5f);
    // Cast shadow beneath slightly protruding molded ABS cartridge pull-lip
    g.setColour(juce::Colours::black.withAlpha(0.75f));
    g.fillRoundedRectangle(cart.translated(1.5f, 2.0f), 2.0f);

    // Molded matte charcoal-black ABS cartridge body
    juce::ColourGradient cartG(juce::Colour(0xFF2D3138), cart.getX(), cart.getY(),
                               juce::Colour(0xFF14161A), cart.getX(), cart.getBottom(), false);
    cartG.addColour(0.18, juce::Colour(0xFF252930));
    g.setGradientFill(cartG);
    g.fillRoundedRectangle(cart, 2.0f);

    // Top-left molded plastic edge bevel catchlight
    g.setColour(juce::Colours::white.withAlpha(0.22f));
    g.drawLine(cart.getX() + 1.5f, cart.getY() + 0.8f, cart.getRight() - 1.5f, cart.getY() + 0.8f, 0.85f);

    // Tactile molded grip ribs on left & right shoulders of the cartridge pull-edge
    for (int side = 0; side < 2; ++side) {
        const float gx = (side == 0) ? (cart.getX() + 5.0f) : (cart.getRight() - 15.0f);
        for (int rib = 0; rib < 4; ++rib) {
            const float ry = cart.getY() + 5.0f + static_cast<float>(rib) * 3.8f;
            g.setColour(juce::Colours::black.withAlpha(0.58f));
            g.fillRect(gx, ry, 10.0f, 1.2f);
            g.setColour(juce::Colours::white.withAlpha(0.12f));
            g.fillRect(gx, ry + 1.2f, 10.0f, 0.7f);
        }
    }

    // Center electric-blue cartridge spine badge + silkscreened RAM CARTRIDGE legend
    const auto badge = cart.reduced(19.0f, 3.0f);
    g.setColour(snap_.ledCart ? col::kSeqBlueLit : col::kSeqBlue);
    g.fillRect(badge.getX(), badge.getY(), badge.getWidth(), 2.8f);
    g.setColour(snap_.ledCart ? col::kInkBright : col::kInkMain.withAlpha(0.85f));
    g.setFont(FontStore::get(FontRole::BoldItalic, 8.0f));
    g.drawText(snap_.ledCart ? "RAM CART [ON]" : "RAM CARTRIDGE",
               badge.withTrimmedTop(3.5f), juce::Justification::centred, false);

    if (hoverCartPort_) {
        g.setColour(col::kSeqBlueLit.withAlpha(0.80f));
        g.drawRoundedRectangle(cartPortRect_.reduced(0.5f), 2.0f, 1.0f);
    }
}

void ProphetVsPanel::drawRoutingMatrixActiveDots(juce::Graphics& g) const {
    const auto r = routingMatrixRect_;
    const float gridX = r.getX() + 58.0f;
    const float gridY = r.getY() + 48.0f;
    const float cellW = 14.0f;
    const float cellH = 12.5f;

    for (int row = 0; row < 7; ++row) {
        for (int colIdx = 0; colIdx < 7; ++colIdx) {
            if (!kRoutingDotExists[row][colIdx])
                continue;
            if (!pvsparams::isRoutingCellActive(snap_.editRam.data(), row, colIdx))
                continue;
            const float cx = gridX + (static_cast<float>(colIdx) + 0.5f) * cellW;
            const float cy = gridY + (static_cast<float>(row) + 0.5f) * cellH;
            // Subtle warm-aqua telemetry glow indicating active patch routing
            g.setColour(col::kLcdLitCenter.withAlpha(0.28f));
            g.fillEllipse(cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
            g.setColour(col::kLcdLitCenter);
            g.fillEllipse(cx - 2.3f, cy - 2.3f, 4.6f, 4.6f);
        }
    }
}

// Authentic 1986 Prophet VS Pitch & Mod wheels: smooth semi-gloss solid-black thermoplastic drums
// with single deep half-round U-shaped concave thumb scoop emerging directly from narrow steel slots.
void ProphetVsPanel::drawProphetWheel(juce::Graphics& g, juce::Rectangle<float> slotRect,
                                      float norm01, bool centerOrigin, bool hovered, bool dragging) const {
    // Narrow rectangular cutout cut directly into flat matte-black powder-coated steel (no bezel/dish)
    g.setColour(juce::Colour(0xFF040507));
    g.fillRoundedRectangle(slotRect.expanded(1.2f, 1.2f), 2.0f);

    // Subtle top-left cut-steel edge highlight & inner wall shadow
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.drawLine(slotRect.getX() - 1.0f, slotRect.getBottom() + 1.4f,
               slotRect.getRight() + 1.0f, slotRect.getBottom() + 1.4f, 0.9f);
    g.drawLine(slotRect.getRight() + 1.4f, slotRect.getY() - 1.0f,
               slotRect.getRight() + 1.4f, slotRect.getBottom() + 1.0f, 0.9f);

    const auto wheel = slotRect.reduced(1.5f, 3.0f);
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(wheel.toNearestInt());

    // Smooth semi-gloss solid-black molded thermoplastic drum cylinder (zero knurling/ribs/neon)
    {
        juce::ColourGradient cylV(juce::Colour(0xFF07080A), wheel.getX(), wheel.getY(),
                                  juce::Colour(0xFF060709), wheel.getX(), wheel.getBottom(), false);
        cylV.addColour(0.16, juce::Colour(0xFF1A1D22));
        cylV.addColour(0.36, juce::Colour(0xFF393D45)); // studio top-left 11 o'clock specular crest
        cylV.addColour(0.54, juce::Colour(0xFF21242A));
        cylV.addColour(0.80, juce::Colour(0xFF0F1115));
        g.setGradientFill(cylV);
        g.fillRect(wheel);

        // Subtle horizontal curvature roll-off across beveled solid-black drum face
        juce::ColourGradient cylH(juce::Colours::white.withAlpha(0.14f), wheel.getX(), wheel.getCentreY(),
                                  juce::Colours::black.withAlpha(0.45f), wheel.getRight(), wheel.getCentreY(), false);
        cylH.addColour(0.28, juce::Colours::white.withAlpha(0.05f));
        cylH.addColour(0.75, juce::Colours::transparentBlack);
        g.setGradientFill(cylH);
        g.fillRect(wheel);
    }

    // Razor-sharp semi-gloss specular rim catchlights along left & right beveled drum edges
    g.setColour(juce::Colour(0xFF7C8492).withAlpha(0.62f));
    g.fillRect(wheel.getX() + 0.5f, wheel.getY() + 2.0f, 1.2f, wheel.getHeight() - 4.0f);
    g.setColour(juce::Colour(0xFF545B66).withAlpha(0.40f));
    g.fillRect(wheel.getRight() - 1.6f, wheel.getY() + 4.0f, 1.0f, wheel.getHeight() - 8.0f);

    // Iconic Prophet VS single deep half-round U-shaped concave thumb scoop rotated cleanly in perspective
    // Pitch Wheel: centerOrigin=true (0.5 -> angle 0); Mod Wheel: centerOrigin=false (0.0 rests rolled down).
    const float angle = centerOrigin
        ? ((0.5f - std::clamp(norm01, 0.0f, 1.0f)) * 2.15f)
        : ((0.58f - std::clamp(norm01, 0.0f, 1.0f)) * 1.95f);
    const float radiusY = wheel.getHeight() * 0.45f;
    const float notchY = wheel.getCentreY() + std::sin(angle) * radiusY;
    const float foreshorten = std::max(0.22f, std::cos(angle));
    const float notchH = 19.0f * foreshorten;
    const juce::Rectangle<float> scoop(wheel.getX() + 1.0f, notchY - notchH * 0.5f, wheel.getWidth() - 2.0f, notchH);

    // Deep concave U-cavity shading with curved inner thumb-scoop bowl
    juce::ColourGradient cavity(juce::Colour(0xFF020305), scoop.getX(), scoop.getY(),
                                juce::Colour(0xFF313640), scoop.getX(), scoop.getBottom(), false);
    cavity.addColour(0.28, juce::Colour(0xFF050608));
    cavity.addColour(0.68, juce::Colour(0xFF13161C));
    cavity.addColour(0.90, juce::Colour(0xFF282D36));
    g.setGradientFill(cavity);
    g.fillRoundedRectangle(scoop, std::min(5.5f, notchH * 0.45f));

    // Curved inner wall depth shadow on left/right of U-scoop cutout
    juce::ColourGradient sideWall(juce::Colours::black.withAlpha(0.65f), scoop.getX(), scoop.getCentreY(),
                                  juce::Colours::black.withAlpha(0.75f), scoop.getRight(), scoop.getCentreY(), false);
    sideWall.addColour(0.22, juce::Colours::transparentBlack);
    sideWall.addColour(0.78, juce::Colours::transparentBlack);
    g.setGradientFill(sideWall);
    g.fillRoundedRectangle(scoop, std::min(5.5f, notchH * 0.45f));

    // Crisp semi-gloss specular beveled rim highlights along upper & lower U-scoop lips
    g.setColour(juce::Colours::black.withAlpha(0.88f));
    g.drawLine(scoop.getX() + 0.8f, scoop.getY() + 0.4f, scoop.getRight() - 0.8f, scoop.getY() + 0.4f, 1.15f);
    g.setColour(juce::Colour(0xFFB4BCCB).withAlpha(0.82f * foreshorten));
    g.drawLine(scoop.getX() + 1.0f, scoop.getBottom() - 0.5f, scoop.getRight() - 1.0f, scoop.getBottom() - 0.5f, 1.35f);
    g.setColour(juce::Colours::white.withAlpha(0.36f * foreshorten));
    g.drawLine(scoop.getX() + 1.5f, scoop.getY() - 0.9f, scoop.getRight() - 1.5f, scoop.getY() - 0.9f, 1.0f);

    // Top & bottom slot recess occlusion shadows
    juce::ColourGradient topOcc(juce::Colours::black.withAlpha(0.88f), wheel.getX(), wheel.getY(),
                                juce::Colours::transparentBlack, wheel.getX(), wheel.getY() + 15.0f, false);
    g.setGradientFill(topOcc);
    g.fillRect(wheel.getX(), wheel.getY(), wheel.getWidth(), 15.0f);

    juce::ColourGradient botOcc(juce::Colours::transparentBlack, wheel.getX(), wheel.getBottom() - 16.0f,
                                juce::Colours::black.withAlpha(0.90f), wheel.getX(), wheel.getBottom(), false);
    g.setGradientFill(botOcc);
    g.fillRect(wheel.getX(), wheel.getBottom() - 16.0f, wheel.getWidth(), 16.0f);

    if (hovered || dragging) {
        g.setColour((dragging ? col::kLcdLitCenter : col::kSeqBlueLit).withAlpha(0.45f));
        g.drawRect(wheel.reduced(0.4f), 0.9f);
    }
}

void ProphetVsPanel::drawWheelBay(juce::Graphics& g) const {
    const float pitchNorm = std::clamp((snap_.pitchWheel + 1.0f) * 0.5f, 0.0f, 1.0f);
    const float modNorm   = std::clamp(snap_.modWheel, 0.0f, 1.0f);
    drawProphetWheel(g, pitchWheelRect_, pitchNorm, true,  hoverPitchWheel_, dragPitchWheel_);
    drawProphetWheel(g, modWheelRect_,   modNorm,   false, hoverModWheel_,   dragModWheel_);
}

void ProphetVsPanel::drawKeybed(juce::Graphics& g) const {
    const auto r = keybedRect_;
    const float feltH = 6.5f;
    const float keysY = r.getY() + feltH;
    const float keysH = r.getHeight() - feltH;

    // Authentic BLACK dust felt tucked cleanly beneath folded matte-black steel overhang (zero red felt!)
    g.setColour(juce::Colour(0xFF090A0C));
    g.fillRect(r.getX(), r.getY(), r.getWidth(), feltH);
    g.setColour(juce::Colour(0xFF17191E));
    g.drawLine(r.getX(), r.getY() + feltH - 0.8f, r.getRight(), r.getY() + feltH - 0.8f, 0.8f);

    // 36 white keys across C2..C7 (MIDI 36..96)
    constexpr int kNumWhite = 36;
    const float wkW = r.getWidth() / static_cast<float>(kNumWhite);
    const float bkW = wkW * 0.60f;
    const float bkH = keysH * 0.62f;

    int whiteIdx = 0;
    for (int midi = 36; midi <= 96; ++midi) {
        if (isBlackPitchClass(midi % 12))
            continue;
        const float x = r.getX() + static_cast<float>(whiteIdx) * wkW;
        const bool held = snap_.heldNotes[static_cast<size_t>(midi)];
        const juce::Rectangle<float> kr(x + 0.45f, keysY, wkW - 0.9f, keysH);

        // Warm-ivory sculpted synth-action key with realistic top overhang shade & depressed contact shading
        juce::ColourGradient wg(held ? juce::Colour(0xFFD0DCE4) : juce::Colour(0xFFDCD8CC),
                                kr.getX(), kr.getY(),
                                held ? juce::Colour(0xFFE3EDF3) : juce::Colour(0xFFF4F1E8),
                                kr.getX(), kr.getBottom() - 10.0f, false);
        wg.addColour(0.14, held ? juce::Colour(0xFFDAE6EE) : juce::Colour(0xFFECE9DF));
        g.setGradientFill(wg);
        g.fillRoundedRectangle(kr, 2.2f);

        // Front lip thickness bevel with warm ivory top edge highlight
        const float lipH = held ? 4.2f : 8.0f;
        g.setColour(held ? juce::Colour(0xFFA2BAC9) : juce::Colour(0xFFC0B9A9));
        g.fillRoundedRectangle(kr.getX(), kr.getBottom() - lipH, kr.getWidth(), lipH, 1.8f);
        g.setColour(juce::Colours::white.withAlpha(held ? 0.16f : 0.42f));
        g.drawLine(kr.getX() + 1.0f, kr.getBottom() - lipH, kr.getRight() - 1.0f, kr.getBottom() - lipH, 0.85f);

        // Refined electric-blue subtle active-key indicator lip (replaces loud v1 mint fill)
        if (held) {
            g.setColour(col::kSeqBlueLit.withAlpha(0.85f));
            g.fillRoundedRectangle(kr.getX() + 3.0f, kr.getBottom() - lipH - 4.0f, kr.getWidth() - 6.0f, 3.0f, 1.2f);
        }

        // Crisp inter-key shadow seam
        g.setColour(juce::Colour(0xFF1A1C20));
        g.drawLine(x, keysY, x, kr.getBottom() - 2.0f, 0.85f);
        ++whiteIdx;
    }

    // 25 glossy beveled piano-black sharps with asymmetrical SHIFT[12] offsets
    whiteIdx = 0;
    for (int midi = 36; midi <= 96; ++midi) {
        const int pc = midi % 12;
        if (!isBlackPitchClass(pc)) {
            ++whiteIdx;
            continue;
        }
        const float boundaryX = r.getX() + static_cast<float>(whiteIdx) * wkW;
        const float shiftPx = kBlackKeyShift[pc] * bkW;
        const float x = boundaryX - bkW * 0.5f + shiftPx;
        const bool held = snap_.heldNotes[static_cast<size_t>(midi)];
        const juce::Rectangle<float> br(x, keysY, bkW, bkH);

        // Cast shadow onto adjacent white key to the right
        g.setColour(juce::Colours::black.withAlpha(held ? 0.24f : 0.42f));
        g.fillRoundedRectangle(br.translated(2.2f, 3.2f), 2.0f);

        // Beveled obsidian body
        juce::ColourGradient bBody(juce::Colour(0xFF2B2F36), br.getX(), br.getY(),
                                   juce::Colour(0xFF0A0B0E), br.getRight(), br.getBottom(), false);
        g.setGradientFill(bBody);
        g.fillRoundedRectangle(br, 2.0f);

        // Elevated glossy top playing facet
        const auto topFacet = br.reduced(2.2f, 2.0f).withTrimmedBottom(held ? 6.0f : 11.0f);
        juce::ColourGradient bTop(held ? juce::Colour(0xFF263B4D) : juce::Colour(0xFF343841),
                                  topFacet.getX(), topFacet.getY(),
                                  held ? juce::Colour(0xFF15202B) : juce::Colour(0xFF15171C),
                                  topFacet.getRight(), topFacet.getBottom(), false);
        g.setGradientFill(bTop);
        g.fillRoundedRectangle(topFacet, 1.5f);

        // Top-left specular catchlight along sharp bevel
        g.setColour(juce::Colours::white.withAlpha(0.22f));
        g.drawLine(topFacet.getX() + 1.0f, topFacet.getY() + 0.6f,
                   topFacet.getX() + 1.0f, topFacet.getBottom() - 1.0f, 0.8f);

        if (held) {
            g.setColour(col::kLcdLitCenter.withAlpha(0.90f));
            g.fillRoundedRectangle(topFacet.getX() + 2.0f, topFacet.getBottom() - 3.5f,
                                   topFacet.getWidth() - 4.0f, 2.6f, 1.0f);
        }
    }

    // Overhead folded steel panel cast shadow across upper edge of all 61 keys
    juce::ColourGradient overSh(juce::Colours::black.withAlpha(0.55f), r.getX(), keysY,
                                juce::Colours::transparentBlack, r.getX(), keysY + 13.0f, false);
    g.setGradientFill(overSh);
    g.fillRect(r.getX(), keysY, r.getWidth(), 13.0f);
}

void ProphetVsPanel::paint(juce::Graphics& g) {
    ++paintCount_;
    const float physScale = g.getInternalContext().getPhysicalPixelScaleFactor();
    ensureStaticCache(physScale);

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kLogicalW);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(currentLogicalH());
    g.addTransform(juce::AffineTransform::scale(scaleX, scaleY));

    // Blit pre-baked static powder-coat faceplate & 3U hardware programmer (y = 0..1068)
    g.drawImage(staticBg_, juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(kLogicalW), static_cast<float>(kCompactH)),
                juce::RectanglePlacement::stretchToFit);

    // Top integrated studio utility bar
    drawUtilityBar(g);

    // Dynamic 1986 Prophet VS emissive displays, tactile switches, analog controls, wheels & keybed
    drawLcdDisplay(g);
    draw7SegProgramDisplay(g);
    drawOmronSwitches(g);
    drawVectorJoystick(g);

    drawProphetKnob(g, balanceKnobRect_.getCentre(), 22.0f,
                    std::clamp((snap_.stereoBal + 1.0f) * 0.5f, 0.0f, 1.0f),
                    true, hoverBalance_, dragBalance_, 11);
    drawProphetKnob(g, masterVolKnobRect_.getCentre(), 22.0f,
                    std::clamp(snap_.masterVol, 0.0f, 1.0f),
                    false, hoverMasterVol_, dragMasterVol_, 11);
    drawDataEntryPaddle(g);
    drawCartridgePortDynamic(g);
    drawRoutingMatrixActiveDots(g);
    programmer_.paintDynamic(g, snap_, hoverProgPot_, dragProgPot_, hoverProgBtn_, heldProgBtn_,
                             hoverProgEnc_, dragProgEnc_, hoverProgOledCol_);
    drawWheelBay(g);
    drawKeybed(g);

    // Collapsible Prophet VS Full Parameter Editor Deck (y = 1068..1624)
    if (editorExpanded_)
        editorDeck_.paint(g, snap_, steelTile_, hoverEditorSlot_, dragEditorSlot_, dragMixPt_);
}

void ProphetVsPanel::resized() {
    layoutUnisonStrip();
}

void ProphetVsPanel::layoutUnisonStrip() {
    unisonStrip_.setBounds(0, 0,
                           juce::roundToInt(unisonRect_.getWidth()),
                           juce::roundToInt(unisonRect_.getHeight()));
    const float sx = static_cast<float>(std::max(1, getWidth())) / static_cast<float>(kLogicalW);
    const float sy = static_cast<float>(std::max(1, getHeight())) / static_cast<float>(std::max(1, currentLogicalH()));
    unisonStrip_.setTransform(
        juce::AffineTransform::translation(unisonRect_.getX(), unisonRect_.getY())
            .scaled(sx, sy));
}

int ProphetVsPanel::hitTestSwitch(juce::Point<float> lp) const noexcept {
    for (size_t i = 0; i < switches_.size(); ++i) {
        if (switches_[i].rect.expanded(2.0f, 2.0f).contains(lp))
            return static_cast<int>(i);
    }
    return -1;
}

int ProphetVsPanel::hitTestKeybed(juce::Point<float> lp) const noexcept {
    if (!keybedRect_.contains(lp))
        return -1;
    const float keysY = keybedRect_.getY() + 6.5f;
    if (lp.y < keysY)
        return -1;
    const float keysH = keybedRect_.getHeight() - 6.5f;
    constexpr int kNumWhite = 36;
    const float wkW = keybedRect_.getWidth() / static_cast<float>(kNumWhite);
    const float bkW = wkW * 0.60f;
    const float bkH = keysH * 0.62f;

    // Black keys first
    if (lp.y <= keysY + bkH) {
        int whiteIdx = 0;
        for (int midi = 36; midi <= 96; ++midi) {
            const int pc = midi % 12;
            if (!isBlackPitchClass(pc)) {
                ++whiteIdx;
                continue;
            }
            const float x = keybedRect_.getX() + static_cast<float>(whiteIdx) * wkW - bkW * 0.5f + kBlackKeyShift[pc] * bkW;
            if (lp.x >= x && lp.x <= x + bkW)
                return midi;
        }
    }

    // White keys fallback
    const int targetWhite = std::clamp(static_cast<int>((lp.x - keybedRect_.getX()) / wkW), 0, kNumWhite - 1);
    int wCount = 0;
    for (int midi = 36; midi <= 96; ++midi) {
        if (isBlackPitchClass(midi % 12))
            continue;
        if (wCount == targetWhite)
            return midi;
        ++wCount;
    }
    return -1;
}

int ProphetVsPanel::velocityForKeybedY(float ly) const noexcept {
    const float keysY = keybedRect_.getY() + 6.5f;
    const float keysH = std::max(1.0f, keybedRect_.getHeight() - 6.5f);
    const float frac = std::clamp((ly - keysY) / keysH, 0.0f, 1.0f);
    return std::clamp(static_cast<int>(std::lround(44.0f + frac * 83.0f)), 44, 127);
}

void ProphetVsPanel::beginActiveGesture(juce::RangedAudioParameter* primary,
                                        juce::RangedAudioParameter* secondary) {
    endActiveGestures();
    activeGestureParam1_ = primary;
    activeGestureParam2_ = secondary;
    if (activeGestureParam1_ != nullptr)
        activeGestureParam1_->beginChangeGesture();
    if (activeGestureParam2_ != nullptr && activeGestureParam2_ != activeGestureParam1_)
        activeGestureParam2_->beginChangeGesture();
}

void ProphetVsPanel::endActiveGestures() {
    if (activeGestureParam2_ != nullptr && activeGestureParam2_ != activeGestureParam1_)
        activeGestureParam2_->endChangeGesture();
    if (activeGestureParam1_ != nullptr)
        activeGestureParam1_->endChangeGesture();
    activeGestureParam1_ = nullptr;
    activeGestureParam2_ = nullptr;
}

void ProphetVsPanel::applyEditorParam(pvsparams::ParamId id, int rawVal) {
    const auto& s = pvsparams::spec(id);
    const int clamped = pvsparams::clampParam(s, rawVal);
    const size_t idx = static_cast<size_t>(id);
    if (snap_.paramValues[idx] == clamped)
        return;
    snap_.paramValues[idx] = clamped;
    pvsparams::writeParamToWorkRam(s, snap_.editRam.data(), clamped);
    proc_.uiSetSynthParam(id, clamped, true);
    if (!snapshotOverrideActive_)
        snap_ = proc_.getUiSnapshot();
    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
    repaint();
}

void ProphetVsPanel::applyDiscreteEditorParam(pvsparams::ParamId id, int rawVal) {
    const auto& s = pvsparams::spec(id);
    const int clamped = pvsparams::clampParam(s, rawVal);
    const bool hadOverride = proc_.midiCc().clearOverride(s.apvtsId);
    if (!hadOverride && snap_.getParamValue(id) == clamped)
        return;
    auto* p = proc_.apvts().getParameter(s.apvtsId);
    if (p != nullptr)
        p->beginChangeGesture();
    if (hadOverride && snap_.getParamValue(id) == clamped) {
        proc_.uiSetSynthParam(id, clamped, true);
        if (!snapshotOverrideActive_)
            snap_ = proc_.getUiSnapshot();
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
    } else {
        applyEditorParam(id, clamped);
    }
    if (p != nullptr)
        p->endChangeGesture();
}

void ProphetVsPanel::stepProgrammerEncoder(int encIdx, int stepDir, bool insideActiveGesture) {
    if (encIdx < 0 || encIdx >= ProphetVsProgrammer::kEncoderCount || stepDir == 0)
        return;
    programmer_.stepEncoderAngle(encIdx, static_cast<float>(stepDir));
    const auto bindings = programmer_.currentEncoderBindings(snap_);
    const auto& b = bindings[static_cast<size_t>(encIdx)];

    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::EnvLoopGroup) {
        programmer_.setEnvLoopGroup((programmer_.envLoopGroup() + (stepDir > 0 ? 1 : 2)) % 3);
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ArpPage) {
        programmer_.setArpPage(programmer_.arpPage() + (stepDir > 0 ? 1 : -1));
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ModPage) {
        programmer_.setModPage(programmer_.modPage() + (stepDir > 0 ? 1 : -1));
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ModSource) {
        programmer_.setModSource((programmer_.modSource() + (stepDir > 0 ? 1 : 6)) % 7);
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
        return;
    }
    if (programmer_.peekActive()) {
        lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
        repaint();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ProgBank
        || b.action == ProphetVsProgrammer::EncoderBinding::Action::PrefsCart) {
        proc_.uiSetCartridgeActive(!snap_.ledCart);
        refreshSnapshot();
        if (callbacks_.onPatchOrBankChanged)
            callbacks_.onPatchOrBankChanged();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ProgTens) {
        const int next = (proc_.getCurrentProgram() + (stepDir > 0 ? 10 : 90)) % 100;
        proc_.uiSelectProgram(next);
        refreshSnapshot();
        if (callbacks_.onPatchOrBankChanged)
            callbacks_.onPatchOrBankChanged();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ProgOnes) {
        const int next = (proc_.getCurrentProgram() + (stepDir > 0 ? 1 : 99)) % 100;
        proc_.uiSelectProgram(next);
        refreshSnapshot();
        if (callbacks_.onPatchOrBankChanged)
            callbacks_.onPatchOrBankChanged();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ProgInit) {
        proc_.initPatch();
        refreshSnapshot();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::PrefsDac) {
        const bool next = !snap_.authenticDac;
        auto* p = proc_.apvts().getParameter("authenticDac");
        if (p != nullptr) p->beginChangeGesture();
        proc_.uiSetAuthenticDac(next, true);
        if (p != nullptr) p->endChangeGesture();
        refreshSnapshot();
        return;
    }
    if (b.action == ProphetVsProgrammer::EncoderBinding::Action::Param) {
        const auto& s = pvsparams::spec(b.paramId);
        const int cur = snap_.getParamValue(b.paramId);
        const int next = pvsparams::clampParam(s, cur + stepDir);
        if (insideActiveGesture) {
            applyEditorParam(b.paramId, next);
            return;
        }
        applyDiscreteEditorParam(b.paramId, next);
    }
}

void ProphetVsPanel::stepEditorParamByWheel(pvsparams::ParamId id, float deltaY, bool fine) {
    if (deltaY == 0.0f)
        return;
    const auto& s = pvsparams::spec(id);
    const int cur = snap_.getParamValue(id);
    const int span = s.maxVal - s.minVal;
    const int step = fine ? 1 : ((span >= 64) ? 2 : 1);
    const int dir = (deltaY > 0.0f) ? 1 : -1;
    const int next = pvsparams::clampParam(s, cur + dir * step);
    if (next == cur)
        return;
    applyDiscreteEditorParam(id, next);
}

void ProphetVsPanel::applyContinuousHostParam(const juce::String& apvtsId, float rawVal,
                                              const std::function<void(float)>& applyFn) {
    const bool hadOverride = proc_.midiCc().clearOverride(apvtsId);
    auto* p = proc_.apvts().getParameter(apvtsId);
    if (p == nullptr) {
        applyFn(rawVal);
        return;
    }
    const float targetNorm = p->convertTo0to1(rawVal);
    if (!hadOverride && std::abs(p->getValue() - targetNorm) < 1e-5f)
        return;
    p->beginChangeGesture();
    applyFn(rawVal);
    p->endChangeGesture();
}

void ProphetVsPanel::handleFaceplateButtonPress(const SwitchSpec& sw, bool shiftHeld) {
    // Support authentic OS r1.2 [ENTER] + key combos via Shift+click (in addition to multi-hold).
    if (shiftHeld) {
        if (sw.id == pvs::ButtonId::Key0 || sw.id == pvs::ButtonId::Key1 || sw.id == pvs::ButtonId::Key2
            || sw.id == pvs::ButtonId::Key7 || sw.id == pvs::ButtonId::Key8 || sw.id == pvs::ButtonId::Key9
            || sw.id == pvs::ButtonId::EditWaveform) {
            proc_.uiPressCombo(pvs::ButtonId::Enter, sw.id);
            refreshSnapshot();
            return;
        }
    }
    proc_.uiSetButtonHeld(sw.id, true);
    if (!snap_.romLoaded)
        proc_.uiTapButton(sw.id, 30);
    refreshSnapshot();
}

void ProphetVsPanel::openParamContextMenuForTesting(const juce::String& paramId,
                                                    juce::Rectangle<float> anchorLogical) {
    openUnifiedParamMenu({ paramId }, anchorLogical);
}

// Unified Right-click / Alt-click menu: "Lock Param", "MIDI Learn", "MIDI Unlearn", "CC Assignment", and "Value" (zero padlocks).
void ProphetVsPanel::buildUnifiedParamMenu(const std::vector<juce::String>& paramIds,
                                           juce::PopupMenu& root,
                                           std::vector<std::vector<float>>& allVals) const {
    allVals.clear();
    if (paramIds.empty())
        return;

    if (paramIds.size() == 1u) {
        const juce::String& pid = paramIds.front();
        proc_.midiCc().addLockMenuItem(root, pid, 1);

        const bool learning = proc_.midiCc().isLearning(pid);
        const int assigned = proc_.midiCc().assignment(pid);
        root.addItem(6, learning ? "Cancel MIDI Learn" : "MIDI Learn", true, learning);
        if (assigned >= 0)
            root.addItem(7, "MIDI Unlearn (CC " + juce::String(assigned) + ")");

        juce::PopupMenu ccSub;
        proc_.midiCc().addMenuItems(ccSub, pid, 10000);
        root.addSubMenu("CC Assignment", ccSub);

        juce::PopupMenu valSub;
        allVals.resize(1u);
        proc_.midiCc().addValueMenuItems(valSub, pid, allVals[0], 20000);
        root.addSubMenu("Value", valSub);
        return;
    }

    // Multi-parameter control (e.g., Vector Joystick X & Y, Analog Unison Model/Body/Vintage)
    juce::PopupMenu lockSub;
    juce::PopupMenu learnSub;
    juce::PopupMenu unlearnSub;
    juce::PopupMenu ccSub;
    juce::PopupMenu valSub;
    allVals.assign(paramIds.size(), {});
    for (size_t i = 0; i < paramIds.size(); ++i) {
        auto* p = proc_.apvts().getParameter(paramIds[i]);
        const juce::String name = (p != nullptr) ? p->getName(64) : paramIds[i];
        lockSub.addItem(static_cast<int>(i) + 1, name, true, proc_.midiCc().isLocked(paramIds[i]));
        learnSub.addItem(1000 + static_cast<int>(i), name, true, proc_.midiCc().isLearning(paramIds[i]));
        if (const int cc = proc_.midiCc().assignment(paramIds[i]); cc >= 0)
            unlearnSub.addItem(2000 + static_cast<int>(i), name + " (CC " + juce::String(cc) + ")");
        juce::PopupMenu ccP;
        proc_.midiCc().addMenuItems(ccP, paramIds[i], 10001 + static_cast<int>(i) * 130);
        ccSub.addSubMenu(name, ccP);
        juce::PopupMenu valP;
        proc_.midiCc().addValueMenuItems(valP, paramIds[i], allVals[i], 20000 + static_cast<int>(i) * 100);
        valSub.addSubMenu(name, valP);
    }
    root.addSubMenu("Lock Param", lockSub);
    root.addSubMenu("MIDI Learn", learnSub);
    if (unlearnSub.getNumItems() > 0)
        root.addSubMenu("MIDI Unlearn", unlearnSub);
    root.addSubMenu("CC Assignment", ccSub);
    root.addSubMenu("Value", valSub);
}

void ProphetVsPanel::openUnifiedParamMenu(const std::vector<juce::String>& paramIds,
                                          juce::Rectangle<float> anchorLogical) {
    if (paramIds.empty())
        return;
    juce::PopupMenu root;
    root.setLookAndFeel(&popupLaf_);
    std::vector<std::vector<float>> allVals;
    buildUnifiedParamMenu(paramIds, root, allVals);

    if (paramIds.size() == 1u) {
        const juce::String& pid = paramIds.front();
        const auto vals = allVals.empty() ? std::vector<float>{} : allVals[0];
        ++openMenuCount_;
        root.showMenuAsync(
            juce::PopupMenu::Options()
                .withTargetScreenArea(logicalToScreenRect(anchorLogical))
                .withDeletionCheck(*this),
            [safe = juce::Component::SafePointer<ProphetVsPanel>(this), pid, vals](int sel) {
                if (safe == nullptr)
                    return;
                safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
                if (sel <= 0)
                    return;
                if (safe->proc_.midiCc().applyLockMenuItem(pid, sel, 1))
                    return;
                if (sel == 6) {
                    if (safe->proc_.midiCc().isLearning(pid)) {
                        safe->proc_.midiCc().cancelLearn();
                        return;
                    }
                    safe->proc_.midiCc().startLearn(pid, safe.getComponent());
                    return;
                }
                if (sel == 7) {
                    if (safe->proc_.midiCc().assignment(pid) != -1) {
                        safe->proc_.midiCc().assignCc(pid, -1);
                        safe->proc_.updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
                    }
                    return;
                }
                if (safe->proc_.midiCc().applyMenuItem(pid, sel, 10000, safe.getComponent()))
                    return;
                const int valIdx = sel - 20000;
                if (valIdx >= 0 && valIdx < static_cast<int>(vals.size())) {
                    auto* p = safe->proc_.apvts().getParameter(pid);
                    if (p != nullptr && (safe->proc_.midiCc().hasOverride(pid)
                                         || std::abs(p->getValue() - vals[static_cast<size_t>(valIdx)]) >= 1e-4f)) {
                        safe->proc_.midiCc().applyValueMenuItem(pid, sel, vals, 20000);
                        safe->refreshSnapshot();
                    }
                }
            });
        return;
    }

    ++openMenuCount_;
    root.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetScreenArea(logicalToScreenRect(anchorLogical))
            .withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this), paramIds, allVals](int sel) {
            if (safe == nullptr)
                return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
            if (sel <= 0)
                return;
            if (sel >= 20000) {
                const size_t idx = static_cast<size_t>((sel - 20000) / 100);
                const int valIdx = (sel - 20000) % 100;
                if (idx < paramIds.size() && valIdx >= 0 && valIdx < static_cast<int>(allVals[idx].size())) {
                    auto* p = safe->proc_.apvts().getParameter(paramIds[idx]);
                    if (p != nullptr && (safe->proc_.midiCc().hasOverride(paramIds[idx])
                                         || std::abs(p->getValue() - allVals[idx][static_cast<size_t>(valIdx)]) >= 1e-4f)) {
                        safe->proc_.midiCc().applyValueMenuItem(paramIds[idx], sel, allVals[idx],
                                                                20000 + static_cast<int>(idx) * 100);
                        safe->refreshSnapshot();
                    }
                }
                return;
            }
            if (sel >= 10000) {
                const size_t idx = static_cast<size_t>((sel - 10000) / 130);
                if (idx < paramIds.size())
                    safe->proc_.midiCc().applyMenuItem(paramIds[idx], sel, 10001 + static_cast<int>(idx) * 130,
                                                       safe.getComponent());
                return;
            }
            if (sel >= 2000) {
                const size_t idx = static_cast<size_t>(sel - 2000);
                if (idx < paramIds.size() && safe->proc_.midiCc().assignment(paramIds[idx]) != -1) {
                    safe->proc_.midiCc().assignCc(paramIds[idx], -1);
                    safe->proc_.updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
                }
                return;
            }
            if (sel >= 1000) {
                const size_t idx = static_cast<size_t>(sel - 1000);
                if (idx < paramIds.size()) {
                    if (safe->proc_.midiCc().isLearning(paramIds[idx])) {
                        safe->proc_.midiCc().cancelLearn();
                        return;
                    }
                    safe->proc_.midiCc().startLearn(paramIds[idx], safe.getComponent());
                }
                return;
            }
            const size_t idx = static_cast<size_t>(sel - 1);
            if (idx < paramIds.size())
                safe->proc_.midiCc().applyLockMenuItem(paramIds[idx], 1, 1);
        });
}

void ProphetVsPanel::openBankMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&popupLaf_);
    const auto& banks = OpenAmProphetVsProcessor::bundledBanks();

    menu.addSectionHeader("Active Bank Target");
    menu.addItem(1, "Internal NVRAM (00-99)", true, !snap_.ledCart);
    menu.addItem(2, "Virtual RAM Cartridge (00-99)", true, snap_.ledCart);
    menu.addSeparator();

    menu.addSectionHeader("Load Pre-Bundled Bank -> Internal NVRAM");
    for (size_t i = 0; i < banks.size(); ++i)
        menu.addItem(100 + static_cast<int>(i), banks[i].displayName, true, !snap_.ledCart && snap_.activeBankIdx == static_cast<int>(i));

    menu.addSeparator();
    menu.addSectionHeader("Load Pre-Bundled Bank -> Virtual RAM Cartridge");
    for (size_t i = 0; i < banks.size(); ++i)
        menu.addItem(200 + static_cast<int>(i), banks[i].displayName, true, snap_.ledCart && snap_.activeCartBankIdx == static_cast<int>(i));

    menu.addSeparator();
    menu.addItem(300, "Open Full Patch Browser...");

    ++openMenuCount_;
    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetScreenArea(logicalToScreenRect(getBankButtonRect()))
            .withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](int sel) {
            if (safe == nullptr)
                return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
            if (sel <= 0)
                return;
            if (sel == 1) { safe->proc_.uiSetCartridgeActive(false); safe->refreshSnapshot(); return; }
            if (sel == 2) { safe->proc_.uiSetCartridgeActive(true);  safe->refreshSnapshot(); return; }
            if (sel == 300) {
                if (safe->callbacks_.onOpenPatchBrowser)
                    safe->callbacks_.onOpenPatchBrowser();
                return;
            }
            if (sel >= 100 && sel < 200) {
                safe->proc_.loadBundledBank(sel - 100, false);
                safe->proc_.uiSetCartridgeActive(false);
                safe->refreshSnapshot();
                if (safe->callbacks_.onPatchOrBankChanged)
                    safe->callbacks_.onPatchOrBankChanged();
                return;
            }
            if (sel >= 200 && sel < 300) {
                safe->proc_.loadBundledBank(sel - 200, true);
                safe->proc_.uiSetCartridgeActive(true);
                safe->refreshSnapshot();
                if (safe->callbacks_.onPatchOrBankChanged)
                    safe->callbacks_.onPatchOrBankChanged();
            }
        });
}

void ProphetVsPanel::openSaveSysexMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&popupLaf_);
    menu.addItem(1, "Export Current Program (169 B .syx)");
    menu.addItem(2, "Export All-100 Program Bank (16,405 B .syx)");
    menu.addItem(3, "Export All-32 User Waves (12,293 B .syx)");

    ++openMenuCount_;
    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetScreenArea(logicalToScreenRect(getTopActionRect(ActSaveSyx)))
            .withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](int sel) {
            if (safe == nullptr)
                return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
            if (sel >= 1 && sel <= 3)
                safe->openSysexSaveChooser(sel);
        });
}

void ProphetVsPanel::openCartridgeMenu() {
    juce::PopupMenu menu;
    menu.setLookAndFeel(&popupLaf_);
    menu.addItem(1, snap_.ledCart ? "Switch to Internal NVRAM" : "Switch to Virtual RAM Cartridge");
    menu.addSeparator();
    menu.addItem(2, "Load Cartridge Image (.bin)...");
    menu.addItem(3, "Export Cartridge Image (.bin)...");

    ++openMenuCount_;
    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetScreenArea(logicalToScreenRect(cartPortRect_))
            .withDeletionCheck(*this),
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](int sel) {
            if (safe == nullptr)
                return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
            if (sel == 1) { safe->proc_.uiSetCartridgeActive(!safe->snap_.ledCart); safe->refreshSnapshot(); return; }
            if (sel == 2) { safe->openCartridgeImportChooser(); return; }
            if (sel == 3) { safe->openCartridgeExportChooser(); }
        });
}

void ProphetVsPanel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Prophet VS ROM (.bin / .rom / .zip)", juce::File(), "*.bin;*.BIN;*.rom;*.zip");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            juce::String status;
            if (f.existsAsFile()) {
                safe->proc_.loadRomFile(f, status);
                safe->refreshSnapshot();
            }
        });
}

void ProphetVsPanel::openSysexImportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import Prophet VS SysEx / MIDI Bank (.syx / .mid / .zip)", juce::File(), "*.syx;*.SYX;*.mid;*.MID;*.zip");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            juce::String status;
            if (f.existsAsFile()) {
                safe->proc_.loadSysexFile(f, status);
                safe->refreshSnapshot();
                if (safe->callbacks_.onPatchOrBankChanged)
                    safe->callbacks_.onPatchOrBankChanged();
            }
        });
}

void ProphetVsPanel::openSysexSaveChooser(int mode) {
    const juce::String title = (mode == 1) ? "Export Current Program (.syx)"
                             : (mode == 2 ? "Export All-100 Program Bank (.syx)"
                                          : "Export All-32 User Waves (.syx)");
    fileChooser_ = std::make_unique<juce::FileChooser>(title, juce::File(), "*.syx");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this), mode](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto dest = fc.getResult();
            if (dest == juce::File())
                return;
            juce::String msg;
            if (mode == 1) { safe->proc_.exportCurrentProgramSysex(dest, msg); return; }
            if (mode == 2) { safe->proc_.exportProgramBankSysex(dest, msg); return; }
            safe->proc_.exportWaveBankSysex(dest, msg);
        });
}

void ProphetVsPanel::openCartridgeImportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Load Virtual RAM Cartridge (.bin)", juce::File(), "*.bin;*.BIN");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                safe->proc_.loadCartridgeFile(f);
                safe->refreshSnapshot();
            }
        });
}

void ProphetVsPanel::openCartridgeExportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export Virtual RAM Cartridge (.bin)", juce::File(), "*.bin");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<ProphetVsPanel>(this)](const juce::FileChooser& fc) {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            if (f != juce::File())
                safe->proc_.exportCartridgeFile(f);
        });
}

void ProphetVsPanel::mouseDown(const juce::MouseEvent& e) {
    const auto lp = toLogical(e.position);
    const bool menuTrig = isMenuTrigger(e);

    // 1. Slim Studio Utility Bar (y = 0..34)
    if (lp.y < static_cast<float>(kUtilityH)) {
        if (getEditorToggleRect().contains(lp)) {
            if (!menuTrig)
                setEditorExpanded(!editorExpanded_);
            return;
        }
        if (getTopActionRect(ActDacMode).contains(lp)) {
            if (menuTrig) {
                openUnifiedParamMenu({ "authenticDac" }, getTopActionRect(ActDacMode));
                return;
            }
            const bool next = !snap_.authenticDac;
            auto* p = proc_.apvts().getParameter("authenticDac");
            if (p != nullptr) p->beginChangeGesture();
            proc_.uiSetAuthenticDac(next, true);
            if (p != nullptr) p->endChangeGesture();
            refreshSnapshot();
            return;
        }
        if (menuTrig)
            return;

        if (getBankButtonRect().contains(lp)) { openBankMenu(); return; }
        if (getPatchStepRect(false).contains(lp)) {
            heldPatchStep_ = 0;
            patchStepHoldTicks_ = 0;
            proc_.uiSelectProgram((proc_.getCurrentProgram() + 99) % 100);
            refreshSnapshot();
            if (callbacks_.onPatchOrBankChanged) callbacks_.onPatchOrBankChanged();
            return;
        }
        if (getPatchStepRect(true).contains(lp)) {
            heldPatchStep_ = 1;
            patchStepHoldTicks_ = 0;
            proc_.uiSelectProgram((proc_.getCurrentProgram() + 1) % 100);
            refreshSnapshot();
            if (callbacks_.onPatchOrBankChanged) callbacks_.onPatchOrBankChanged();
            return;
        }
        if (getPatchBannerRect().contains(lp)) {
            if (callbacks_.onOpenPatchBrowser) callbacks_.onOpenPatchBrowser();
            return;
        }
        if (getTopActionRect(ActLoadRom).contains(lp))   { openRomChooser(); return; }
        if (getTopActionRect(ActImportSyx).contains(lp)) { openSysexImportChooser(); return; }
        if (getTopActionRect(ActSaveSyx).contains(lp))   { openSaveSysexMenu(); return; }
        if (getTopActionRect(ActVector).contains(lp))    { if (callbacks_.onToggleVectorOverlay) callbacks_.onToggleVectorOverlay(); return; }
        if (getTopActionRect(ActAbA).contains(lp))       { proc_.selectAbSlot(0); refreshSnapshot(); return; }
        if (getTopActionRect(ActAbB).contains(lp))       { proc_.selectAbSlot(1); refreshSnapshot(); return; }
        if (getTopActionRect(ActUndo).contains(lp))      { proc_.performUndo(); refreshSnapshot(); return; }
        if (getTopActionRect(ActRedo).contains(lp))      { proc_.performRedo(); refreshSnapshot(); return; }
        if (getTopActionRect(ActSettings).contains(lp))  { if (callbacks_.onOpenSettings) callbacks_.onOpenSettings(); return; }
        if (getTopActionRect(ActPanic).contains(lp))     { releaseAllPerformanceInputs(); proc_.uiPanicAllNotesOff(); refreshSnapshot(); return; }
        return;
    }

    // 2. Collapsible Full Parameter Editor Deck (y = 1068..1624)
    if (editorExpanded_ && lp.y >= ProphetVsEditorDeck::kDeckTopY) {
        const int mixPt = editorDeck_.hitTestMixPoint(lp, snap_);
        if (mixPt >= 0) {
            static constexpr pvsparams::ParamId kMixXIds[5] = {
                pvsparams::ParamId::MixX0, pvsparams::ParamId::MixX1, pvsparams::ParamId::MixX2,
                pvsparams::ParamId::MixX3, pvsparams::ParamId::MixX4
            };
            static constexpr pvsparams::ParamId kMixYIds[5] = {
                pvsparams::ParamId::MixY0, pvsparams::ParamId::MixY1, pvsparams::ParamId::MixY2,
                pvsparams::ParamId::MixY3, pvsparams::ParamId::MixY4
            };
            const auto& sx = pvsparams::spec(kMixXIds[mixPt]);
            const auto& sy = pvsparams::spec(kMixYIds[mixPt]);
            if (menuTrig) {
                openUnifiedParamMenu({ sx.apvtsId, sy.apvtsId }, editorDeck_.mixDiamondRect());
                return;
            }
            dragMixPt_ = mixPt;
            beginActiveGesture(proc_.apvts().getParameter(sx.apvtsId),
                               proc_.apvts().getParameter(sy.apvtsId));
            mouseDrag(e);
            return;
        }

        const int slotIdx = editorDeck_.hitTestParam(lp);
        if (slotIdx < 0)
            return;
        const auto& slot = editorDeck_.controlSlots()[static_cast<size_t>(slotIdx)];
        const auto& s = pvsparams::spec(slot.id);
        if (menuTrig) {
            openUnifiedParamMenu({ s.apvtsId }, slot.bounds);
            return;
        }
        if (s.kind == pvsparams::ControlKind::Toggle) {
            const int cur = snap_.getParamValue(slot.id);
            applyDiscreteEditorParam(slot.id, (cur == 0) ? 1 : 0);
            return;
        }
        if (s.kind == pvsparams::ControlKind::Menu) {
            juce::PopupMenu menu;
            menu.setLookAndFeel(&popupLaf_);
            const int cur = snap_.getParamValue(slot.id);
            for (int v = s.minVal; v <= s.maxVal; ++v)
                menu.addItem(v - s.minVal + 1, pvsparams::formatValue(s, v), true, v == cur);
            ++openMenuCount_;
            const auto pid = slot.id;
            const int minV = s.minVal;
            menu.showMenuAsync(
                juce::PopupMenu::Options()
                    .withTargetScreenArea(logicalToScreenRect(slot.bounds))
                    .withDeletionCheck(*this),
                [safe = juce::Component::SafePointer<ProphetVsPanel>(this), pid, minV](int sel) {
                    if (safe == nullptr)
                        return;
                    safe->openMenuCount_ = std::max(0, safe->openMenuCount_ - 1);
                    if (sel > 0)
                        safe->applyDiscreteEditorParam(pid, minV + sel - 1);
                });
            return;
        }
        dragEditorSlot_ = slotIdx;
        dragLastY_ = lp.y;
        dragAccumVal_ = static_cast<float>(snap_.getParamValue(slot.id));
        beginActiveGesture(proc_.apvts().getParameter(s.apvtsId));
        return;
    }

    // 2.5. Hardware 3U 19-inch Synth Programmer for Prophet VS above the keyboard (y = 426..804)
    if (lp.y >= ProphetVsProgrammer::kTopY && lp.y <= ProphetVsProgrammer::kBottomY) {
        const int potIdx = programmer_.hitTestPot(lp);
        if (potIdx >= 0) {
            const auto& pot = programmer_.pots()[static_cast<size_t>(potIdx)];
            if (menuTrig) {
                const auto ids = programmer_.menuParamIdsForPot(pot);
                if (!ids.empty())
                    openUnifiedParamMenu(ids, pot.hitRect);
                return;
            }
            programmer_.setMode(ProphetVsProgrammer::Mode::Play);
            programmer_.setFocusedPot(potIdx, snap_);
            lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
            repaint();
            if (programmer_.peekActive()) {
                dragProgPot_ = potIdx;
                dragLastY_ = lp.y;
                return;
            }
            if (programmer_.isPotNameCharActive(pot)) {
                dragProgPot_ = potIdx;
                dragLastY_ = lp.y;
                dragAccumVal_ = static_cast<float>(snap_.editRam[static_cast<size_t>(0x4E + pot.nameCharIdx)] & 31u);
                return;
            }
            const auto pid = programmer_.activeParamForPot(pot);
            const auto& s = pvsparams::spec(pid);
            dragProgPot_ = potIdx;
            dragLastY_ = lp.y;
            dragAccumVal_ = static_cast<float>(snap_.getParamValue(pid));
            beginActiveGesture(proc_.apvts().getParameter(s.apvtsId));
            return;
        }

        const int btnIdx = programmer_.hitTestButton(lp);
        if (btnIdx >= 0) {
            if (menuTrig) {
                if (programmer_.mode() == ProphetVsProgrammer::Mode::Mod && btnIdx < 4) {
                    pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
                    if (programmer_.modDestinationAtColumn(btnIdx, destId))
                        openUnifiedParamMenu({ pvsparams::spec(destId).apvtsId },
                                             programmer_.buttons()[static_cast<size_t>(btnIdx)].rect);
                }
                return;
            }
            heldProgBtn_ = btnIdx;
            if (programmer_.mode() == ProphetVsProgrammer::Mode::Mod && btnIdx < 4) {
                pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
                if (!programmer_.peekActive() && programmer_.modDestinationAtColumn(btnIdx, destId))
                    applyDiscreteEditorParam(destId, snap_.getParamValue(destId) == 0 ? 1 : 0);
                repaint();
                return;
            }
            const auto kind = programmer_.buttons()[static_cast<size_t>(btnIdx)].kind;
            if (kind == ProphetVsProgrammer::ButtonKind::SecondLeft)
                programmer_.setSecondLeft(!programmer_.secondLeft());
            if (kind == ProphetVsProgrammer::ButtonKind::SecondRight)
                programmer_.setSecondRight(!programmer_.secondRight());
            if (kind == ProphetVsProgrammer::ButtonKind::Peek)
                programmer_.setPeekActive(!programmer_.peekActive());
            if (kind == ProphetVsProgrammer::ButtonKind::Arp)
                programmer_.setMode(programmer_.mode() == ProphetVsProgrammer::Mode::Arp
                                        ? ProphetVsProgrammer::Mode::Play : ProphetVsProgrammer::Mode::Arp);
            if (kind == ProphetVsProgrammer::ButtonKind::Prefs)
                programmer_.setMode(programmer_.mode() == ProphetVsProgrammer::Mode::Prefs
                                        ? ProphetVsProgrammer::Mode::Play : ProphetVsProgrammer::Mode::Prefs);
            if (kind == ProphetVsProgrammer::ButtonKind::Program)
                programmer_.setMode(programmer_.mode() == ProphetVsProgrammer::Mode::Program
                                        ? ProphetVsProgrammer::Mode::Play : ProphetVsProgrammer::Mode::Program);
            if (kind == ProphetVsProgrammer::ButtonKind::Mod)
                programmer_.setMode(programmer_.mode() == ProphetVsProgrammer::Mode::Mod
                                        ? ProphetVsProgrammer::Mode::Play : ProphetVsProgrammer::Mode::Mod);
            lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
            repaint();
            return;
        }

        const int encIdx = programmer_.hitTestEncoder(lp);
        if (encIdx >= 0) {
            const auto bindings = programmer_.currentEncoderBindings(snap_);
            const auto& b = bindings[static_cast<size_t>(encIdx)];
            if (menuTrig) {
                if (b.action == ProphetVsProgrammer::EncoderBinding::Action::Param)
                    openUnifiedParamMenu({ pvsparams::spec(b.paramId).apvtsId },
                                         programmer_.encoderRects()[static_cast<size_t>(encIdx)]);
                return;
            }
            if (b.action == ProphetVsProgrammer::EncoderBinding::Action::ProgInit && !programmer_.peekActive()) {
                stepProgrammerEncoder(encIdx, 1, false);
                return;
            }
            dragProgEnc_ = encIdx;
            dragLastY_ = lp.y;
            dragProgEncAccum_ = 0.0f;
            if (!programmer_.peekActive() && b.action == ProphetVsProgrammer::EncoderBinding::Action::Param)
                beginActiveGesture(proc_.apvts().getParameter(pvsparams::spec(b.paramId).apvtsId));
            return;
        }

        const int oledCol = programmer_.hitTestOledColumn(lp);
        if (oledCol >= 0) {
            if (programmer_.mode() == ProphetVsProgrammer::Mode::Mod) {
                pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
                if (!programmer_.modDestinationAtColumn(oledCol, destId))
                    return;
                if (menuTrig) {
                    openUnifiedParamMenu({ pvsparams::spec(destId).apvtsId }, programmer_.oledRect());
                    return;
                }
                if (!programmer_.peekActive())
                    applyDiscreteEditorParam(destId, snap_.getParamValue(destId) == 0 ? 1 : 0);
                return;
            }
            const auto bindings = programmer_.currentEncoderBindings(snap_);
            const auto& b = bindings[static_cast<size_t>(oledCol)];
            if (menuTrig) {
                if (b.action == ProphetVsProgrammer::EncoderBinding::Action::Param)
                    openUnifiedParamMenu({ pvsparams::spec(b.paramId).apvtsId }, programmer_.oledRect());
                return;
            }
            if (b.action == ProphetVsProgrammer::EncoderBinding::Action::Param) {
                const auto& s = pvsparams::spec(b.paramId);
                const int cur = snap_.getParamValue(b.paramId);
                const int next = (cur >= s.maxVal) ? s.minVal : (cur + 1);
                if (!programmer_.peekActive())
                    applyDiscreteEditorParam(b.paramId, next);
                return;
            }
            stepProgrammerEncoder(oledCol, 1, false);
        }
        return;
    }

    // 3. Authentic 1986 Pitch & Mod Wheels
    if (pitchWheelRect_.expanded(4.0f, 4.0f).contains(lp)) {
        if (menuTrig)
            return;
        if (isShowing() || isOnDesktop())
            grabKeyboardFocus();
        dragPitchWheel_ = true;
        dragLastY_ = lp.y;
        dragAccumVal_ = snap_.pitchWheel;
        return;
    }
    if (modWheelRect_.expanded(4.0f, 4.0f).contains(lp)) {
        if (menuTrig) {
            openUnifiedParamMenu({ "modWheel" }, modWheelRect_);
            return;
        }
        if (isShowing() || isOnDesktop())
            grabKeyboardFocus();
        dragModWheel_ = true;
        dragLastY_ = lp.y;
        dragAccumVal_ = snap_.modWheel;
        beginActiveGesture(proc_.apvts().getParameter("modWheel"));
        return;
    }

    // 4. Playable 61-Key Black-Felt Keybed (vertical Y-axis velocity)
    const int midiNote = hitTestKeybed(lp);
    if (midiNote >= 0) {
        if (menuTrig)
            return;
        if (isShowing() || isOnDesktop())
            grabKeyboardFocus();
        if (mouseMidiNote_ >= 0 && mouseMidiNote_ != midiNote) {
            proc_.uiNoteOff(mouseMidiNote_);
            snap_.heldNotes[static_cast<size_t>(mouseMidiNote_)] = false;
        }
        mouseMidiNote_ = midiNote;
        const int vel = velocityForKeybedY(lp.y);
        proc_.uiNoteOn(midiNote, vel);
        snap_.heldNotes[static_cast<size_t>(midiNote)] = true;
        repaint();
        return;
    }

    // 5. Faceplate Analog Controls (Vector Joystick, Balance, Master Volume, Data Entry)
    if (joystickRect_.contains(lp)) {
        if (menuTrig) {
            openUnifiedParamMenu({ "joyX", "joyY" }, joystickRect_);
            return;
        }
        dragJoystick_ = true;
        beginActiveGesture(proc_.apvts().getParameter("joyX"),
                           proc_.apvts().getParameter("joyY"));
        mouseDrag(e);
        return;
    }
    if (balanceKnobRect_.expanded(4.0f).contains(lp)) {
        if (menuTrig) {
            openUnifiedParamMenu({ "stereoBal" }, balanceKnobRect_);
            return;
        }
        dragBalance_ = true;
        dragLastY_ = lp.y;
        dragAccumVal_ = snap_.stereoBal;
        beginActiveGesture(proc_.apvts().getParameter("stereoBal"));
        return;
    }
    if (masterVolKnobRect_.expanded(4.0f).contains(lp)) {
        if (menuTrig) {
            openUnifiedParamMenu({ "masterVol" }, masterVolKnobRect_);
            return;
        }
        dragMasterVol_ = true;
        dragLastY_ = lp.y;
        dragAccumVal_ = snap_.masterVol;
        beginActiveGesture(proc_.apvts().getParameter("masterVol"));
        return;
    }
    if (dataSliderRect_.expanded(4.0f).contains(lp)) {
        if (menuTrig) {
            openUnifiedParamMenu({ "dataSlider" }, dataSliderRect_);
            return;
        }
        dragDataSlider_ = true;
        dragLastY_ = lp.y;
        dragAccumVal_ = snap_.dataSlider;
        beginActiveGesture(proc_.apvts().getParameter("dataSlider"));
        return;
    }

    // 6. Far-right Cartridge Port
    if (cartPortRect_.expanded(4.0f).contains(lp)) {
        if (menuTrig) {
            openCartridgeMenu();
            return;
        }
        proc_.uiSetCartridgeActive(!snap_.ledCart);
        refreshSnapshot();
        return;
    }

    // 7. All-51 Omron B3J Tactile Switches
    const int swIdx = hitTestSwitch(lp);
    if (swIdx >= 0 && !menuTrig) {
        heldSwitchIdx_ = swIdx;
        handleFaceplateButtonPress(switches_[static_cast<size_t>(swIdx)], e.mods.isShiftDown());
    }
}

void ProphetVsPanel::mouseDrag(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto lp = toLogical(e.position);
    const float fineScale = e.mods.isShiftDown() ? 0.20f : 1.0f;

    if (dragMixPt_ >= 0 && dragMixPt_ < 5) {
        static constexpr pvsparams::ParamId kMixXIds[5] = {
            pvsparams::ParamId::MixX0, pvsparams::ParamId::MixX1, pvsparams::ParamId::MixX2,
            pvsparams::ParamId::MixX3, pvsparams::ParamId::MixX4
        };
        static constexpr pvsparams::ParamId kMixYIds[5] = {
            pvsparams::ParamId::MixY0, pvsparams::ParamId::MixY1, pvsparams::ParamId::MixY2,
            pvsparams::ParamId::MixY3, pvsparams::ParamId::MixY4
        };
        const auto pt = editorDeck_.screenToMixPoint(lp);
        const int ix = std::clamp(static_cast<int>(std::lround(pt.x * 63.0f)), -64, 63);
        const int iy = std::clamp(static_cast<int>(std::lround(pt.y * 63.0f)), -64, 63);
        applyEditorParam(kMixXIds[dragMixPt_], ix);
        applyEditorParam(kMixYIds[dragMixPt_], iy);
        return;
    }

    if (dragProgPot_ >= 0 && dragProgPot_ < ProphetVsProgrammer::kPotCount) {
        if (programmer_.peekActive()) {
            dragLastY_ = lp.y;
            return;
        }
        const auto& pot = programmer_.pots()[static_cast<size_t>(dragProgPot_)];
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        if (programmer_.isPotNameCharActive(pot)) {
            dragAccumVal_ = std::clamp(dragAccumVal_ + (dy * (31.0f / 120.0f) * fineScale), 0.0f, 31.0f);
            const int nextIdx = std::clamp(static_cast<int>(std::lround(dragAccumVal_)), 0, 31);
            if ((snap_.editRam[static_cast<size_t>(0x4E + pot.nameCharIdx)] & 31u) != static_cast<uint8_t>(nextIdx)) {
                proc_.uiSetProgramNameChar(pot.nameCharIdx, nextIdx);
                if (!snapshotOverrideActive_)
                    snap_ = proc_.getUiSnapshot();
                lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
                repaint();
            }
            return;
        }
        const auto pid = programmer_.activeParamForPot(pot);
        const auto& s = pvsparams::spec(pid);
        const float span = static_cast<float>(std::max(1, s.maxVal - s.minVal));
        const float sensitivity = (span / 130.0f) * fineScale;
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * sensitivity,
                                   static_cast<float>(s.minVal), static_cast<float>(s.maxVal));
        applyEditorParam(pid, static_cast<int>(std::lround(dragAccumVal_)));
        return;
    }

    if (dragProgEnc_ >= 0 && dragProgEnc_ < ProphetVsProgrammer::kEncoderCount) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragProgEncAccum_ += dy * fineScale;
        constexpr float kPxPerDetent = 9.0f;
        while (dragProgEncAccum_ >= kPxPerDetent) {
            dragProgEncAccum_ -= kPxPerDetent;
            stepProgrammerEncoder(dragProgEnc_, 1, true);
        }
        while (dragProgEncAccum_ <= -kPxPerDetent) {
            dragProgEncAccum_ += kPxPerDetent;
            stepProgrammerEncoder(dragProgEnc_, -1, true);
        }
        return;
    }

    if (dragEditorSlot_ >= 0 && dragEditorSlot_ < static_cast<int>(editorDeck_.controlSlots().size())) {
        const auto& slot = editorDeck_.controlSlots()[static_cast<size_t>(dragEditorSlot_)];
        const auto& s = pvsparams::spec(slot.id);
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        const float span = static_cast<float>(std::max(1, s.maxVal - s.minVal));
        const float sensitivity = (span / 130.0f) * fineScale;
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * sensitivity,
                                   static_cast<float>(s.minVal), static_cast<float>(s.maxVal));
        applyEditorParam(slot.id, static_cast<int>(std::lround(dragAccumVal_)));
        return;
    }

    if (dragPitchWheel_) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragAccumVal_ = std::clamp(dragAccumVal_ + (dy / 56.0f) * fineScale, -1.0f, 1.0f);
        snap_.pitchWheel = dragAccumVal_;
        proc_.uiSetPitchWheel(dragAccumVal_);
        repaint();
        return;
    }

    if (dragModWheel_) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragAccumVal_ = std::clamp(dragAccumVal_ + (dy / 96.0f) * fineScale, 0.0f, 1.0f);
        snap_.modWheel = dragAccumVal_;
        proc_.uiSetModWheel(dragAccumVal_, true);
        repaint();
        return;
    }

    if (mouseMidiNote_ >= 0) {
        const int nextNote = hitTestKeybed(lp);
        if (nextNote != mouseMidiNote_) {
            proc_.uiNoteOff(mouseMidiNote_);
            snap_.heldNotes[static_cast<size_t>(mouseMidiNote_)] = false;
            mouseMidiNote_ = nextNote;
            if (mouseMidiNote_ >= 0) {
                proc_.uiNoteOn(mouseMidiNote_, velocityForKeybedY(lp.y));
                snap_.heldNotes[static_cast<size_t>(mouseMidiNote_)] = true;
            }
            repaint();
        }
        return;
    }

    if (dragJoystick_) {
        const auto c = joystickRect_.getCentre();
        const float rad = 36.0f;
        float nx = (lp.x - c.x) / rad;
        float ny = (c.y - lp.y) / rad;
        if (e.mods.isShiftDown()) {
            nx = snap_.joyX + (nx - snap_.joyX) * 0.25f;
            ny = snap_.joyY + (ny - snap_.joyY) * 0.25f;
        }
        const float l1 = std::abs(nx) + std::abs(ny);
        if (l1 > 1.0f) {
            nx /= l1;
            ny /= l1;
        }
        snap_.joyX = std::clamp(nx, -1.0f, 1.0f);
        snap_.joyY = std::clamp(ny, -1.0f, 1.0f);
        proc_.uiSetJoystick(snap_.joyX, snap_.joyY, true);
        repaint();
        return;
    }

    if (dragBalance_) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragAccumVal_ = std::clamp(dragAccumVal_ + (dy / 80.0f) * fineScale, -1.0f, 1.0f);
        snap_.stereoBal = dragAccumVal_;
        proc_.uiSetStereoBalance(dragAccumVal_, true);
        repaint();
        return;
    }

    if (dragMasterVol_) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragAccumVal_ = std::clamp(dragAccumVal_ + (dy / 110.0f) * fineScale, 0.0f, 1.0f);
        snap_.masterVol = dragAccumVal_;
        proc_.uiSetMasterVolume(dragAccumVal_, true);
        repaint();
        return;
    }

    if (dragDataSlider_) {
        const float dy = dragLastY_ - lp.y;
        dragLastY_ = lp.y;
        dragAccumVal_ = std::clamp(dragAccumVal_ + (dy / 104.0f) * fineScale, 0.0f, 1.0f);
        snap_.dataSlider = dragAccumVal_;
        proc_.uiSetDataSlider(dragAccumVal_, true);
        repaint();
    }
}

void ProphetVsPanel::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    endActiveGestures();

    if (dragPitchWheel_) {
        dragPitchWheel_ = false;
        snap_.pitchWheel = 0.0f;
        proc_.uiSetPitchWheel(0.0f);
        repaint();
    }
    dragModWheel_ = false;
    dragJoystick_ = false;
    dragBalance_ = false;
    dragMasterVol_ = false;
    dragDataSlider_ = false;
    dragEditorSlot_ = -1;
    dragMixPt_ = -1;
    dragProgPot_ = -1;
    dragProgEnc_ = -1;
    if (heldProgBtn_ >= 0) {
        heldProgBtn_ = -1;
        repaint();
    }

    if (heldSwitchIdx_ >= 0 && heldSwitchIdx_ < static_cast<int>(switches_.size())) {
        proc_.uiSetButtonHeld(switches_[static_cast<size_t>(heldSwitchIdx_)].id, false);
        heldSwitchIdx_ = -1;
        repaint();
    }
    heldPatchStep_ = -1;
    patchStepHoldTicks_ = 0;

    if (mouseMidiNote_ >= 0) {
        proc_.uiNoteOff(mouseMidiNote_);
        snap_.heldNotes[static_cast<size_t>(mouseMidiNote_)] = false;
        mouseMidiNote_ = -1;
        repaint();
    }
}

void ProphetVsPanel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (isMenuTrigger(e))
        return;
    const auto lp = toLogical(e.position);

    // Clear any in-flight drag started on the second click before issuing double-click reset.
    endActiveGestures();
    dragEditorSlot_ = -1;
    dragMixPt_ = -1;
    dragProgPot_ = -1;
    dragProgEnc_ = -1;

    if (lp.y >= ProphetVsProgrammer::kTopY && lp.y <= ProphetVsProgrammer::kBottomY) {
        if (programmer_.peekActive())
            return;
        const int potIdx = programmer_.hitTestPot(lp);
        if (potIdx >= 0) {
            const auto& pot = programmer_.pots()[static_cast<size_t>(potIdx)];
            if (programmer_.isPotNameCharActive(pot))
                return;
            const auto pid = programmer_.activeParamForPot(pot);
            applyDiscreteEditorParam(pid, pvsparams::spec(pid).defaultVal);
            return;
        }
        const int encIdx = programmer_.hitTestEncoder(lp);
        if (encIdx >= 0) {
            const auto bindings = programmer_.currentEncoderBindings(snap_);
            const auto& b = bindings[static_cast<size_t>(encIdx)];
            if (b.action == ProphetVsProgrammer::EncoderBinding::Action::Param)
                applyDiscreteEditorParam(b.paramId, pvsparams::spec(b.paramId).defaultVal);
        }
        return;
    }

    if (editorExpanded_ && lp.y >= ProphetVsEditorDeck::kDeckTopY) {
        const int slotIdx = editorDeck_.hitTestParam(lp);
        if (slotIdx >= 0) {
            const auto& slot = editorDeck_.controlSlots()[static_cast<size_t>(slotIdx)];
            const auto& s = pvsparams::spec(slot.id);
            applyDiscreteEditorParam(slot.id, s.defaultVal);
        }
        return;
    }

    if (pitchWheelRect_.expanded(4.0f).contains(lp)) {
        snap_.pitchWheel = 0.0f;
        proc_.uiSetPitchWheel(0.0f);
        repaint();
        return;
    }
    if (modWheelRect_.expanded(4.0f).contains(lp)) {
        applyContinuousHostParam("modWheel", 0.0f, [this](float v) {
            snap_.modWheel = v;
            proc_.uiSetModWheel(v, true);
        });
        repaint();
        return;
    }
    if (joystickRect_.contains(lp)) {
        const bool hadX = proc_.midiCc().clearOverride("joyX");
        const bool hadY = proc_.midiCc().clearOverride("joyY");
        auto* px = proc_.apvts().getParameter("joyX");
        auto* py = proc_.apvts().getParameter("joyY");
        const bool movedX = hadX || std::abs(snap_.joyX) >= 1e-4f || (px != nullptr && std::abs(px->getValue() - 0.5f) >= 1e-4f);
        const bool movedY = hadY || std::abs(snap_.joyY) >= 1e-4f || (py != nullptr && std::abs(py->getValue() - 0.5f) >= 1e-4f);
        if (movedX || movedY) {
            if (movedX && px != nullptr) px->beginChangeGesture();
            if (movedY && py != nullptr) py->beginChangeGesture();
            snap_.joyX = 0.0f;
            snap_.joyY = 0.0f;
            proc_.uiSetJoystick(0.0f, 0.0f, true);
            if (movedY && py != nullptr) py->endChangeGesture();
            if (movedX && px != nullptr) px->endChangeGesture();
            repaint();
        }
        return;
    }
    if (balanceKnobRect_.expanded(4.0f).contains(lp)) {
        applyContinuousHostParam("stereoBal", 0.0f, [this](float v) {
            snap_.stereoBal = v;
            proc_.uiSetStereoBalance(v, true);
        });
        repaint();
        return;
    }
    if (masterVolKnobRect_.expanded(4.0f).contains(lp)) {
        applyContinuousHostParam("masterVol", 0.92f, [this](float v) {
            snap_.masterVol = v;
            proc_.uiSetMasterVolume(v, true);
        });
        repaint();
        return;
    }
    if (dataSliderRect_.expanded(4.0f).contains(lp)) {
        applyContinuousHostParam("dataSlider", 0.5f, [this](float v) {
            snap_.dataSlider = v;
            proc_.uiSetDataSlider(v, true);
        });
        repaint();
    }
}

void ProphetVsPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || wheel.deltaY == 0.0f)
        return;
    const auto lp = toLogical(e.position);
    const bool fine = e.mods.isShiftDown();

    // Patch banner wheel-to-step
    if (getPatchBannerRect().contains(lp) || getPatchStepRect(false).contains(lp) || getPatchStepRect(true).contains(lp)) {
        const int cur = proc_.getCurrentProgram();
        const int next = (wheel.deltaY > 0.0f) ? ((cur + 99) % 100) : ((cur + 1) % 100);
        proc_.uiSelectProgram(next);
        refreshSnapshot();
        if (callbacks_.onPatchOrBankChanged) callbacks_.onPatchOrBankChanged();
        return;
    }

    // Pitch Wheel strictly ignores scroll wheel (spring-return wheel must never latch on scroll).
    if (pitchWheelRect_.expanded(4.0f).contains(lp))
        return;

    // Mod Wheel steps +/-0.05 (Shift +/-0.01) with boundary no-op and 1:1 gesture.
    if (modWheelRect_.expanded(4.0f).contains(lp)) {
        const float step = fine ? 0.01f : 0.05f;
        const float next = std::clamp(snap_.modWheel + ((wheel.deltaY > 0.0f) ? step : -step), 0.0f, 1.0f);
        if (std::abs(next - snap_.modWheel) < 1e-5f)
            return;
        applyContinuousHostParam("modWheel", next, [this](float v) {
            snap_.modWheel = v;
            proc_.uiSetModWheel(v, true);
        });
        repaint();
        return;
    }

    if (balanceKnobRect_.expanded(4.0f).contains(lp)) {
        const float step = fine ? 0.02f : 0.08f;
        const float next = std::clamp(snap_.stereoBal + ((wheel.deltaY > 0.0f) ? step : -step), -1.0f, 1.0f);
        if (std::abs(next - snap_.stereoBal) < 1e-5f)
            return;
        applyContinuousHostParam("stereoBal", next, [this](float v) {
            snap_.stereoBal = v;
            proc_.uiSetStereoBalance(v, true);
        });
        repaint();
        return;
    }

    if (masterVolKnobRect_.expanded(4.0f).contains(lp)) {
        const float step = fine ? 0.01f : 0.05f;
        const float next = std::clamp(snap_.masterVol + ((wheel.deltaY > 0.0f) ? step : -step), 0.0f, 1.0f);
        if (std::abs(next - snap_.masterVol) < 1e-5f)
            return;
        applyContinuousHostParam("masterVol", next, [this](float v) {
            snap_.masterVol = v;
            proc_.uiSetMasterVolume(v, true);
        });
        repaint();
        return;
    }

    if (dataSliderRect_.expanded(4.0f).contains(lp)) {
        const float step = fine ? 0.01f : 0.04f;
        const float next = std::clamp(snap_.dataSlider + ((wheel.deltaY > 0.0f) ? step : -step), 0.0f, 1.0f);
        if (std::abs(next - snap_.dataSlider) < 1e-5f)
            return;
        applyContinuousHostParam("dataSlider", next, [this](float v) {
            snap_.dataSlider = v;
            proc_.uiSetDataSlider(v, true);
        });
        repaint();
        return;
    }

    if (lp.y >= ProphetVsProgrammer::kTopY && lp.y <= ProphetVsProgrammer::kBottomY) {
        const int potIdx = programmer_.hitTestPot(lp);
        if (potIdx >= 0) {
            const auto& pot = programmer_.pots()[static_cast<size_t>(potIdx)];
            programmer_.setMode(ProphetVsProgrammer::Mode::Play);
            programmer_.setFocusedPot(potIdx, snap_);
            if (programmer_.peekActive()) {
                lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
                repaint();
                return;
            }
            if (programmer_.isPotNameCharActive(pot)) {
                const int cur = static_cast<int>(snap_.editRam[static_cast<size_t>(0x4E + pot.nameCharIdx)] & 31u);
                const int next = std::clamp(cur + (wheel.deltaY > 0.0f ? 1 : -1), 0, 31);
                if (next != cur) {
                    proc_.uiSetProgramNameChar(pot.nameCharIdx, next);
                    if (!snapshotOverrideActive_)
                        snap_ = proc_.getUiSnapshot();
                    lastVisualHash_ = hashVisualSnapshot(snap_, editorExpanded_, deterministicRender_, programmer_.stateHash());
                    repaint();
                }
                return;
            }
            stepEditorParamByWheel(programmer_.activeParamForPot(pot), wheel.deltaY, fine);
            return;
        }
        const int encIdx = programmer_.hitTestEncoder(lp);
        if (encIdx >= 0) {
            stepProgrammerEncoder(encIdx, wheel.deltaY > 0.0f ? 1 : -1, false);
            return;
        }
        const int oledCol = programmer_.hitTestOledColumn(lp);
        if (oledCol >= 0)
            stepProgrammerEncoder(oledCol, wheel.deltaY > 0.0f ? 1 : -1, false);
        return;
    }

    if (editorExpanded_ && lp.y >= ProphetVsEditorDeck::kDeckTopY) {
        const int slotIdx = editorDeck_.hitTestParam(lp);
        if (slotIdx >= 0) {
            const auto& slot = editorDeck_.controlSlots()[static_cast<size_t>(slotIdx)];
            stepEditorParamByWheel(slot.id, wheel.deltaY, fine);
        }
    }
}

juce::String ProphetVsPanel::getTooltip() {
    if (hoverProgPot_ >= 0)
        return programmer_.tooltipForPot(hoverProgPot_);
    if (hoverProgBtn_ >= 0)
        return programmer_.tooltipForButton(hoverProgBtn_);
    if (hoverProgEnc_ >= 0)
        return programmer_.tooltipForEncoder(hoverProgEnc_, snap_);
    if (hoverProgOledCol_ >= 0) {
        if (programmer_.mode() == ProphetVsProgrammer::Mode::Mod) {
            pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
            if (programmer_.modDestinationAtColumn(hoverProgOledCol_, destId))
                return juce::String("OLED: Toggle ") + pvsparams::spec(destId).fullName;
        }
        return programmer_.tooltipForEncoder(hoverProgOledCol_, snap_);
    }
    if (hoverEditorSlot_ >= 0)
        return pvsparams::spec(editorDeck_.controlSlots()[static_cast<size_t>(hoverEditorSlot_)].id).fullName;
    if (hoverSwitch_ >= 0 && static_cast<size_t>(hoverSwitch_) < switches_.size()) {
        switch (switches_[static_cast<size_t>(hoverSwitch_)].id) {
            case pvs::ButtonId::SelectOsc:     return "Oscillator Select (A / B / C / D)";
            case pvs::ButtonId::SelectEnv:     return "Envelope Select (Mix / Filter / Amp)";
            case pvs::ButtonId::SelectLfo:     return "LFO Select (1 / 2)";
            case pvs::ButtonId::Enter:         return "Enter";
            case pvs::ButtonId::OscWave:       return "Oscillator Wave";
            case pvs::ButtonId::OscCoarse:     return "Oscillator Coarse Frequency";
            case pvs::ButtonId::OscFine:       return "Oscillator Fine Frequency";
            case pvs::ButtonId::FilterCutoff:  return "Filter Cutoff";
            case pvs::ButtonId::FilterRes:     return "Filter Resonance";
            case pvs::ButtonId::FilterEnvAmt:  return "Filter Envelope Amount";
            case pvs::ButtonId::EnvPoint:      return "Envelope Point Select";
            case pvs::ButtonId::EnvRate:       return "Envelope Rate";
            case pvs::ButtonId::EnvLevel:      return "Envelope Level";
            case pvs::ButtonId::EnvLoop:       return "Envelope Loop";
            case pvs::ButtonId::EnvRepeat:     return "Envelope Repeat";
            case pvs::ButtonId::LfoShape:      return "LFO Shape";
            case pvs::ButtonId::LfoRate:       return "LFO Rate";
            case pvs::ButtonId::ModSource:     return "Modulation Source Select";
            case pvs::ButtonId::ModDest:       return "Modulation Destination Select";
            case pvs::ButtonId::Unison:        return "Unison / Detune";
            case pvs::ButtonId::Glide:         return "Glide";
            case pvs::ButtonId::VoicePan:      return "Voice Pan";
            case pvs::ButtonId::ProgramVol:    return "Program Volume";
            case pvs::ButtonId::ChorusLeft:    return "Chorus Left";
            case pvs::ButtonId::ChorusRight:   return "Chorus Right";
            case pvs::ButtonId::ChorusRateDep: return "Chorus Rate / Depth";
            case pvs::ButtonId::EditWaveform:  return "Edit Waveform";
            case pvs::ButtonId::Name:          return "Program Name";
            case pvs::ButtonId::CompareMix:    return "Review Program";
            case pvs::ButtonId::Store:         return "Store Program";
            case pvs::ButtonId::Split:         return "Split Mode";
            case pvs::ButtonId::Link:          return "Link Select";
            case pvs::ButtonId::Double:        return "Double Mode";
            case pvs::ButtonId::Key0:          return "Program Digit 0";
            case pvs::ButtonId::Key1:          return "Program Digit 1";
            case pvs::ButtonId::Key2:          return "Program Digit 2";
            case pvs::ButtonId::Key3:          return "Program Digit 3";
            case pvs::ButtonId::Key4:          return "Program Digit 4";
            case pvs::ButtonId::Key5:          return "Program Digit 5";
            case pvs::ButtonId::Key6:          return "Program Digit 6";
            case pvs::ButtonId::Key7:          return "Program Digit 7";
            case pvs::ButtonId::Key8:          return "Program Digit 8";
            case pvs::ButtonId::Key9:          return "Program Digit 9";
            case pvs::ButtonId::CartInt:       return "Cartridge / Internal Bank";
            case pvs::ButtonId::ArpOn:         return "Arpeggiator On/Off / Rate";
            case pvs::ButtonId::ArpHold:       return "Arpeggiator Latch / Transpose";
            case pvs::ButtonId::ArpOptions:    return "Arpeggiator Option Select";
            case pvs::ButtonId::MidiChannels:  return "MIDI Channel L/R";
            case pvs::ButtonId::MidiOptions:   return "MIDI Option Select";
            case pvs::ButtonId::PitchWheelRng: return "Pitch Wheel Range";
            case pvs::ButtonId::MasterTune:    return "Master Tune";
        }
    }
    if (hoverTopAction_ >= 0) {
        switch (hoverTopAction_) {
            case ActLoadRom:   return "Load OS ROM";
            case ActImportSyx: return "Import SysEx";
            case ActSaveSyx:   return "Save SysEx";
            case ActDacMode:   return "DAC Mode (12-Bit / Linear)";
            case ActVector:    return "Vector Envelope Editor";
            case ActAbA:       return "A/B Compare Slot A";
            case ActAbB:       return "A/B Compare Slot B";
            case ActUndo:      return "Undo";
            case ActRedo:      return "Redo";
            case ActSettings:  return "Extended Settings";
            case ActPanic:     return "MIDI Panic";
            default:           break;
        }
    }
    if (hoverPatchStep_ == 0) return "Previous Program";
    if (hoverPatchStep_ == 1) return "Next Program";
    if (hoverBankBtn_)        return "Select Program Bank";
    if (hoverPatchBanner_)    return "Open Patch Library";
    if (hoverEditorToggle_)   return "Show / Hide Parameter Editor Deck";
    if (hoverCartPort_)       return "ROM / RAM Cartridge Slot";
    if (hoverJoystick_)       return "Vector Joystick";
    if (hoverPitchWheel_)     return "Pitch Wheel";
    if (hoverModWheel_)       return "Mod Wheel";
    if (hoverDataSlider_)     return "Data Entry Slider";
    if (hoverMasterVol_)      return "Master Volume";
    if (hoverBalance_)        return "Stereo Balance";
    return {};
}

void ProphetVsPanel::mouseMove(const juce::MouseEvent& e) {
    const auto lp = toLogical(e.position);

    int nextTop = -1;
    for (int i = 0; i < kTopActionCount; ++i) {
        if (getTopActionRect(i).contains(lp)) {
            nextTop = i;
            break;
        }
    }
    int nextStep = -1;
    if (getPatchStepRect(false).contains(lp)) nextStep = 0;
    if (getPatchStepRect(true).contains(lp))  nextStep = 1;

    const bool nextBank = getBankButtonRect().contains(lp);
    const bool nextBanner = getPatchBannerRect().contains(lp);
    const bool nextEdTog = getEditorToggleRect().contains(lp);
    const bool nextJoy = joystickRect_.contains(lp);
    const bool nextBal = balanceKnobRect_.expanded(4.0f).contains(lp);
    const bool nextVol = masterVolKnobRect_.expanded(4.0f).contains(lp);
    const bool nextData = dataSliderRect_.expanded(4.0f).contains(lp);
    const bool nextPitch = pitchWheelRect_.expanded(4.0f).contains(lp);
    const bool nextMod = modWheelRect_.expanded(4.0f).contains(lp);
    const bool nextCart = cartPortRect_.expanded(4.0f).contains(lp);
    int nextSw = -1;
    if (lp.y >= static_cast<float>(kUtilityH) && lp.y < ProphetVsProgrammer::kTopY)
        nextSw = hitTestSwitch(lp);
    const bool inProg = (lp.y >= ProphetVsProgrammer::kTopY && lp.y <= ProphetVsProgrammer::kBottomY);
    int nextProgPot = -1;
    if (inProg)
        nextProgPot = programmer_.hitTestPot(lp);
    int nextProgBtn = -1;
    if (inProg && nextProgPot < 0)
        nextProgBtn = programmer_.hitTestButton(lp);
    int nextProgEnc = -1;
    if (inProg && nextProgPot < 0 && nextProgBtn < 0)
        nextProgEnc = programmer_.hitTestEncoder(lp);
    int nextProgOled = -1;
    if (inProg && nextProgPot < 0 && nextProgBtn < 0 && nextProgEnc < 0)
        nextProgOled = programmer_.hitTestOledColumn(lp);
    int nextEdSlot = -1;
    if (editorExpanded_ && lp.y >= ProphetVsEditorDeck::kDeckTopY)
        nextEdSlot = editorDeck_.hitTestParam(lp);

    // Gate hover repaints strictly on hover-state transitions.
    const bool changed = (nextTop != hoverTopAction_) || (nextStep != hoverPatchStep_)
        || (nextBank != hoverBankBtn_) || (nextBanner != hoverPatchBanner_)
        || (nextEdTog != hoverEditorToggle_) || (nextJoy != hoverJoystick_)
        || (nextBal != hoverBalance_) || (nextVol != hoverMasterVol_)
        || (nextData != hoverDataSlider_) || (nextPitch != hoverPitchWheel_)
        || (nextMod != hoverModWheel_) || (nextCart != hoverCartPort_)
        || (nextSw != hoverSwitch_) || (nextProgPot != hoverProgPot_)
        || (nextProgBtn != hoverProgBtn_) || (nextProgEnc != hoverProgEnc_)
        || (nextProgOled != hoverProgOledCol_) || (nextEdSlot != hoverEditorSlot_);

    if (!changed)
        return;

    hoverTopAction_ = nextTop;
    hoverPatchStep_ = nextStep;
    hoverBankBtn_ = nextBank;
    hoverPatchBanner_ = nextBanner;
    hoverEditorToggle_ = nextEdTog;
    hoverJoystick_ = nextJoy;
    hoverBalance_ = nextBal;
    hoverMasterVol_ = nextVol;
    hoverDataSlider_ = nextData;
    hoverPitchWheel_ = nextPitch;
    hoverModWheel_ = nextMod;
    hoverCartPort_ = nextCart;
    hoverSwitch_ = nextSw;
    hoverProgPot_ = nextProgPot;
    hoverProgBtn_ = nextProgBtn;
    hoverProgEnc_ = nextProgEnc;
    hoverProgOledCol_ = nextProgOled;
    hoverEditorSlot_ = nextEdSlot;
    repaint();
}

void ProphetVsPanel::mouseExit(const juce::MouseEvent&) {
    const bool hadHover = (hoverTopAction_ >= 0) || (hoverPatchStep_ >= 0)
        || hoverBankBtn_ || hoverPatchBanner_ || hoverEditorToggle_
        || hoverJoystick_ || hoverBalance_ || hoverMasterVol_ || hoverDataSlider_
        || hoverPitchWheel_ || hoverModWheel_ || hoverCartPort_
        || (hoverSwitch_ >= 0) || (hoverProgPot_ >= 0) || (hoverProgBtn_ >= 0)
        || (hoverProgEnc_ >= 0) || (hoverProgOledCol_ >= 0) || (hoverEditorSlot_ >= 0);
    if (!hadHover)
        return;

    hoverTopAction_ = -1;
    hoverPatchStep_ = -1;
    hoverBankBtn_ = false;
    hoverPatchBanner_ = false;
    hoverEditorToggle_ = false;
    hoverJoystick_ = false;
    hoverBalance_ = false;
    hoverMasterVol_ = false;
    hoverDataSlider_ = false;
    hoverPitchWheel_ = false;
    hoverModWheel_ = false;
    hoverCartPort_ = false;
    hoverSwitch_ = -1;
    hoverProgPot_ = -1;
    hoverProgBtn_ = -1;
    hoverProgEnc_ = -1;
    hoverProgOledCol_ = -1;
    hoverEditorSlot_ = -1;
    repaint();
}

} // namespace pvsui
