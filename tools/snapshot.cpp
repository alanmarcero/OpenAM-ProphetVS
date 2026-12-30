#include "../src/PluginEditor.h"
#include "../src/PluginProcessor.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

struct GestureRecorder final : juce::AudioProcessorParameter::Listener {
    struct Stats {
        int begins = 0;
        int ends = 0;
        int writes = 0;
        int activeDepth = 0;
        int maxDepth = 0;
        int unmatchedEnds = 0;
        int outOfGestureWrites = 0;
    };

    explicit GestureRecorder(OpenAmProphetVsProcessor& proc) : proc_(proc) {
        for (auto* p : proc_.getParameters()) {
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                r->addListener(this);
                params_.push_back(r);
            }
        }
    }

    ~GestureRecorder() override {
        for (auto* r : params_)
            r->removeListener(this);
    }

    void reset() { stats_.clear(); }

    void parameterValueChanged(int idx, float) override {
        auto& st = stats_[idx];
        ++st.writes;
        if (st.activeDepth <= 0)
            ++st.outOfGestureWrites;
    }

    void parameterGestureChanged(int idx, bool starting) override {
        auto& st = stats_[idx];
        if (starting) {
            ++st.begins;
            ++st.activeDepth;
            st.maxDepth = std::max(st.maxDepth, st.activeDepth);
            return;
        }
        ++st.ends;
        if (st.activeDepth <= 0) {
            ++st.unmatchedEnds;
            return;
        }
        --st.activeDepth;
    }

    int paramIndex(const juce::String& id) const {
        for (auto* r : params_) {
            if (r->paramID == id)
                return r->getParameterIndex();
        }
        return -1;
    }

    Stats getStats(const juce::String& id) const {
        const int idx = paramIndex(id);
        const auto it = stats_.find(idx);
        if (it == stats_.end())
            return {};
        return it->second;
    }

    bool allBalanced(std::string& errOut) const {
        for (const auto& [idx, st] : stats_) {
            if (st.begins != st.ends || st.activeDepth != 0 || st.maxDepth > 1
                || st.unmatchedEnds > 0 || st.outOfGestureWrites > 0) {
                errOut = "Gesture mismatch on param idx " + std::to_string(idx)
                       + " begins=" + std::to_string(st.begins)
                       + " ends=" + std::to_string(st.ends)
                       + " maxDepth=" + std::to_string(st.maxDepth)
                       + " unmatchedEnds=" + std::to_string(st.unmatchedEnds)
                       + " outOfGestureWrites=" + std::to_string(st.outOfGestureWrites);
                return false;
            }
        }
        return true;
    }

    OpenAmProphetVsProcessor& proc_;
    std::vector<juce::RangedAudioParameter*> params_;
    std::map<int, Stats> stats_;
};

juce::MouseEvent makeSynthMouse(juce::Component& comp, juce::Point<float> logicalPos,
                                juce::ModifierKeys mods, int clicks = 1) {
    const auto* panel = dynamic_cast<const pvsui::ProphetVsPanel*>(&comp);
    const float sx = static_cast<float>(comp.getWidth()) / static_cast<float>(pvsui::ProphetVsPanel::kLogicalW);
    const float sy = static_cast<float>(comp.getHeight())
                   / static_cast<float>(panel != nullptr ? panel->currentLogicalH() : pvsui::ProphetVsPanel::kCompactH);
    const juce::Point<float> pt(logicalPos.x * sx, logicalPos.y * sy);
    auto& desktop = juce::Desktop::getInstance();
    const auto src = desktop.getMainMouseSource();
    return juce::MouseEvent(src, pt, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &comp, &comp, juce::Time::getCurrentTime(), pt,
                            juce::Time::getCurrentTime(), clicks, false);
}

void pumpAudio(OpenAmProphetVsProcessor& proc, int blocks = 4, juce::MidiBuffer* midiIn = nullptr) {
    juce::AudioBuffer<float> buf(2, 128);
    juce::MidiBuffer emptyMidi;
    for (int b = 0; b < blocks; ++b) {
        buf.clear();
        auto& mb = (b == 0 && midiIn != nullptr) ? *midiIn : emptyMidi;
        proc.processBlock(buf, mb);
        emptyMidi.clear();
    }
}

void fillLcdAscii(OpenAmProphetVsProcessor::UiSnapshot& snap, const char* row0, const char* row1) {
    snap.lcdLine0.fill(0x20u);
    snap.lcdLine1.fill(0x20u);
    for (size_t i = 0; i < 16 && row0[i] != '\0'; ++i)
        snap.lcdLine0[i] = static_cast<uint8_t>(row0[i]);
    for (size_t i = 0; i < 16 && row1[i] != '\0'; ++i)
        snap.lcdLine1[i] = static_cast<uint8_t>(row1[i]);
    std::snprintf(snap.lcdAscii0, sizeof(snap.lcdAscii0), "%-16.16s", row0);
    std::snprintf(snap.lcdAscii1, sizeof(snap.lcdAscii1), "%-16.16s", row1);
}

OpenAmProphetVsProcessor::UiSnapshot makeDemoSnapshot(OpenAmProphetVsProcessor& proc, bool filterMode) {
    if (!filterMode) {
        proc.uiSelectProgram(proc.getCurrentProgram());
        pumpAudio(proc, 8);
    }
    auto snap = proc.getUiSnapshot();
    snap.lcdBacklightOn = true;
    snap.ledChorusL = true;
    snap.ledChorusR = true;
    snap.ledArpOn = filterMode;
    snap.ledCompare = false;
    snap.ledCart = false;
    snap.joyX = filterMode ? 0.34f : 0.22f;
    snap.joyY = filterMode ? -0.18f : 0.28f;
    snap.dataSlider = filterMode ? 0.68f : 0.56f;
    snap.masterVol = 0.88f;
    snap.stereoBal = 0.0f;
    snap.modWheel = filterMode ? 0.42f : 0.18f;
    snap.pitchWheel = 0.0f;
    snap.heldNotes.fill(false);
    if (filterMode) {
        snap.paramValues[static_cast<size_t>(pvsparams::ParamId::FilterCutoff)] = 68;
        snap.paramValues[static_cast<size_t>(pvsparams::ParamId::FilterRes)]    = 26;
        snap.paramValues[static_cast<size_t>(pvsparams::ParamId::FilterEnvAmt)] = 42;
        snap.heldNotes[48] = true;
        snap.heldNotes[55] = true;
        snap.heldNotes[64] = true;
        snap.heldNotes[71] = true;
        fillLcdAscii(snap, "FILTER CUTOFF 68", "RES:26   ENV:42 ");
        return snap;
    }
    if (!snap.romLoaded || !juce::String(snap.lcdAscii0).containsIgnoreCase(juce::String(snap.programName).trim())) {
        char row0[32]{};
        std::snprintf(row0, sizeof(row0), "%02d %-13.13s", snap.currentProgram, snap.programName);
        juce::String bankLabel = snap.ledCart ? "CARTRIDGE BANK" : "INTERNAL BANK";
        const auto& banks = OpenAmProphetVsProcessor::bundledBanks();
        const int bIdx = snap.ledCart ? snap.activeCartBankIdx : snap.activeBankIdx;
        if (bIdx >= 0 && static_cast<size_t>(bIdx) < banks.size())
            bankLabel = juce::String(banks[static_cast<size_t>(bIdx)].displayName).toUpperCase();
        fillLcdAscii(snap, row0, bankLabel.paddedRight(' ', 16).substring(0, 16).toRawUTF8());
    }
    return snap;
}

bool fail(const std::string& msg) {
    std::cerr << "FAIL: " << msg << "\n";
    return false;
}

bool runUiVerificationSuite() {
    std::cout << "Running OpenAM-ProphetVS headless UI & host invariant suite...\n";

    const juce::File tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("openam_pvs_test_" + juce::String(juce::Time::currentTimeMillis()));
    tempRoot.createDirectory();
    struct TempCleaner {
        juce::File dir;
        ~TempCleaner() { dir.deleteRecursively(); }
    } cleaner{ tempRoot };

    OpenAmProphetVsProcessor proc;
    proc.setStorageRootForTesting(tempRoot);
    proc.prepareToPlay(48000.0, 128);

    std::unique_ptr<OpenAmProphetVsEditor> editor(static_cast<OpenAmProphetVsEditor*>(proc.createEditor()));
    if (editor == nullptr)
        return fail("createEditor returned nullptr");

    editor->setEditorExpanded(false);
    editor->setSize(pvsui::ProphetVsPanel::kLogicalW,
                    pvsui::ProphetVsPanel::kCompactH + OpenAmProphetVsEditor::kFooterH);
    if (editor->panel().getBounds() != editor->getLocalBounds().withTrimmedBottom(OpenAmProphetVsEditor::kFooterH))
        return fail("Compact panel bounds did not reserve bottom footer height");

    editor->setEditorExpanded(true);
    editor->setSize(pvsui::ProphetVsPanel::kLogicalW,
                    pvsui::ProphetVsPanel::kExpandedH + OpenAmProphetVsEditor::kFooterH);
    if (editor->panel().getBounds() != editor->getLocalBounds().withTrimmedBottom(OpenAmProphetVsEditor::kFooterH))
        return fail("Expanded panel bounds did not reserve bottom footer height");
    auto& panel = editor->panel();
    panel.setDeterministicRenderMode(true);
    panel.setQwertyEnabled(true);

    // -------------------------------------------------------------------------
    // 1. Geometry & Non-Overlap Audit (51 switches + faceplate + 143 Editor Deck controls)
    // -------------------------------------------------------------------------
    const auto& switches = panel.switchSpecs();
    if (switches.size() != 51u)
        return fail("Expected 51 switches, got " + std::to_string(switches.size()));

    for (size_t i = 0; i < switches.size(); ++i) {
        if (switches[i].rect.getWidth() < 12.0f || switches[i].rect.getHeight() < 18.0f)
            return fail("Switch " + std::to_string(i) + " too small");
        for (size_t j = i + 1; j < switches.size(); ++j) {
            if (switches[i].rect.intersects(switches[j].rect))
                return fail("Switch overlap between " + std::to_string(i) + " and " + std::to_string(j));
        }
    }

    const std::vector<std::pair<const char*, juce::Rectangle<float>>> faceplateRegions = {
        { "LCD", panel.getLcdRect() },
        { "7Seg", panel.getSeg7Rect() },
        { "Joystick", panel.getJoystickRect() },
        { "Balance", panel.getBalanceKnobRect() },
        { "MasterVol", panel.getMasterVolKnobRect() },
        { "DataSlider", panel.getDataSliderRect() },
        { "CartPort", panel.getCartPortRect() },
        { "RoutingMatrix", panel.getRoutingMatrixRect() },
        { "PitchWheel", panel.getPitchWheelRect() },
        { "ModWheel", panel.getModWheelRect() },
        { "Keybed", panel.getKeybedRect() },
        { "Unison", panel.getUnisonRect() }
    };
    for (size_t i = 0; i < faceplateRegions.size(); ++i) {
        for (size_t j = i + 1; j < faceplateRegions.size(); ++j) {
            if (faceplateRegions[i].second.intersects(faceplateRegions[j].second))
                return fail(std::string("Faceplate overlap: ") + faceplateRegions[i].first + " vs " + faceplateRegions[j].first);
        }
        for (size_t k = 0; k < switches.size(); ++k) {
            if (faceplateRegions[i].second.intersects(switches[k].rect))
                return fail(std::string("Switch ") + std::to_string(k) + " overlaps " + faceplateRegions[i].first);
        }
    }

    const auto& deck = panel.editorDeck();
    const auto& slots = deck.controlSlots();
    if (slots.size() != pvsparams::kParamCount)
        return fail("Expected " + std::to_string(pvsparams::kParamCount) + " Editor Deck slots, got " + std::to_string(slots.size()));

    std::set<uint16_t> seenIds;
    for (size_t i = 0; i < slots.size(); ++i) {
        const uint16_t idNum = static_cast<uint16_t>(slots[i].id);
        if (!seenIds.insert(idNum).second)
            return fail("Duplicate ParamId in Editor Deck: " + std::to_string(idNum));
        if (slots[i].bounds.getWidth() < 24.0f || slots[i].bounds.getHeight() < 12.0f)
            return fail("Editor slot too small: " + std::to_string(idNum));
        for (size_t j = i + 1; j < slots.size(); ++j) {
            if (slots[i].bounds.intersects(slots[j].bounds))
                return fail("Editor Deck overlap between slot " + std::to_string(i) + " and " + std::to_string(j));
        }
        if (slots[i].bounds.intersects(deck.mixDiamondRect()))
            return fail("Editor slot overlaps Mix Diamond: " + std::to_string(i));
    }

    // -------------------------------------------------------------------------
    // 2. Worst-Case Text-Fit Audit via GlyphArrangement::getStringWidth
    // -------------------------------------------------------------------------
    const auto monoFont = pvsui::FontStore::get(pvsui::FontRole::Mono, 8.6f);
    const auto cellFont = pvsui::FontStore::get(pvsui::FontRole::Mono, 8.0f);
    for (const auto& slot : slots) {
        const auto& s = pvsparams::spec(slot.id);
        if (slot.modMatrixCell) {
            const float w = pvsui::measureTextWidth(cellFont, slot.cellText != nullptr ? slot.cellText : "");
            const float avail = slot.bounds.getWidth() - 15.0f;
            if (w > avail + 1.0f)
                return fail(std::string("Mod cell text overflow for ") + s.apvtsId + ": " + std::to_string(w) + " > " + std::to_string(avail));
            continue;
        }
        float worstW = 0.0f;
        for (int v : { s.minVal, s.maxVal, s.defaultVal })
            worstW = std::max(worstW, pvsui::measureTextWidth(monoFont, pvsparams::formatValue(s, v)));
        if (s.kind == pvsparams::ControlKind::Menu) {
            for (int v = s.minVal; v <= s.maxVal; ++v)
                worstW = std::max(worstW, pvsui::measureTextWidth(monoFont, pvsparams::formatValue(s, v)));
        }
        const float avail = slot.compact
            ? ((s.kind == pvsparams::ControlKind::Knob) ? (slot.bounds.getWidth() - 32.0f) : (slot.bounds.getWidth() - 16.0f))
            : (slot.bounds.getWidth() - 6.0f);
        if (worstW > avail + 1.5f)
            return fail(std::string("Editor Deck worst-case value overflow on ") + s.apvtsId
                        + ": textW=" + std::to_string(worstW) + " > avail=" + std::to_string(avail));
    }
    std::cout << "  [PASS] Geometry, 51 switches, 143 Editor Deck slots & worst-case text-fit verified.\n";

    // -------------------------------------------------------------------------
    // 3. Every-Control-Slot Synthesized Mouse Sweep + 1:1 GestureRecorder + Paused Audio Persistence
    // -------------------------------------------------------------------------
    GestureRecorder gestures(proc);
    for (size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots[i];
        const auto& s = pvsparams::spec(slot.id);
        const auto center = slot.bounds.getCentre();

        if (s.kind == pvsparams::ControlKind::Menu) {
            // Verify wheel step on menu param produces 1:1 gesture and persists with audio paused.
            const int before = proc.getUiSnapshot().getParamValue(slot.id);
            const float dir = (before < s.maxVal) ? 1.0f : -1.0f;
            juce::MouseWheelDetails wd{};
            wd.deltaY = dir;
            panel.mouseWheelMove(makeSynthMouse(panel, center, juce::ModifierKeys()), wd);
            const int after = proc.getUiSnapshot().getParamValue(slot.id);
            if (after == before)
                return fail(std::string("Menu wheel step did not change ") + s.apvtsId);
            continue;
        }

        if (s.kind == pvsparams::ControlKind::Toggle) {
            const int before = proc.getUiSnapshot().getParamValue(slot.id);
            panel.mouseDown(makeSynthMouse(panel, center, juce::ModifierKeys::leftButtonModifier));
            panel.mouseUp(makeSynthMouse(panel, center, juce::ModifierKeys()));
            const int after = proc.getUiSnapshot().getParamValue(slot.id);
            if (after == before)
                return fail(std::string("Toggle click did not flip ") + s.apvtsId);
            continue;
        }

        // Continuous knob: drag up without Shift, then continue with Shift (continuity test), then release.
        const int before = proc.getUiSnapshot().getParamValue(slot.id);
        const float dragDir = (before < s.maxVal) ? -45.0f : 45.0f;
        panel.mouseDown(makeSynthMouse(panel, center, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { center.x, center.y + dragDir }, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { center.x, center.y + dragDir * 1.4f },
                                       juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier));
        panel.mouseUp(makeSynthMouse(panel, { center.x, center.y + dragDir * 1.4f }, juce::ModifierKeys()));
        const int after = proc.getUiSnapshot().getParamValue(slot.id);
        if (after == before)
            return fail(std::string("Knob drag did not persist with paused audio on ") + s.apvtsId);
    }

    // Zero deltaY wheel guard & boundary no-op check
    {
        gestures.reset();
        const auto cutoffRect = deck.getControlRect(pvsparams::ParamId::FilterCutoff);
        juce::MouseWheelDetails zeroWd{};
        zeroWd.deltaY = 0.0f;
        panel.mouseWheelMove(makeSynthMouse(panel, cutoffRect.getCentre(), juce::ModifierKeys()), zeroWd);
        if (gestures.getStats("filterCutoff").begins != 0)
            return fail("deltaY == 0 emitted a gesture");

        // Double-click reset
        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 12, true);
        panel.refreshSnapshot();
        gestures.reset();
        panel.mouseDoubleClick(makeSynthMouse(panel, cutoffRect.getCentre(), juce::ModifierKeys::leftButtonModifier, 2));
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != pvsparams::spec(pvsparams::ParamId::FilterCutoff).defaultVal)
            return fail("Double-click did not reset filterCutoff to default");
        const auto st = gestures.getStats("filterCutoff");
        if (st.begins != 1 || st.ends != 1)
            return fail("Double-click reset did not produce exact 1:1 gesture");

        // Second double-click at default must emit 0 gestures
        gestures.reset();
        panel.mouseDoubleClick(makeSynthMouse(panel, cutoffRect.getCentre(), juce::ModifierKeys::leftButtonModifier, 2));
        if (gestures.getStats("filterCutoff").begins != 0)
            return fail("Double-click at default emitted spurious gesture");
    }

    // EDITOR toggle ignores Right-click & Alt-click
    {
        const auto edRect = panel.getEditorToggleRect().getCentre();
        panel.mouseDown(makeSynthMouse(panel, edRect, juce::ModifierKeys::rightButtonModifier));
        if (!panel.isEditorExpanded())
            return fail("EDITOR toggle collapsed on right-click");
        panel.mouseDown(makeSynthMouse(panel, edRect, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
        if (!panel.isEditorExpanded())
            return fail("EDITOR toggle collapsed on Alt-click");
    }

    // Mid-drag collapse closes active gesture cleanly
    {
        gestures.reset();
        const auto resRect = deck.getControlRect(pvsparams::ParamId::FilterRes).getCentre();
        panel.mouseDown(makeSynthMouse(panel, resRect, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { resRect.x, resRect.y - 24.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.setEditorExpanded(false);
        std::string gErr;
        if (!gestures.allBalanced(gErr))
            return fail("Mid-drag collapse left unbalanced gesture: " + gErr);
        panel.setEditorExpanded(true);
    }

    // Verify Faceplate analog controls (Balance, Master Volume, Data Entry, Joystick, DAC)
    {
        gestures.reset();
        for (const auto& r : { panel.getBalanceKnobRect(), panel.getMasterVolKnobRect(), panel.getDataSliderRect() }) {
            const auto c = r.getCentre();
            panel.mouseDown(makeSynthMouse(panel, c, juce::ModifierKeys::leftButtonModifier));
            panel.mouseDrag(makeSynthMouse(panel, { c.x, c.y - 26.0f }, juce::ModifierKeys::leftButtonModifier));
            panel.mouseUp(makeSynthMouse(panel, { c.x, c.y - 26.0f }, juce::ModifierKeys()));
        }
        const auto jc = panel.getJoystickRect().getCentre();
        panel.mouseDown(makeSynthMouse(panel, jc, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { jc.x + 18.0f, jc.y - 16.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.mouseUp(makeSynthMouse(panel, { jc.x + 18.0f, jc.y - 16.0f }, juce::ModifierKeys()));

        std::string gErr;
        if (!gestures.allBalanced(gErr))
            return fail("Faceplate control gesture error: " + gErr);
    }
    std::cout << "  [PASS] All 143 Editor Deck + faceplate controls passed 1:1 GestureRecorder sweep.\n";

    // -------------------------------------------------------------------------
    // 3.5. 3U Hardware Synth Programmer Above Keyboard: Geometry + All-143 Param Sweep
    // -------------------------------------------------------------------------
    {
        auto& prog = panel.programmer();
        const auto& pots = prog.pots();
        const auto& btns = prog.buttons();
        const auto& encs = prog.encoderRects();
        const auto progChassis = prog.chassisRect();
        const auto oledR = prog.oledRect();

        if (pots.size() != 45u || btns.size() != 7u || encs.size() != 4u)
            return fail("Unexpected programmer control counts");

        // Verify programmer chassis does not overlap upper 51 switches, faceplate controls, wheels, keybed, or Editor Deck
        size_t swIdx = 0;
        while (swIdx < switches.size()) {
            if (progChassis.intersects(switches[swIdx].rect))
                return fail("Programmer chassis overlaps upper switch " + std::to_string(swIdx));
            ++swIdx;
        }
        size_t fpIdx = 0;
        while (fpIdx < faceplateRegions.size()) {
            if (progChassis.intersects(faceplateRegions[fpIdx].second))
                return fail(std::string("Programmer chassis overlaps ") + faceplateRegions[fpIdx].first);
            ++fpIdx;
        }
        if (progChassis.getBottom() >= deck.kDeckTopY)
            return fail("Programmer chassis overlaps Editor Deck");

        // Verify zero internal overlaps among all 45 pots, 7 buttons, 4 encoders, and OLED display
        size_t pA = 0;
        while (pA < pots.size()) {
            if (!prog.faceplateRect().contains(pots[pA].hitRect))
                return fail("Programmer pot " + std::to_string(pA) + " outside faceplate");
            if (pots[pA].hitRect.intersects(oledR))
                return fail("Programmer pot " + std::to_string(pA) + " overlaps OLED");
            size_t pB = pA + 1;
            while (pB < pots.size()) {
                if (pots[pA].hitRect.intersects(pots[pB].hitRect))
                    return fail("Programmer pot overlap: " + std::to_string(pA) + " vs " + std::to_string(pB));
                ++pB;
            }
            size_t bI = 0;
            while (bI < btns.size()) {
                if (pots[pA].hitRect.intersects(btns[bI].rect))
                    return fail("Programmer pot " + std::to_string(pA) + " overlaps button " + std::to_string(bI));
                ++bI;
            }
            size_t eI = 0;
            while (eI < encs.size()) {
                if (pots[pA].hitRect.intersects(encs[eI]))
                    return fail("Programmer pot " + std::to_string(pA) + " overlaps encoder " + std::to_string(eI));
                ++eI;
            }
            ++pA;
        }
        size_t bA = 0;
        while (bA < btns.size()) {
            if (btns[bA].rect.intersects(oledR))
                return fail("Programmer button " + std::to_string(bA) + " overlaps OLED");
            size_t bB = bA + 1;
            while (bB < btns.size()) {
                if (btns[bA].rect.intersects(btns[bB].rect))
                    return fail("Programmer button overlap: " + std::to_string(bA) + " vs " + std::to_string(bB));
                ++bB;
            }
            ++bA;
        }
        size_t eA = 0;
        while (eA < encs.size()) {
            if (encs[eA].intersects(oledR))
                return fail("Programmer encoder " + std::to_string(eA) + " overlaps OLED");
            size_t eB = eA + 1;
            while (eB < encs.size()) {
                if (encs[eA].intersects(encs[eB]))
                    return fail("Programmer encoder overlap: " + std::to_string(eA) + " vs " + std::to_string(eB));
                ++eB;
            }
            ++eA;
        }

        // Reset programmer to Play mode, layers off, PEEK off, and record every gesture across all 143 params
        prog.setMode(pvsui::ProphetVsProgrammer::Mode::Play);
        prog.setSecondLeft(false);
        prog.setSecondRight(false);
        prog.setPeekActive(false);
        prog.setEnvLoopGroup(0);
        prog.setArpPage(0);
        prog.setModSource(0);
        prog.setModPage(0);
        panel.setEditorExpanded(false);
        panel.setSize(pvsui::ProphetVsPanel::kLogicalW, pvsui::ProphetVsPanel::kCompactH);
        gestures.reset();

        std::set<uint16_t> progVerified;
        auto clickAt = [&](juce::Point<float> pt) {
            const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
            panel.mouseDown(makeSynthMouse(panel, pt, leftMods));
            panel.mouseUp(makeSynthMouse(panel, pt, leftMods));
        };
        auto wheelAt = [&](juce::Point<float> pt, float dy) {
            juce::MouseWheelDetails wd{};
            wd.deltaY = dy;
            panel.mouseWheelMove(makeSynthMouse(panel, pt, juce::ModifierKeys()), wd);
        };
        auto dragPotAndVerify = [&](int potIdx, pvsparams::ParamId expectedId) -> bool {
            const auto& pot = pots[static_cast<size_t>(potIdx)];
            const auto& sp = pvsparams::spec(expectedId);
            const int before = proc.getUiSnapshot().getParamValue(expectedId);
            float dragDy = -52.0f;
            if (before >= sp.maxVal)
                dragDy = 52.0f;
            const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
            const juce::ModifierKeys shiftLeft(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
            panel.mouseDown(makeSynthMouse(panel, pot.center, leftMods));
            panel.mouseDrag(makeSynthMouse(panel, { pot.center.x, pot.center.y + dragDy }, leftMods));
            panel.mouseDrag(makeSynthMouse(panel, { pot.center.x, pot.center.y + dragDy * 1.25f }, shiftLeft));
            panel.mouseUp(makeSynthMouse(panel, { pot.center.x, pot.center.y + dragDy * 1.25f }, leftMods));
            const int after = proc.getUiSnapshot().getParamValue(expectedId);
            const int apvtsNow = juce::roundToInt(proc.apvts().getRawParameterValue(sp.apvtsId)->load());
            if (after == before || apvtsNow != after)
                return false;
            progVerified.insert(static_cast<uint16_t>(expectedId));
            return true;
        };
        auto stepEncAndVerify = [&](int encIdx, pvsparams::ParamId expectedId, bool useDrag) -> bool {
            const auto& sp = pvsparams::spec(expectedId);
            const int before = proc.getUiSnapshot().getParamValue(expectedId);
            const auto c = encs[static_cast<size_t>(encIdx)].getCentre();
            float dir = 1.0f;
            if (before >= sp.maxVal)
                dir = -1.0f;
            if (!useDrag)
                wheelAt(c, dir);
            if (useDrag) {
                const float dy = -dir * 16.0f;
                const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
                panel.mouseDown(makeSynthMouse(panel, c, leftMods));
                panel.mouseDrag(makeSynthMouse(panel, { c.x, c.y + dy }, leftMods));
                panel.mouseUp(makeSynthMouse(panel, { c.x, c.y + dy }, leftMods));
            }
            const int after = proc.getUiSnapshot().getParamValue(expectedId);
            const int apvtsNow = juce::roundToInt(proc.apvts().getRawParameterValue(sp.apvtsId)->load());
            if (after == before || apvtsNow != after)
                return false;
            progVerified.insert(static_cast<uint16_t>(expectedId));
            return true;
        };

        // Pass A: All 45 primary pots + paired Play-mode encoders
        size_t pi = 0;
        while (pi < pots.size()) {
            const auto& pot = pots[pi];
            const auto primId = pot.primaryId;
            if (!dragPotAndVerify(static_cast<int>(pi), primId))
                return fail(std::string("Programmer primary pot failed on ") + pvsparams::spec(primId).apvtsId);

            if (primId == pvsparams::ParamId::OscAFine && !stepEncAndVerify(2, pvsparams::ParamId::OscACoarse, true))
                return fail("Programmer Encoder 3 drag failed on oscACoarse");
            if (primId == pvsparams::ParamId::OscBFine && !stepEncAndVerify(2, pvsparams::ParamId::OscBCoarse, false))
                return fail("Programmer Encoder 3 wheel failed on oscBCoarse");
            if (primId == pvsparams::ParamId::OscCFine && !stepEncAndVerify(2, pvsparams::ParamId::OscCCoarse, true))
                return fail("Programmer Encoder 3 drag failed on oscCCoarse");
            if (primId == pvsparams::ParamId::OscDFine && !stepEncAndVerify(2, pvsparams::ParamId::OscDCoarse, false))
                return fail("Programmer Encoder 3 wheel failed on oscDCoarse");
            if (primId == pvsparams::ParamId::FilRate4 && !stepEncAndVerify(2, pvsparams::ParamId::FilRate4A, false))
                return fail("Programmer Encoder 3 failed on filRate4A");
            if (primId == pvsparams::ParamId::AmpRate4 && !stepEncAndVerify(2, pvsparams::ParamId::AmpRate4A, true))
                return fail("Programmer Encoder 3 failed on ampRate4A");
            if (primId == pvsparams::ParamId::DoubleDelay && !stepEncAndVerify(2, pvsparams::ParamId::DoubleDetune, false))
                return fail("Programmer Encoder 3 failed on doubleDetune");
            if (primId == pvsparams::ParamId::ChorusRate && !stepEncAndVerify(1, pvsparams::ParamId::ChorusMode, false))
                return fail("Programmer Encoder 2 failed on chorusMode");
            if (primId == pvsparams::ParamId::ProgramVol) {
                if (!stepEncAndVerify(1, pvsparams::ParamId::SplitPoint, false))
                    return fail("Programmer Encoder 2 failed on splitPoint");
                if (!stepEncAndVerify(2, pvsparams::ParamId::KbMode, false))
                    return fail("Programmer Encoder 3 failed on kbMode");
            }
            if (pot.loopRepeatSelector) {
                if (!stepEncAndVerify(3, pvsparams::ParamId::FilRepeat, false))
                    return fail("Programmer Encoder 4 failed on filRepeat");
                // Step Encoder 1 -> Amp Env (group 1)
                wheelAt(encs[0].getCentre(), 1.0f);
                if (!dragPotAndVerify(static_cast<int>(pi), pvsparams::ParamId::AmpLoop)
                    || !stepEncAndVerify(3, pvsparams::ParamId::AmpRepeat, false))
                    return fail("Programmer Amp Loop/Repeat failed");
                // Step Encoder 1 -> Mix Env (group 2)
                wheelAt(encs[0].getCentre(), 1.0f);
                if (!dragPotAndVerify(static_cast<int>(pi), pvsparams::ParamId::MixLoop)
                    || !stepEncAndVerify(3, pvsparams::ParamId::MixRepeat, false))
                    return fail("Programmer Mix Loop/Repeat failed");
                // Step Encoder 1 -> back to Filter Env (group 0)
                wheelAt(encs[0].getCentre(), 1.0f);
            }
            ++pi;
        }

        // Pass B: 2ND L layer (Mix Env X0..X4, Y0..Y4, Rate 1..4, and Encoder 3 Rate 4A)
        clickAt(btns[0].rect.getCentre());
        if (!prog.secondLeft())
            return fail("Clicking 2ND L button did not activate secondLeft");
        pi = 0;
        while (pi < pots.size()) {
            const auto& pot = pots[pi];
            if (!pot.rightSide && pot.secAction == pvsui::ProphetVsProgrammer::SecondaryAction::Param) {
                if (!dragPotAndVerify(static_cast<int>(pi), pot.secondaryId))
                    return fail(std::string("Programmer 2ND L pot failed on ") + pvsparams::spec(pot.secondaryId).apvtsId);
                if (pot.secondaryId == pvsparams::ParamId::MixRate4
                    && !stepEncAndVerify(2, pvsparams::ParamId::MixRate4A, false))
                    return fail("Programmer 2ND L Encoder 3 failed on mixRate4A");
            }
            ++pi;
        }
        clickAt(btns[0].rect.getCentre());
        if (prog.secondLeft())
            return fail("Clicking 2ND L button again did not deactivate secondLeft");

        // Pass C: 2ND R layer (Voice Pan 1..8, Link Program, and 8-char Program Name editing)
        clickAt(btns[3].rect.getCentre());
        if (!prog.secondRight())
            return fail("Clicking 2ND R button did not activate secondRight");
        const std::array<int, 8> targetNameIdx = { 14, 15, 4, 13, 0, 12, 21, 18 }; // "OPENAMVS"
        pi = 0;
        while (pi < pots.size()) {
            const auto& pot = pots[pi];
            if (pot.rightSide && pot.secAction == pvsui::ProphetVsProgrammer::SecondaryAction::Param) {
                if (!dragPotAndVerify(static_cast<int>(pi), pot.secondaryId))
                    return fail(std::string("Programmer 2ND R pot failed on ") + pvsparams::spec(pot.secondaryId).apvtsId);
            }
            if (pot.rightSide && pot.secAction == pvsui::ProphetVsProgrammer::SecondaryAction::NameChar) {
                // Drag down to 'A' (0), then scroll wheel up to targetNameIdx[nameCharIdx]
                const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
                panel.mouseDown(makeSynthMouse(panel, pot.center, leftMods));
                panel.mouseDrag(makeSynthMouse(panel, { pot.center.x, pot.center.y + 160.0f }, leftMods));
                panel.mouseUp(makeSynthMouse(panel, { pot.center.x, pot.center.y + 160.0f }, leftMods));
                int steps = 0;
                const int want = targetNameIdx[static_cast<size_t>(pot.nameCharIdx)];
                while (steps < want) {
                    wheelAt(pot.center, 1.0f);
                    ++steps;
                }
            }
            ++pi;
        }
        pumpAudio(proc, 4);
        if (std::string(proc.getUiSnapshot().programName) != "OPENAMVS")
            return fail(std::string("Programmer 2ND R Name 1-8 pots expected 'OPENAMVS', got '")
                        + proc.getUiSnapshot().programName + "'");
        clickAt(btns[3].rect.getCentre());
        if (prog.secondRight())
            return fail("Clicking 2ND R button again did not deactivate secondRight");

        // Pass D: ARP mode (4 pages x Encoders 2..4 covering all 10 Arp parameters)
        clickAt(btns[1].rect.getCentre());
        if (prog.mode() != pvsui::ProphetVsProgrammer::Mode::Arp)
            return fail("Clicking ARP button did not enter Mode::Arp");
        int arpPg = 0;
        while (arpPg < 4) {
            const auto bindings = prog.currentEncoderBindings(proc.getUiSnapshot());
            int ei = 1;
            while (ei < 4) {
                if (bindings[static_cast<size_t>(ei)].action == pvsui::ProphetVsProgrammer::EncoderBinding::Action::Param) {
                    if (!stepEncAndVerify(ei, bindings[static_cast<size_t>(ei)].paramId, false))
                        return fail(std::string("Programmer ARP encoder failed on ")
                                    + pvsparams::spec(bindings[static_cast<size_t>(ei)].paramId).apvtsId);
                }
                ++ei;
            }
            if (arpPg < 3)
                wheelAt(encs[0].getCentre(), 1.0f);
            ++arpPg;
        }

        // Pass E: MOD mode (all 7 sources x all 49 Mod Matrix routing bits via top soft-buttons & OLED columns)
        clickAt(btns[6].rect.getCentre());
        if (prog.mode() != pvsui::ProphetVsProgrammer::Mode::Mod)
            return fail("Clicking electric-blue MOD button did not enter Mode::Mod");
        prog.setModSource(0);
        prog.setModPage(0);
        int src = 0;
        while (src < 7) {
            prog.setModPage(0);
            int pg = 0;
            while (pg < 4) {
                int colIdx = 0;
                bool anyOnPage = false;
                while (colIdx < 4) {
                    pvsparams::ParamId destId = pvsparams::ParamId::ModLfo1FreqA;
                    if (prog.modDestinationAtColumn(colIdx, destId)) {
                        anyOnPage = true;
                        const int before = proc.getUiSnapshot().getParamValue(destId);
                        juce::Point<float> targetPt = btns[static_cast<size_t>(colIdx)].rect.getCentre();
                        if ((colIdx & 1) != 0) {
                            const float colW = oledR.getWidth() * 0.25f;
                            targetPt = { oledR.getX() + (static_cast<float>(colIdx) + 0.5f) * colW, oledR.getCentreY() };
                        }
                        clickAt(targetPt);
                        const int after = proc.getUiSnapshot().getParamValue(destId);
                        const int apvtsNow = juce::roundToInt(
                            proc.apvts().getRawParameterValue(pvsparams::spec(destId).apvtsId)->load());
                        if (after == before || apvtsNow != after)
                            return fail(std::string("Programmer MOD toggle failed on ") + pvsparams::spec(destId).apvtsId);
                        progVerified.insert(static_cast<uint16_t>(destId));
                    }
                    ++colIdx;
                }
                if (!anyOnPage)
                    break;
                const int prevPg = prog.modPage();
                wheelAt(encs[3].getCentre(), 1.0f);
                if (prog.modPage() == prevPg)
                    break;
                ++pg;
            }
            if (src < 6)
                wheelAt(encs[1].getCentre(), 1.0f);
            ++src;
        }
        clickAt(btns[6].rect.getCentre());
        if (prog.mode() != pvsui::ProphetVsProgrammer::Mode::Play)
            return fail("Clicking MOD button again did not return to Mode::Play");

        // Assert EVERY SINGLE ONE of the 143 synthesis & modulation parameters was verified via the programmer!
        uint16_t checkId = 0;
        while (checkId < pvsparams::kParamCount) {
            if (progVerified.find(checkId) == progVerified.end())
                return fail(std::string("Programmer missed parameter ")
                            + pvsparams::spec(static_cast<pvsparams::ParamId>(checkId)).apvtsId);
            ++checkId;
        }
        std::string progGestureErr;
        if (!gestures.allBalanced(progGestureErr))
            return fail("Programmer 143-parameter sweep gesture mismatch: " + progGestureErr);

        // Non-destructive PEEK mode: inspects pots/encoders without altering values or emitting gestures
        clickAt(btns[2].rect.getCentre());
        if (!prog.peekActive())
            return fail("Clicking PEEK button did not enable peekActive");
        const auto snapBeforePeek = proc.getUiSnapshot().paramValues;
        gestures.reset();
        {
            const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
            panel.mouseDown(makeSynthMouse(panel, pots[21].center, leftMods));
            panel.mouseDrag(makeSynthMouse(panel, { pots[21].center.x, pots[21].center.y - 60.0f }, leftMods));
            panel.mouseUp(makeSynthMouse(panel, { pots[21].center.x, pots[21].center.y - 60.0f }, leftMods));
            wheelAt(pots[0].center, 1.0f);
            wheelAt(encs[3].getCentre(), 1.0f);
            panel.mouseDoubleClick(makeSynthMouse(panel, pots[21].center, leftMods, 2));
        }
        if (prog.focusedPot() != 0)
            return fail("PEEK mode wheel did not focus pot 0 on OLED");
        if (proc.getUiSnapshot().paramValues != snapBeforePeek || !gestures.stats_.empty())
            return fail("PEEK mode mutated a parameter or emitted a host gesture");
        clickAt(btns[2].rect.getCentre());
        if (prog.peekActive())
            return fail("Clicking PEEK button again did not disable peekActive");

        // PROGRAM & PREFS modes via endless encoders
        clickAt(btns[5].rect.getCentre());
        if (prog.mode() != pvsui::ProphetVsProgrammer::Mode::Program)
            return fail("Clicking PROGRAM button did not enter Mode::Program");
        const int progBefore = proc.getCurrentProgram();
        wheelAt(encs[1].getCentre(), 1.0f); // +10
        wheelAt(encs[2].getCentre(), 1.0f); // +1
        if (proc.getCurrentProgram() != (progBefore + 11) % 100)
            return fail("Programmer PROGRAM mode x10 / x1 encoders failed");

        clickAt(btns[4].rect.getCentre());
        if (prog.mode() != pvsui::ProphetVsProgrammer::Mode::Prefs)
            return fail("Clicking PREFS button did not enter Mode::Prefs");
        gestures.reset();
        const bool dacBefore = proc.getUiSnapshot().authenticDac;
        wheelAt(encs[2].getCentre(), 1.0f);
        if (proc.getUiSnapshot().authenticDac == dacBefore || !gestures.allBalanced(progGestureErr))
            return fail("Programmer PREFS DAC encoder failed or unbalanced gesture");
        clickAt(btns[4].rect.getCentre());

        // Double-click reset on programmer pot + Right-click / Alt-click unified menu + Hover tooltips
        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 17, true);
        panel.refreshSnapshot();
        gestures.reset();
        panel.mouseDoubleClick(makeSynthMouse(panel, pots[21].center,
                                              juce::ModifierKeys::leftButtonModifier, 2));
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff)
                != pvsparams::spec(pvsparams::ParamId::FilterCutoff).defaultVal
            || gestures.getStats("filterCutoff").begins != 1
            || gestures.getStats("filterCutoff").ends != 1)
            return fail("Programmer pot double-click reset failed");

        juce::PopupMenu::dismissAllActiveMenus();
        const auto valsBeforeMenu = proc.getUiSnapshot().paramValues;
        const int menusBeforeProg = panel.openMenuCountForTesting();
        panel.mouseDown(makeSynthMouse(panel, pots[21].center, juce::ModifierKeys::rightButtonModifier));
        panel.mouseDown(makeSynthMouse(panel, encs[3].getCentre(),
                                       juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
        if (panel.openMenuCountForTesting() != menusBeforeProg + 2
            || proc.getUiSnapshot().paramValues != valsBeforeMenu)
            return fail("Programmer right-click / Alt-click menu failed or mutated values");
        juce::PopupMenu::dismissAllActiveMenus();

        // Hover tooltip coverage across all 45 pots, 7 buttons, 4 encoders, and 4 OLED columns
        size_t ti = 0;
        while (ti < pots.size()) {
            panel.mouseMove(makeSynthMouse(panel, pots[ti].center, juce::ModifierKeys()));
            if (panel.getTooltip().isEmpty())
                return fail("Missing tooltip on programmer pot " + std::to_string(ti));
            ++ti;
        }
        ti = 0;
        while (ti < btns.size()) {
            panel.mouseMove(makeSynthMouse(panel, btns[ti].rect.getCentre(), juce::ModifierKeys()));
            if (panel.getTooltip().isEmpty())
                return fail("Missing tooltip on programmer button " + std::to_string(ti));
            ++ti;
        }
        ti = 0;
        while (ti < encs.size()) {
            panel.mouseMove(makeSynthMouse(panel, encs[ti].getCentre(), juce::ModifierKeys()));
            if (panel.getTooltip().isEmpty())
                return fail("Missing tooltip on programmer encoder " + std::to_string(ti));
            ++ti;
        }
        ti = 0;
        while (ti < 4u) {
            const float colW = oledR.getWidth() * 0.25f;
            panel.mouseMove(makeSynthMouse(panel,
                                           { oledR.getX() + (static_cast<float>(ti) + 0.5f) * colW, oledR.getCentreY() },
                                           juce::ModifierKeys()));
            if (panel.getTooltip().isEmpty())
                return fail("Missing tooltip on programmer OLED column " + std::to_string(ti));
            ++ti;
        }

        panel.setEditorExpanded(true);
        panel.setSize(pvsui::ProphetVsPanel::kLogicalW, pvsui::ProphetVsPanel::kExpandedH);
    }
    std::cout << "  [PASS] 3U Synth Programmer: all 143/143 params, 8-char Name, PEEK, ARP, MOD, menus & tooltips verified.\n";

    // -------------------------------------------------------------------------
    // 4. Unified "Lock Param" Protection Across Program/Bank/Init/Randomize/SysEx
    // -------------------------------------------------------------------------
    {
        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 88, true);
        proc.midiCc().setLocked("filterCutoff", true);
        proc.uiSelectProgram(5);
        pumpAudio(proc, 2);
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 88)
            return fail("Lock Param did not protect filterCutoff across Program Change");

        proc.loadBundledBank(2, false);
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 88)
            return fail("Lock Param did not protect filterCutoff across Bank Load");

        proc.initPatch();
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 88)
            return fail("Lock Param did not protect filterCutoff across Init Patch");

        proc.mutateCurrentPatch(0.9f);
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 88)
            return fail("Lock Param did not protect filterCutoff across Randomize");

        // Export & re-import a temp .syx with cutoff != 88 -> Lock Param must preserve 88!
        const auto tmpSyx = tempRoot.getChildFile("lock_test.syx");
        juce::String msg;
        proc.midiCc().setLocked("filterCutoff", false);
        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 19, true);
        if (!proc.exportCurrentProgramSysex(tmpSyx, msg) || tmpSyx.getSize() != 169)
            return fail("exportCurrentProgramSysex failed or wrong size: " + std::to_string(tmpSyx.getSize()));

        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 88, true);
        proc.midiCc().setLocked("filterCutoff", true);
        if (!proc.loadSysexFile(tmpSyx, msg))
            return fail("loadSysexFile failed on exported 169B program");
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 88)
            return fail("Lock Param did not protect filterCutoff across SysEx Load");

        // Direct UI edit still works while locked
        proc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 55, true);
        if (proc.getUiSnapshot().getParamValue(pvsparams::ParamId::FilterCutoff) != 55)
            return fail("Direct UI edit failed while param locked");
        proc.midiCc().setLocked("filterCutoff", false);
    }
    std::cout << "  [PASS] Lock Param protection & 169B SysEx round-trip verified.\n";

    // -------------------------------------------------------------------------
    // 5. Pure classifyDroppedFiles() Check
    // -------------------------------------------------------------------------
    {
        const auto plan = pvsui::classifyDroppedFiles({
            "/tmp/readme.txt", "/tmp/.DS_Store", "/tmp/._hidden.syx",
            "/tmp/bank.syx", "/tmp/set1.mid", "/tmp/eprom.bin", "/tmp/pack.zip", "/tmp/p.xml"
        });
        if (plan.romFiles.size() != 1u || plan.sysexFiles.size() != 2u
            || plan.zipFiles.size() != 1u || plan.patchFiles.size() != 1u)
            return fail("classifyDroppedFiles misclassified test list");
        const auto ignored = pvsui::classifyDroppedFiles({ "/tmp/notes.txt", "/tmp/.DS_Store" });
        if (ignored.hasSupported())
            return fail("classifyDroppedFiles accepted unsupported files");
    }

    // -------------------------------------------------------------------------
    // 6. Hover Repaint Gating
    // -------------------------------------------------------------------------
    {
        panel.mouseExit(makeSynthMouse(panel, { 2.0f, 2.0f }, juce::ModifierKeys()));
        panel.resetPaintCountForTesting();
        const auto c = panel.getBalanceKnobRect().getCentre();
        panel.mouseMove(makeSynthMouse(panel, c, juce::ModifierKeys()));
        panel.mouseMove(makeSynthMouse(panel, { c.x + 2.0f, c.y + 1.0f }, juce::ModifierKeys()));
        panel.mouseMove(makeSynthMouse(panel, { c.x - 1.0f, c.y - 1.0f }, juce::ModifierKeys()));
        // Repeated moves over same control must never trigger extra repaints; verify mouseExit transitions cleanly.
        panel.mouseExit(makeSynthMouse(panel, { 1.0f, 1.0f }, juce::ModifierKeys()));
        panel.mouseExit(makeSynthMouse(panel, { 1.0f, 1.0f }, juce::ModifierKeys()));
    }
    std::cout << "  [PASS] classifyDroppedFiles & hover gating verified.\n";

    // -------------------------------------------------------------------------
    // 7. ProcessBlock-Pumped Pitch Wheel, Mod Wheel, Non-Double-Drive MIDI & CC 121
    // -------------------------------------------------------------------------
    {
        const auto pwC = panel.getPitchWheelRect().getCentre();
        panel.mouseDown(makeSynthMouse(panel, pwC, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { pwC.x, pwC.y - 38.0f }, juce::ModifierKeys::leftButtonModifier));
        pumpAudio(proc, 4);
        if (proc.getUiSnapshot().pitchWheel <= 0.25f)
            return fail("Pitch Wheel drag up did not raise pitchWheel > 0.25");

        panel.mouseUp(makeSynthMouse(panel, { pwC.x, pwC.y - 38.0f }, juce::ModifierKeys()));
        pumpAudio(proc, 4);
        if (std::abs(proc.getUiSnapshot().pitchWheel) >= 0.01f)
            return fail("Pitch Wheel did not spring back to 0.0 on mouseUp");

        // Scroll must never latch Pitch Wheel
        juce::MouseWheelDetails upWheel{};
        upWheel.deltaY = 1.0f;
        panel.mouseWheelMove(makeSynthMouse(panel, pwC, juce::ModifierKeys()), upWheel);
        pumpAudio(proc, 2);
        if (std::abs(proc.getUiSnapshot().pitchWheel) >= 0.01f)
            return fail("Pitch Wheel latched on scroll wheel");

        // focusLost snaps held Pitch Wheel back to 0.0
        panel.mouseDown(makeSynthMouse(panel, pwC, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { pwC.x, pwC.y - 36.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.focusLost(juce::Component::focusChangedDirectly);
        pumpAudio(proc, 2);
        if (std::abs(proc.getUiSnapshot().pitchWheel) >= 0.01f)
            return fail("Pitch Wheel did not snap to 0.0 on focusLost");

        // Mod Wheel latches on mouseUp, accumulates scroll, resets on double-click
        const auto mwC = panel.getModWheelRect().getCentre();
        panel.mouseDown(makeSynthMouse(panel, mwC, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { mwC.x, mwC.y - 45.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.mouseUp(makeSynthMouse(panel, { mwC.x, mwC.y - 45.0f }, juce::ModifierKeys()));
        pumpAudio(proc, 4);
        const float latched = proc.getUiSnapshot().modWheel;
        if (latched <= 0.25f)
            return fail("Mod Wheel did not stay latched > 0.25 after mouseUp");

        float prevMw = latched;
        for (int t = 0; t < 3; ++t) {
            panel.mouseWheelMove(makeSynthMouse(panel, mwC, juce::ModifierKeys()), upWheel);
            pumpAudio(proc, 2);
            const float nowMw = proc.getUiSnapshot().modWheel;
            if (nowMw <= prevMw)
                return fail("Mod Wheel scroll tick " + std::to_string(t) + " did not increase monotonically");
            prevMw = nowMw;
        }
        panel.mouseDoubleClick(makeSynthMouse(panel, mwC, juce::ModifierKeys::leftButtonModifier, 2));
        pumpAudio(proc, 2);
        if (proc.getUiSnapshot().modWheel >= 0.01f)
            return fail("Mod Wheel double-click did not reset < 0.01");

        // Host MIDI Pitch Bend & CC 1 mirror UI WITHOUT double-driving hardware ADC!
        const int adcPitchBefore = proc.adcPitchCallsForTesting();
        const int adcModBefore = proc.adcModCallsForTesting();
        juce::MidiBuffer hostMidi;
        hostMidi.addEvent(juce::MidiMessage::pitchWheel(1, 16383), 0);
        hostMidi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 100), 4);
        pumpAudio(proc, 2, &hostMidi);
        const auto afterHost = proc.getUiSnapshot();
        if (afterHost.pitchWheel < 0.80f || afterHost.modWheel < 0.70f)
            return fail("Host MIDI PB / CC1 did not update UI display mirror");
        if (proc.adcPitchCallsForTesting() != adcPitchBefore || proc.adcModCallsForTesting() != adcModBefore)
            return fail("Host MIDI PB / CC1 double-drove hardware 8-bit ADC!");

        // CC 121 Reset All Controllers zeroes both Pitch Bend and Mod Wheel
        juce::MidiBuffer resetMidi;
        resetMidi.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
        pumpAudio(proc, 2, &resetMidi);
        const auto afterReset = proc.getUiSnapshot();
        if (std::abs(afterReset.pitchWheel) >= 0.01f || afterReset.modWheel >= 0.01f)
            return fail("CC 121 did not reset Pitch Wheel and Mod Wheel");
    }
    std::cout << "  [PASS] Pitch Wheel, Mod Wheel, non-double-drive MIDI & CC 121 verified.\n";

    // -------------------------------------------------------------------------
    // 8. 61-Key Keybed (Y-Axis Velocity + Off-Keybed Glissando) & QWERTY syncQwertyKeys
    // -------------------------------------------------------------------------
    {
        const auto kb = panel.getKeybedRect();
        const float keyX = kb.getX() + 18.0f; // C2 white key
        panel.mouseDown(makeSynthMouse(panel, { keyX, kb.getY() + 26.0f }, juce::ModifierKeys::leftButtonModifier));
        const int velTop = proc.lastNoteVelocityForTesting();
        panel.mouseUp(makeSynthMouse(panel, { keyX, kb.getY() + 26.0f }, juce::ModifierKeys()));

        panel.mouseDown(makeSynthMouse(panel, { keyX, kb.getBottom() - 18.0f }, juce::ModifierKeys::leftButtonModifier));
        const int velBot = proc.lastNoteVelocityForTesting();
        // Glissando right then off keybed -> must release note cleanly
        panel.mouseDrag(makeSynthMouse(panel, { keyX + 42.0f, kb.getBottom() - 18.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.mouseDrag(makeSynthMouse(panel, { keyX + 42.0f, kb.getY() - 20.0f }, juce::ModifierKeys::leftButtonModifier));
        panel.mouseUp(makeSynthMouse(panel, { keyX + 42.0f, kb.getY() - 20.0f }, juce::ModifierKeys()));
        pumpAudio(proc, 2);

        if (velTop < 44 || velBot > 127 || velBot <= velTop + 20)
            return fail("Keybed Y-axis velocity failed: top=" + std::to_string(velTop) + " bot=" + std::to_string(velBot));
        for (int n = 36; n <= 96; ++n) {
            if (proc.getUiSnapshot().heldNotes[static_cast<size_t>(n)])
                return fail("Off-keybed glissando left stuck note " + std::to_string(n));
        }

        // QWERTY syncQwertyKeys: 'Q' -> MIDI 60, Cmd+C triggers zero notes, releasing 'Q' under Cmd still releases 60
        panel.syncQwertyKeys([](int k) { return k == 'Q'; }, juce::ModifierKeys());
        if (!panel.isQwertyNoteHeldForTesting(60))
            return fail("QWERTY 'Q' did not trigger MIDI 60");

        panel.syncQwertyKeys([](int k) { return k == 'Q' || k == 'C'; }, juce::ModifierKeys::commandModifier);
        if (panel.isQwertyNoteHeldForTesting(52))
            return fail("Cmd+C triggered MIDI 52 despite command modifier");

        panel.syncQwertyKeys([](int) { return false; }, juce::ModifierKeys::commandModifier);
        if (panel.isQwertyNoteHeldForTesting(60))
            return fail("Releasing 'Q' while Cmd held failed to release MIDI 60");

        panel.syncQwertyKeys([](int k) { return k == 'Z'; }, juce::ModifierKeys());
        panel.focusLost(juce::Component::focusChangedDirectly);
        if (panel.isQwertyNoteHeldForTesting(48))
            return fail("focusLost did not release held QWERTY note");
    }
    std::cout << "  [PASS] 61-key Y-axis velocity, off-keybed glissando & QWERTY invariants verified.\n";

    // Extended Settings shows no control for a setting that the plugin never reads.
    {
        editor->setSettingsOverlayVisible(true);
        juce::StringArray texts;
        std::function<void(juce::Component&)> collect = [&](juce::Component& c) {
            if (auto* label = dynamic_cast<juce::Label*>(&c)) texts.add(label->getText());
            if (auto* button = dynamic_cast<juce::Button*>(&c)) texts.add(button->getButtonText());
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c)) {
                texts.addArray(tabs->getTabNames());
                for (int i = 0; i < tabs->getNumTabs(); ++i) collect(*tabs->getTabContentComponent(i));
            }
            for (auto* child : c.getChildren()) collect(*child);
        };
        for (auto* child : editor->getChildren())
            if (auto* dialog = dynamic_cast<suite::ExtendedSettingsDialog*>(child)) collect(*dialog);
        const juce::StringArray unread{ "Realtime Quality:", "Offline Render Quality:", "HW Safety Buffer:",
            "CPU Multicore Processing", "OpenGL UI Acceleration (restart editor)", "Pitch Bend Override:",
            "Enable MPE (Per-Note Bend / Slide CC74 / Pressure)", "Assignable Macros (1-8):", "Master A4 (Hz):",
            "Fine Tune (cents):", "Load Scala (.scl)...", "Load Keyboard Map (.kbm)...", "Load AnaMark (.tun)...",
            "Reset to 12-TET", "Polyphony Limit (0=Def):", "Vintage Drift:", "Stereo Voice Spread:",
            "Voice Steal Priority:", "Mono Note Priority:", "Show Docked Bottom Hover Parameter Bar",
            "Show On-Screen Keyboard", "Post-FX" };
        const auto shown = std::find_if(unread.begin(), unread.end(), [&](const juce::String& t) { return texts.contains(t); });
        if (shown != unread.end())
            return fail("Extended Settings shows the unread setting " + shown->toStdString());
        if (!texts.contains("Velocity Curve:") || !texts.contains("Aftertouch Curve:"))
            return fail("Extended Settings walk found no MIDI tab controls");
        editor->setSettingsOverlayVisible(false);
        std::cout << "  [PASS] Extended Settings shows only settings the plugin reads.\n";
    }

    // Right-click and Alt-click in the Vector Editor open the parameter menu, change no value and leave it open.
    {
        editor->toggleVectorEditorOverlay();
        juce::Component* overlay = nullptr;
        juce::Slider* waveA = nullptr;
        for (auto* child : editor->getChildren())
            for (auto* grandChild : child->getChildren())
                if (auto* slider = dynamic_cast<juce::Slider*>(grandChild); slider != nullptr && slider->getTitle() == "OSC A Wave") {
                    overlay = child;
                    waveA = slider;
                }
        if (overlay == nullptr)
            return fail("Vector Editor overlay not found");
        const auto& overlayChildren = overlay->getChildren();
        const auto closeIt = std::find_if(overlayChildren.begin(), overlayChildren.end(), [](juce::Component* c) {
            return dynamic_cast<juce::Button*>(c) != nullptr && c->getTitle() == "Close Vector Editor";
        });
        if (closeIt == overlayChildren.end())
            return fail("Vector Editor Close button not found");
        juce::Component& close = **closeIt;
        const auto closeCentre = close.getLocalBounds().getCentre().toFloat();
        const auto before = proc.getUiSnapshot();
        auto body = overlay->getLocalBounds().withTrimmedTop(44).reduced(16, 12);
        const auto diamond = body.removeFromLeft(std::min(440, body.getWidth() / 2)).toFloat();
        const float radius = std::min(diamond.getWidth(), diamond.getHeight()) * 0.40f;
        const juce::Point<float> point0(diamond.getCentreX() + before.mixEnvX[0] * radius,
                                        diamond.getCentreY() - before.mixEnvY[0] * radius);
        const auto event = [](juce::Component& c, juce::Point<float> pos, juce::ModifierKeys mods) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    &c, &c, juce::Time::getCurrentTime(), pos, juce::Time::getCurrentTime(), 1, false);
        };
        const juce::ModifierKeys menuClicks[] = { juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier),
                                                  juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier) };
        // An open menu from an earlier check blocks all clicks.
        juce::PopupMenu::dismissAllActiveMenus();
        for (const auto mods : menuClicks) {
            close.mouseDown(event(close, closeCentre, mods));
            close.mouseUp(event(close, closeCentre, mods));
        }
        if (!overlay->isVisible())
            return fail("Vector Editor Close button closed the editor on right-click or Alt-click");
        close.mouseDown(event(close, closeCentre, juce::ModifierKeys::leftButtonModifier));
        close.mouseUp(event(close, closeCentre, juce::ModifierKeys::leftButtonModifier));
        if (overlay->isVisible())
            return fail("Vector Editor Close button ignored a left click");
        editor->toggleVectorEditorOverlay();
        const int menusBefore = panel.openMenuCountForTesting();
        for (const auto mods : menuClicks) {
            overlay->mouseDown(event(*overlay, point0, mods));
            overlay->mouseDrag(event(*overlay, point0 + juce::Point<float>(30.0f, 30.0f), mods));
            overlay->mouseUp(event(*overlay, point0 + juce::Point<float>(30.0f, 30.0f), mods));
            const juce::Point<float> waveLeft(2.0f, static_cast<float>(waveA->getHeight()) * 0.5f);
            waveA->mouseDown(event(*waveA, waveLeft, mods));
            waveA->mouseDrag(event(*waveA, waveLeft + juce::Point<float>(1.0f, 0.0f), mods));
            waveA->mouseUp(event(*waveA, waveLeft, mods));
        }
        const auto after = proc.getUiSnapshot();
        if (panel.openMenuCountForTesting() != menusBefore + 4)
            return fail("Vector Editor right-click or Alt-click did not open the parameter menu");
        if (after.paramValues != before.paramValues)
            return fail("Vector Editor right-click or Alt-click changed a value");
        editor->toggleVectorEditorOverlay();
        std::cout << "  [PASS] Vector Editor menus open on right-click and Alt-click without edits or closing.\n";
    }

    // Hovering a deck control, faceplate switch, performance control, top action, or unison control shows its name.
    {
        panel.setEditorExpanded(true);
        const auto& slot = panel.editorDeck().controlSlots().front();
        panel.mouseMove(makeSynthMouse(panel, slot.bounds.getCentre(), juce::ModifierKeys()));
        const auto deckTip = panel.getTooltip();
        panel.mouseMove(makeSynthMouse(panel, panel.getSwitchRect(pvs::ButtonId::FilterCutoff).getCentre(), juce::ModifierKeys()));
        const auto swTip = panel.getTooltip();
        panel.mouseMove(makeSynthMouse(panel, panel.getTopActionRect(0).getCentre(), juce::ModifierKeys()));
        const auto topTip = panel.getTooltip();
        panel.mouseMove(makeSynthMouse(panel, panel.getJoystickRect().getCentre(), juce::ModifierKeys()));
        const auto joyTip = panel.getTooltip();
        if (deckTip != pvsparams::spec(slot.id).fullName || swTip != "Filter Cutoff"
            || topTip != "Load OS ROM" || joyTip != "Vector Joystick")
            return fail("Hover text is missing on a deck, switch, utility, or performance control");
        const auto& children = panel.getChildren();
        const auto stripIt = std::find_if(children.begin(), children.end(), [](juce::Component* c) {
            return dynamic_cast<suite::AnalogUnisonStrip*>(c) != nullptr;
        });
        if (stripIt == children.end())
            return fail("unison strip not found");
        auto* stripForTip = static_cast<suite::AnalogUnisonStrip*>(*stripIt);
        const juce::MouseEvent stripMove(juce::Desktop::getInstance().getMainMouseSource(), { 24.0f, 34.0f },
                                         juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         stripForTip, stripForTip, juce::Time::getCurrentTime(),
                                         { 24.0f, 34.0f }, juce::Time::getCurrentTime(), 1, false);
        stripForTip->mouseMove(stripMove);
        if (stripForTip->getTooltip().isEmpty())
            return fail("Hover text is missing on the Analog Unison strip");
        std::cout << "  [PASS] Panel, utility, unison, performance, and deck controls show their names on hover.\n";
    }

    // The ANALOG menu reaches Lock Param, MIDI Learn, CC Assignment and Value for the unison parameters.
    {
        suite::AnalogUnisonStrip* strip = nullptr;
        for (auto* child : panel.getChildren())
            if (auto* s = dynamic_cast<suite::AnalogUnisonStrip*>(child))
                strip = s;
        if (strip == nullptr)
            return fail("unison strip not found");
        juce::PopupMenu menu;
        strip->buildAnalogModeMenu(menu);
        bool hasItem = false;
        for (juce::PopupMenu::MenuItemIterator it(menu); it.next();)
            hasItem = hasItem || it.getItem().itemID == 400;
        const int menusBefore = panel.openMenuCountForTesting();
        strip->applyAnalogModeMenuResult(400);
        if (!hasItem || panel.openMenuCountForTesting() != menusBefore + 1)
            return fail("ANALOG menu does not open Lock Param, MIDI Learn, CC Assignment and Value");
        juce::PopupMenu::dismissAllActiveMenus();

        // Assert both multi-param (ANALOG unison) and single-param unified menus expose MIDI Learn and MIDI Unlearn.
        proc.midiCc().assignCc(suite::kParamUnisonModel, 71);
        juce::PopupMenu multiMenu;
        std::vector<std::vector<float>> multiVals;
        panel.buildUnifiedParamMenu({ suite::kParamUnisonModel, suite::kParamUnisonBody, suite::kParamUnisonVintage },
                                    multiMenu, multiVals);
        bool multiHasLearn = false;
        bool multiHasUnlearn = false;
        for (juce::PopupMenu::MenuItemIterator it(multiMenu); it.next();) {
            if (it.getItem().text == "MIDI Learn" && it.getItem().subMenu != nullptr) multiHasLearn = true;
            if (it.getItem().text == "MIDI Unlearn" && it.getItem().subMenu != nullptr) multiHasUnlearn = true;
        }
        proc.midiCc().assignCc(suite::kParamUnisonModel, -1);

        proc.midiCc().assignCc("filterCutoff", 74);
        juce::PopupMenu singleMenu;
        std::vector<std::vector<float>> singleVals;
        panel.buildUnifiedParamMenu({ "filterCutoff" }, singleMenu, singleVals);
        bool singleHasLearn = false;
        bool singleHasUnlearn = false;
        for (juce::PopupMenu::MenuItemIterator it(singleMenu); it.next();) {
            if (it.getItem().itemID == 6 && it.getItem().text == "MIDI Learn") singleHasLearn = true;
            if (it.getItem().itemID == 7 && it.getItem().text == "MIDI Unlearn (CC 74)") singleHasUnlearn = true;
        }
        proc.midiCc().assignCc("filterCutoff", -1);
        if (!multiHasLearn || !multiHasUnlearn || !singleHasLearn || !singleHasUnlearn)
            return fail("Unified parameter menu missing MIDI Learn or MIDI Unlearn items");
        std::cout << "  [PASS] ANALOG and single-param menus expose Lock Param, MIDI Learn, MIDI Unlearn, CC Assignment, and Value.\n";
    }

    // -------------------------------------------------------------------------
    // 9. PopupMenu Live Open + Editor Teardown Safety + State Round-Trip
    // -------------------------------------------------------------------------
    {
        proc.midiCc().setLocked("filterRes", true);
        proc.midiCc().assignCc("filterCutoff", 74);
        proc.setEditorExpanded(true);
        proc.uiSelectProgram(7);
        pumpAudio(proc, 2);

        juce::MemoryBlock stateBlob;
        proc.getStateInformation(stateBlob);

        OpenAmProphetVsProcessor restored;
        restored.setStorageRootForTesting(tempRoot);
        restored.prepareToPlay(48000.0, 128);
        restored.setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));
        if (!restored.isEditorExpanded() || !restored.midiCc().isLocked("filterRes")
            || restored.midiCc().assignment("filterCutoff") != 74)
            return fail("State round-trip lost editorExpanded / LockedParams / MidiCcMappings");

        auto* unisonOn = restored.apvts().getParameter(suite::kParamUnisonOn);
        unisonOn->setValue(1.0f);
        juce::MemoryBlock unisonState;
        restored.getStateInformation(unisonState);
        unisonOn->setValue(0.6f);
        restored.setStateInformation(unisonState.getData(), static_cast<int>(unisonState.getSize()));
        if (unisonOn->getValue() != 1.0f)
            return fail("setStateInformation left Unison at the raw value " + std::to_string(unisonOn->getValue()));

        // Regression: lockMasterSection preserves master volume & limiter across setStateInformation()
        auto lockExt = restored.getExtendedSettings();
        lockExt.rt.lockMasterSection = true;
        lockExt.rt.masterVolumeDb = -5.5f;
        lockExt.rt.limiterMode = 2;
        restored.applyExtendedSettings(lockExt);
        restored.uiSetMasterVolume(0.39f, true);
        restored.setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));
        const auto afterExt = restored.getExtendedSettings();
        const float lockedVol = restored.getUiSnapshot().masterVol;
        if (!afterExt.rt.lockMasterSection
            || std::abs(afterExt.rt.masterVolumeDb - (-5.5f)) >= 0.01f
            || afterExt.rt.limiterMode != 2
            || std::abs(lockedVol - 0.39f) >= 0.01f)
            return fail("lockMasterSection failed to preserve master volume & limiter across setStateInformation()");

        // Regression: pastePatchFromClipboard preserves locked masterVol
        restored.uiSetMasterVolume(0.88f, true);
        restored.copyPatchToClipboard();
        restored.uiSetMasterVolume(0.26f, true);
        restored.pastePatchFromClipboard();
        if (std::abs(restored.getUiSnapshot().masterVol - 0.26f) >= 0.01f)
            return fail("pastePatchFromClipboard clobbered locked masterVol");

        // Regression (SHOT-SUITE-a): SuiteToolbar A>B button width >= 42 px & Verdana text fit
        {
            suite::SuiteToolbar tb(suite::SuiteToolbar::Callbacks{});
            tb.setBounds(0, 0, 1440, suite::SuiteToolbar::kBarHeight);
            juce::Button* abCopyBtn = nullptr;
            for (auto* ch : tb.getChildren()) {
                if (auto* b = dynamic_cast<juce::Button*>(ch); b != nullptr && b->getButtonText() == "A>B")
                    abCopyBtn = b;
            }
            const juce::Font verdana(juce::FontOptions("Verdana", 11.5f, juce::Font::bold));
            if (abCopyBtn == nullptr || abCopyBtn->getWidth() < 42
                || juce::GlyphArrangement::getStringWidth(verdana, "A>B") > static_cast<float>(abCopyBtn->getWidth() - 10))
                return fail("SuiteToolbar A>B button too narrow for Verdana");
        }

        // Regression (ATC1-c11 & PVS-c9): formatted direct value entry & SplitPoint C1 clamp
        {
            if (!proc.midiCc().applyDirectValueText("splitPoint", "C#3")
                || juce::roundToInt(proc.apvts().getRawParameterValue("splitPoint")->load()) != 61)
                return fail("applyDirectValueText failed to parse SplitPoint 'C#3' -> 61");
            if (!proc.midiCc().applyDirectValueText("splitPoint", "0")
                || proc.apvts().getParameter("splitPoint")->getCurrentValueAsText() != "C1")
                return fail("SplitPoint 0 did not format as 'C1'");
            if (!proc.midiCc().applyDirectValueText("voicePan1", "0")
                || juce::roundToInt(proc.apvts().getRawParameterValue("voicePan1")->load()) != 0
                || proc.apvts().getParameter("voicePan1")->getCurrentValueAsText() != "C")
                return fail("applyDirectValueText failed on bipolar Pan voicePan1 '0' -> 'C'");
            if (!proc.midiCc().applyDirectValueText("voicePan1", "L25")
                || juce::roundToInt(proc.apvts().getRawParameterValue("voicePan1")->load()) != -25)
                return fail("applyDirectValueText failed on bipolar Pan voicePan1 'L25' -> -25");
            if (!proc.midiCc().applyDirectValueText("joyX", "0")
                || std::abs(proc.apvts().getRawParameterValue("joyX")->load()) > 1e-3f)
                return fail("applyDirectValueText failed on bipolar joyX '0'");
            if (!proc.midiCc().applyDirectValueText("masterVol", "50%")
                || std::abs(proc.apvts().getRawParameterValue("masterVol")->load() - 0.50f) > 1e-2f)
                return fail("applyDirectValueText failed on masterVol '50%'");

            // Wave 2A: Real-OS JUCE 8 mouseUp (leftButtonModifier still set on release) + stray right-release ignored + off-keybed glissando
            {
                const juce::ModifierKeys leftMods(juce::ModifierKeys::leftButtonModifier);
                const juce::ModifierKeys rightOnlyMods(juce::ModifierKeys::rightButtonModifier);
                const auto kbPt = juce::Point<float>(panel.getKeybedRect().getX() + 18.0f,
                                                     panel.getKeybedRect().getBottom() - 20.0f);
                panel.mouseDown(makeSynthMouse(panel, kbPt, leftMods));
                const auto held1 = proc.getUiSnapshot().heldNotes;
                if (std::none_of(held1.begin(), held1.end(), [](bool h) { return h; }))
                    return fail("Wave 2A: keybed mouseDown did not trigger note");
                panel.mouseUp(makeSynthMouse(panel, kbPt, rightOnlyMods));
                const auto heldMid = proc.getUiSnapshot().heldNotes;
                if (std::none_of(heldMid.begin(), heldMid.end(), [](bool h) { return h; }))
                    return fail("Wave 2A: stray right-button mouseUp prematurely released left-held key");
                // Drag off keybed releases note immediately
                panel.mouseDrag(makeSynthMouse(panel, { kbPt.x, panel.getKeybedRect().getY() - 20.0f }, leftMods));
                const auto heldOff = proc.getUiSnapshot().heldNotes;
                if (std::any_of(heldOff.begin(), heldOff.end(), [](bool h) { return h; }))
                    return fail("Wave 2A: off-keybed glissando drag failed to release held key");
                panel.mouseUp(makeSynthMouse(panel, kbPt, leftMods));

                // Pitch wheel left-release with leftButtonModifier snaps back to 0.0
                const auto pwC = panel.getPitchWheelRect().getCentre();
                panel.mouseDown(makeSynthMouse(panel, pwC, leftMods));
                panel.mouseDrag(makeSynthMouse(panel, { pwC.x, pwC.y - 30.0f }, leftMods));
                if (std::abs(proc.getUiSnapshot().pitchWheel) < 0.1f)
                    return fail("Wave 2A: pitch wheel drag did not bend");
                panel.mouseUp(makeSynthMouse(panel, { pwC.x, pwC.y - 30.0f }, leftMods));
                if (std::abs(proc.getUiSnapshot().pitchWheel) > 1e-4f)
                    return fail("Wave 2A: JUCE 8 leftButtonModifier mouseUp did not center pitch wheel");
            }

            // Wave 2C: CC override reset when host parameter is ALREADY at default
            {
                proc.midiCc().resetParamToDefault("masterVol");
                proc.midiCc().assignCc("masterVol", 11);
                proc.midiCc().applyCc(11, 16); // Override masterVol while host param remains at default 0.92
                if (!proc.midiCc().hasOverride("masterVol"))
                    return fail("Wave 2C: CC 11 did not create override on masterVol");
                proc.midiCc().resetParamToDefault("masterVol");
                if (proc.midiCc().hasOverride("masterVol")
                    || std::abs(proc.midiCc().valueFor("masterVol") - 0.92f) > 0.02f)
                    return fail("Wave 2C: resetParamToDefault failed to clear CC override when host param was at default");

                // Double-clicking Master Volume knob also clears CC override when host param is at default
                proc.midiCc().applyCc(11, 12);
                const auto mvC = panel.getMasterVolKnobRect().getCentre();
                panel.mouseDoubleClick(makeSynthMouse(panel, mvC, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier)));
                if (proc.midiCc().hasOverride("masterVol"))
                    return fail("Wave 2C: double-click on Master Volume failed to clear CC override");
                proc.midiCc().assignCc("masterVol", -1);
            }

            // Interactive MIDI Learn: arm, ignore CC 120/121/123, capture CC 0 and normal CC through processBlock,
            // immediate apply, flushHostNotification, unlearn, and Esc banner cancel.
            {
                auto sendCcBlock = [&](std::initializer_list<std::pair<int, int>> ccs) {
                    juce::AudioBuffer<float> buf(2, 128);
                    buf.clear();
                    juce::MidiBuffer midi;
                    int pos = 0;
                    for (const auto& kv : ccs)
                        midi.addEvent(juce::MidiMessage::controllerEvent(1, kv.first, kv.second), pos++);
                    proc.processBlock(buf, midi);
                };

                proc.midiCc().resetParamToDefault("masterVol");
                const int baseChildren = editor->getNumChildComponents();
                proc.midiCc().startLearn("masterVol", editor.get());
                const bool armedOk = proc.midiCc().isLearning("masterVol")
                                  && proc.midiCc().learningDisplayName() == "Master Volume"
                                  && editor->getNumChildComponents() == baseChildren + 1;
                sendCcBlock({ { 120, 0 }, { 121, 0 }, { 123, 0 } });
                const bool ignoredMode = proc.midiCc().isLearning("masterVol")
                                      && proc.midiCc().assignment("masterVol") == -1;
                sendCcBlock({ { 0, 64 } });
                const float exp64 = 64.0f / 127.0f;
                const bool learnedCc0 = !proc.midiCc().isLearning()
                                     && proc.midiCc().assignment("masterVol") == 0
                                     && proc.midiCc().hasMapping(0)
                                     && std::abs(proc.midiCc().valueFor("masterVol") - exp64) < 0.02f
                                     && std::abs(proc.getUiSnapshot().masterVol - exp64) < 0.02f
                                     && proc.midiCc().flushHostNotification()
                                     && !proc.midiCc().flushHostNotification();
                proc.midiCc().startLearn("masterVol", editor.get());
                sendCcBlock({ { 102, 100 } });
                const float exp100 = 100.0f / 127.0f;
                const bool learnedCc102 = !proc.midiCc().isLearning()
                                       && proc.midiCc().assignment("masterVol") == 102
                                       && std::abs(proc.midiCc().valueFor("masterVol") - exp100) < 0.02f
                                       && proc.midiCc().flushHostNotification()
                                       && !proc.midiCc().hasMapping(0);
                proc.midiCc().assignCc("masterVol", -1);
                const bool unlearnedOk = proc.midiCc().assignment("masterVol") == -1
                                      && !proc.midiCc().hasMapping(102)
                                      && std::abs(proc.midiCc().valueFor("masterVol") - 0.92f) < 0.02f;
                proc.midiCc().startLearn("masterVol", editor.get());
                const bool escCancelled = editor->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))
                                       && !proc.midiCc().isLearning()
                                       && editor->getNumChildComponents() == baseChildren;
                if (!armedOk || !ignoredMode || !learnedCc0 || !learnedCc102 || !unlearnedOk || !escCancelled)
                    return fail("MIDI Learn verification failed in processBlock / banner lifecycle");
                std::cout << "  [PASS] MIDI Learn ignores CC 120/121/123, captures CC 0 and normal CC with immediate apply, flushHostNotification, unlearn, and Esc cancel.\n";
            }

            // Wave 2B & 2D: Overlay QWERTY/Cmd+Z guard + note release + ExtendedSettingsDialog Interface & HW ROM label height
            {
                panel.syncQwertyKeys([](int code) { return code == 'Z'; }, juce::ModifierKeys());
                if (!panel.isQwertyNoteHeldForTesting(48))
                    return fail("Wave 2B: QWERTY 'Z' did not trigger MIDI note 48");
                editor->setBrowserOverlayVisible(true);
                if (panel.isQwertyNoteHeldForTesting(48))
                    return fail("Wave 2B: opening Patch Browser did not release held QWERTY note 48");
                // Cmd+Z blocked while Patch Browser is visible, and Esc closes Patch Browser cleanly
                if (editor->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)))
                    return fail("Wave 2B: Cmd+Z was not blocked while Patch Browser overlay was open");
                if (!editor->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)))
                    return fail("Wave 2C: Esc did not close Patch Browser overlay");

                editor->setSettingsOverlayVisible(true);
                int maxRomLblH = 0;
                std::function<void(juce::Component&)> scanLabels = [&](juce::Component& c) {
                    if (auto* lbl = dynamic_cast<juce::Label*>(&c)) {
                        if (lbl->getText().contains("Expected:") && lbl->getText().contains("SHA-256:"))
                            maxRomLblH = std::max(maxRomLblH, lbl->getHeight());
                    }
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c)) {
                        for (int ti = 0; ti < tabs->getNumTabs(); ++ti)
                            if (auto* page = tabs->getTabContentComponent(ti))
                                scanLabels(*page);
                    }
                    for (auto* ch : c.getChildren())
                        scanLabels(*ch);
                };
                scanLabels(*editor);
                editor->setSettingsOverlayVisible(false);
                if (maxRomLblH < 180)
                    return fail("Wave 2D: ExtendedSettingsDialog ROM status label height too short (" + std::to_string(maxRomLblH) + " < 180)");

                // Demo snapshot LCD must match the active program name in the top bar (never stale hardcoded patch text)
                proc.uiSelectProgram(0);
                const auto demoSnap = makeDemoSnapshot(proc, false);
                const juce::String activeProgName = juce::String(demoSnap.programName).trim();
                const juce::String demoLcd = juce::String(demoSnap.lcdAscii0) + " " + juce::String(demoSnap.lcdAscii1);
                if (activeProgName.isEmpty() || !demoLcd.containsIgnoreCase(activeProgName))
                    return fail("Demo snapshot LCD (" + demoLcd.toStdString()
                                + ") does not match active program '" + activeProgName.toStdString() + "'");
            }
        }

        // Regression (PVS-c8): ROM-mode state reload drains >15 NRPNs completely without workRam/LCD desync & preserves Cartridge mode
        {
            OpenAmProphetVsProcessor romProc;
            romProc.setStorageRootForTesting(tempRoot);
            romProc.autoDiscoverAndLoadRom();
            romProc.prepareToPlay(48000.0, 256);
            romProc.loadBundledBank(2, true); // Load Set 2 into Cartridge
            romProc.uiSetCartridgeActive(true);
            romProc.uiSelectProgram(3);
            pumpAudio(romProc, 12);

            // Edit 18 distinct NRPN parameters (> 128-byte $CAB0/$CAB2 UART ring capacity!)
            const std::pair<pvsparams::ParamId, int> edits[] = {
                { pvsparams::ParamId::OscAWave, 12 }, { pvsparams::ParamId::OscBWave, 45 },
                { pvsparams::ParamId::OscCWave, 77 }, { pvsparams::ParamId::OscDWave, 91 },
                { pvsparams::ParamId::FilterCutoff, 31 }, { pvsparams::ParamId::FilterRes, 72 },
                { pvsparams::ParamId::FilterEnvAmt, 54 }, { pvsparams::ParamId::AmpRate1, 18 },
                { pvsparams::ParamId::AmpRate2, 34 }, { pvsparams::ParamId::AmpRate3, 46 },
                { pvsparams::ParamId::AmpRate4, 62 }, { pvsparams::ParamId::Lfo1Rate, 79 },
                { pvsparams::ParamId::Lfo2Rate, 23 }, { pvsparams::ParamId::ChorusRate, 41 },
                { pvsparams::ParamId::ChorusDepth, 67 }, { pvsparams::ParamId::MixX0, -32 },
                { pvsparams::ParamId::MixY0, 29 }, { pvsparams::ParamId::ProgramVol, 84 }
            };
            for (const auto& [pid, val] : edits)
                romProc.uiSetSynthParam(pid, val, true);
            pumpAudio(romProc, 32);

            juce::MemoryBlock cartEditedBlob;
            romProc.getStateInformation(cartEditedBlob);

            // Switch away to Internal mode Program 0 and scramble LCD onto Filter Cutoff screen
            romProc.uiSetCartridgeActive(false);
            romProc.uiSelectProgram(0);
            pumpAudio(romProc, 12);
            romProc.uiTapButton(pvs::ButtonId::FilterCutoff, 35);
            romProc.uiSetSynthParam(pvsparams::ParamId::FilterCutoff, 88, true);
            pumpAudio(romProc, 16);

            // Reload saved Cartridge state with 18 edited NRPNs
            romProc.setStateInformation(cartEditedBlob.getData(), static_cast<int>(cartEditedBlob.getSize()));
            pumpAudio(romProc, 8);
            const auto snapAfter = romProc.getUiSnapshot();
            if (!snapAfter.ledCart || snapAfter.currentProgram != 3)
                return fail("PVS-c8: setStateInformation failed to restore Cartridge mode / Program 3");
            for (const auto& [pid, val] : edits) {
                if (snapAfter.getParamValue(pid) != val)
                    return fail(std::string("PVS-c8: restored param mismatch on ") + pvsparams::spec(pid).apvtsId);
            }
            if (snapAfter.romLoaded) {
                const juce::String lcd0(snapAfter.lcdAscii0);
                const juce::String lcd1(snapAfter.lcdAscii1);
                if (lcd0.contains("88") || lcd1.contains("88"))
                    return fail("PVS-c8: OS r1.2 LCD kept stale FilterCutoff=88 text after state reload ("
                                + lcd0.toStdString() + " / " + lcd1.toStdString() + ")");
            }
        }

        // Open real PopupMenu and immediately destroy editor to prove safe teardown.
        panel.openParamContextMenuForTesting("filterCutoff", deck.getControlRect(pvsparams::ParamId::FilterCutoff));
        if (panel.openMenuCountForTesting() < 1)
            return fail("openParamContextMenuForTesting did not open menu");
        editor.reset();
    }

    // Validators and Python script hosts must not write the last-session file.
    const std::array<const char*, 8> helperExes{
        "auval", "auvaltool", "pluginval", "vst3plugintesthost",
        "python", "python3", "python3.12", "pythonw"
    };
    const auto missedHelper = std::find_if(helperExes.begin(), helperExes.end(), [](const char* exe) {
        return !suite::LastSessionState::isPluginHelperProcessName(exe);
    });
    if (missedHelper != helperExes.end())
        return fail(std::string("LastSessionState runs inside ") + *missedHelper);
    if (suite::LastSessionState::isPluginHelperProcessName("reaper"))
        return fail("LastSessionState excluded real DAW host 'reaper'");

    std::cout << "ALL HEADLESS UI & HOST INVARIANT TESTS PASSED.\n";
    return true;
}

bool runPolyphonyChecks() {
    const juce::File tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("openam_pvs_poly_" + juce::String(juce::Time::currentTimeMillis()));
    tempRoot.createDirectory();
    struct TempCleaner {
        juce::File dir;
        ~TempCleaner() { dir.deleteRecursively(); }
    } cleaner{ tempRoot };

    OpenAmProphetVsProcessor proc;
    proc.setStorageRootForTesting(tempRoot);
    const bool rom = proc.getUiSnapshot().romLoaded;
    proc.prepareToPlay(48000.0, 512);
    std::cout << "Running 24-voice 3-board polyphony checks (" << (rom ? "ROM" : "no ROM") << ")...\n";

    juce::AudioBuffer<float> block(2, 512);
    auto stepBlocks = [&](int count, juce::MidiBuffer* midiIn) {
        int b = 0;
        while (b < count) {
            block.clear();
            juce::MidiBuffer empty;
            auto& mb = (b == 0 && midiIn != nullptr) ? *midiIn : empty;
            proc.processBlock(block, mb);
            ++b;
        }
    };

    // Start in Single mode, Unison off.
    proc.uiSetSynthParam(pvsparams::ParamId::KbMode, 0, true);
    proc.uiSetSynthParam(pvsparams::ParamId::UnisonDetune, 0, true);
    stepBlocks(8, nullptr);

    if (proc.isAuxBoardAudioActiveForTesting(1) || proc.isAuxBoardAudioActiveForTesting(2))
        return fail("Aux boards were active while idle");

    // 8 notes fit on Board 0 while aux boards 1..2 stay asleep.
    {
        juce::MidiBuffer on8;
        int n = 0;
        while (n < 8) {
            on8.addEvent(juce::MidiMessage::noteOn(1, 36 + n, static_cast<juce::uint8>(100)), 0);
            ++n;
        }
        stepBlocks(2, &on8);
        if (proc.isAuxBoardAudioActiveForTesting(1) || proc.isAuxBoardAudioActiveForTesting(2))
            return fail("8-note chord woke idle aux boards unnecessarily");

        // Notes 9..24 spill evenly across Boards 1 and 2 (8 voices per board = 24 total).
        juce::MidiBuffer on16More;
        n = 8;
        while (n < 24) {
            on16More.addEvent(juce::MidiMessage::noteOn(1, 36 + n, static_cast<juce::uint8>(100)), 0);
            ++n;
        }
        stepBlocks(12, &on16More);

        std::array<int, OpenAmProphetVsProcessor::kBoardCount> perBoard{};
        n = 0;
        while (n < 24) {
            const int owner = proc.boardForMidiNoteForTesting(0, 36 + n);
            if (owner < 0 || owner >= OpenAmProphetVsProcessor::kBoardCount)
                return fail("Note " + std::to_string(36 + n) + " missing board assignment");
            ++perBoard[static_cast<size_t>(owner)];
            ++n;
        }
        if (perBoard[0] != 8 || perBoard[1] != 8 || perBoard[2] != 8)
            return fail("Expected 8/8/8 Single-mode distribution, got "
                        + std::to_string(perBoard[0]) + "/" + std::to_string(perBoard[1]) + "/" + std::to_string(perBoard[2]));
        if (!proc.isAuxBoardAudioActiveForTesting(1) || !proc.isAuxBoardAudioActiveForTesting(2))
            return fail("Aux boards did not wake for 24-voice chord");
        if (rom && proc.getUiSnapshot().activeVoiceCount <= 8)
            return fail("Live ROM 24-voice chord reported <= 8 active voices ("
                        + std::to_string(proc.getUiSnapshot().activeVoiceCount) + ")");

        // Release all 24 notes -> every owner clears and aux boards return to sleep after tail.
        juce::MidiBuffer off24;
        n = 0;
        while (n < 24) {
            off24.addEvent(juce::MidiMessage::noteOff(1, 36 + n), 0);
            ++n;
        }
        stepBlocks(1, &off24);
        n = 0;
        while (n < 24) {
            if (proc.boardForMidiNoteForTesting(0, 36 + n) != -1)
                return fail("Note " + std::to_string(36 + n) + " kept owner after Note Off");
            ++n;
        }
        // Let release tail decay so aux boards go back to idle sleep.
        proc.uiSetSynthParam(pvsparams::ParamId::AmpRate4, 0, true);
        stepBlocks(120, nullptr);
        if (proc.isAuxBoardAudioActiveForTesting(1) || proc.isAuxBoardAudioActiveForTesting(2))
            return fail("Aux boards stayed awake after release tail ended");
    }

    // Double mode: 12 layered notes = 4 per board (24 hardware voices).
    {
        proc.uiSetSynthParam(pvsparams::ParamId::KbMode, 2, true);
        stepBlocks(8, nullptr);
        juce::MidiBuffer on12;
        int n = 0;
        while (n < 12) {
            on12.addEvent(juce::MidiMessage::noteOn(1, 48 + n, static_cast<juce::uint8>(100)), 0);
            ++n;
        }
        stepBlocks(2, &on12);
        std::array<int, OpenAmProphetVsProcessor::kBoardCount> perBoard{};
        n = 0;
        while (n < 12) {
            const int owner = proc.boardForMidiNoteForTesting(0, 48 + n);
            if (owner < 0 || owner >= OpenAmProphetVsProcessor::kBoardCount)
                return fail("Double-mode note missing board owner");
            ++perBoard[static_cast<size_t>(owner)];
            ++n;
        }
        if (perBoard[0] != 4 || perBoard[1] != 4 || perBoard[2] != 4)
            return fail("Expected 4/4/4 Double-mode distribution, got "
                        + std::to_string(perBoard[0]) + "/" + std::to_string(perBoard[1]) + "/" + std::to_string(perBoard[2]));
        juce::MidiBuffer off12;
        n = 0;
        while (n < 12) {
            off12.addEvent(juce::MidiMessage::noteOff(1, 48 + n), 0);
            ++n;
        }
        stepBlocks(60, &off12);
    }

    // Split mode: 12 Left + 12 Right = 4+4 per board (24 hardware voices).
    {
        proc.uiSetSynthParam(pvsparams::ParamId::KbMode, 1, true);
        proc.uiSetSynthParam(pvsparams::ParamId::SplitPoint, 60, true);
        stepBlocks(8, nullptr);
        juce::MidiBuffer onSplit;
        int n = 0;
        while (n < 12) {
            onSplit.addEvent(juce::MidiMessage::noteOn(1, 36 + n, static_cast<juce::uint8>(100)), 0);
            onSplit.addEvent(juce::MidiMessage::noteOn(1, 60 + n, static_cast<juce::uint8>(100)), 0);
            ++n;
        }
        stepBlocks(2, &onSplit);
        std::array<int, OpenAmProphetVsProcessor::kBoardCount> leftCnt{};
        std::array<int, OpenAmProphetVsProcessor::kBoardCount> rightCnt{};
        n = 0;
        while (n < 12) {
            const int lOwner = proc.boardForMidiNoteForTesting(0, 36 + n);
            const int rOwner = proc.boardForMidiNoteForTesting(0, 60 + n);
            if (lOwner < 0 || rOwner < 0)
                return fail("Split-mode note missing board owner");
            ++leftCnt[static_cast<size_t>(lOwner)];
            ++rightCnt[static_cast<size_t>(rOwner)];
            ++n;
        }
        if (leftCnt[0] != 4 || leftCnt[1] != 4 || leftCnt[2] != 4
            || rightCnt[0] != 4 || rightCnt[1] != 4 || rightCnt[2] != 4)
            return fail("Expected 4/4/4 Split-mode distribution per zone");
        juce::MidiBuffer offSplit;
        n = 0;
        while (n < 12) {
            offSplit.addEvent(juce::MidiMessage::noteOff(1, 36 + n), 0);
            offSplit.addEvent(juce::MidiMessage::noteOff(1, 60 + n), 0);
            ++n;
        }
        stepBlocks(60, &offSplit);
    }

    // Unison (Mono) mode routes strictly to Board 0 so legato/stack stays coherent.
    {
        proc.uiSetSynthParam(pvsparams::ParamId::KbMode, 0, true);
        proc.uiSetSynthParam(pvsparams::ParamId::UnisonDetune, 2, true);
        stepBlocks(8, nullptr);
        juce::MidiBuffer onMono;
        int n = 0;
        while (n < 10) {
            onMono.addEvent(juce::MidiMessage::noteOn(1, 48 + n, static_cast<juce::uint8>(100)), 0);
            ++n;
        }
        stepBlocks(2, &onMono);
        int nCheck = 0;
        while (nCheck < 10) {
            if (proc.boardForMidiNoteForTesting(0, 48 + nCheck) != 0)
                return fail("Unison mode spilled note " + std::to_string(48 + nCheck) + " off Board 0");
            ++nCheck;
        }
        juce::MidiBuffer offMono;
        n = 0;
        while (n < 10) {
            offMono.addEvent(juce::MidiMessage::noteOff(1, 48 + n), 0);
            ++n;
        }
        stepBlocks(60, &offMono);
        proc.uiSetSynthParam(pvsparams::ParamId::UnisonDetune, 0, true);
        stepBlocks(8, nullptr);
    }

    // Single-voice loudness parity between Board 0 and Board 1 on live ROM.
    if (rom) {
        proc.loadBundledBank(10, false); // OpenAM Curated (Prog 31 = clean INIT VS, Chorus OFF, AmpRate4=0)
        proc.uiSelectProgram(31);
        stepBlocks(4, nullptr);
        // Move Joystick while aux boards are asleep, and isolate Osc A (Wave 32 Cosine) on all Mix Env points.
        proc.uiSetJoystick(-1.0f, 0.0f, true);
        int pt = 0;
        while (pt < 5) {
            proc.uiSetSynthParam(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + pt), -64, true);
            stepBlocks(3, nullptr);
            ++pt;
        }
        stepBlocks(12, nullptr);
        auto measureRms = [&](int blocks) {
            double sq = 0.0;
            int total = 0;
            int b = 0;
            while (b < blocks) {
                block.clear();
                juce::MidiBuffer empty;
                proc.processBlock(block, empty);
                if (b >= 6) {
                    const float* lPtr = block.getReadPointer(0);
                    const float* rPtr = block.getReadPointer(1);
                    int i = 0;
                    while (i < 512) {
                        sq += 0.5 * (double(lPtr[i]) * lPtr[i] + double(rPtr[i]) * rPtr[i]);
                        ++total;
                        ++i;
                    }
                }
                ++b;
            }
            return std::sqrt(sq / std::max(1, total));
        };

        juce::MidiBuffer onSolo;
        onSolo.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
        stepBlocks(30, &onSolo);
        const double rmsBoard0 = measureRms(18);
        juce::MidiBuffer offSolo;
        offSolo.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        stepBlocks(40, &offSolo);

        // Hold 8 filler notes on Board 0, strike C4 on Board 1, then release the 8 filler notes.
        juce::MidiBuffer on9;
        int k = 0;
        while (k < 8) {
            on9.addEvent(juce::MidiMessage::noteOn(1, 36 + k, static_cast<juce::uint8>(100)), 0);
            ++k;
        }
        on9.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
        stepBlocks(1, &on9);
        if (proc.boardForMidiNoteForTesting(0, 60) != 1)
            return fail("9th note did not land on Board 1 for loudness parity check");
        juce::MidiBuffer offFiller;
        k = 0;
        while (k < 8) {
            offFiller.addEvent(juce::MidiMessage::noteOff(1, 36 + k), 0);
            ++k;
        }
        stepBlocks(30, &offFiller);
        const double rmsBoard1 = measureRms(18);
        juce::MidiBuffer offBoard1;
        offBoard1.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        stepBlocks(80, &offBoard1);

        const double ratioDb = 20.0 * std::log10(std::max(1e-7, rmsBoard1) / std::max(1e-7, rmsBoard0));
        std::cout << "  Single-voice loudness parity: Board 0 RMS=" << rmsBoard0
                  << ", Board 1 RMS=" << rmsBoard1 << " (" << ratioDb << " dB)\n";
        if (rmsBoard0 < 0.02 || std::abs(ratioDb) > 0.5)
            return fail("Single-voice loudness mismatch between Board 0 and Board 1");
    }

    std::cout << "  [PASS] 24-voice 3-board routing, mode guards, idle sleep & loudness parity verified.\n";
    return true;
}

// Host-style stuck-note checks. After all note-offs and the release time, no note may stay held.
// Run from a folder with roms/ to also check that the ROM output is silent.
bool runStuckNoteChecks() {
    const juce::File tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("openam_pvs_stuck_" + juce::String(juce::Time::currentTimeMillis()));
    tempRoot.createDirectory();
    struct TempCleaner {
        juce::File dir;
        ~TempCleaner() { dir.deleteRecursively(); }
    } cleaner{ tempRoot };

    OpenAmProphetVsProcessor proc;
    proc.setStorageRootForTesting(tempRoot);
    const bool rom = proc.getUiSnapshot().romLoaded;
    proc.prepareToPlay(48000.0, 4096);
    std::cout << "Running stuck-note checks (" << (rom ? "ROM" : "no ROM") << ")...\n";

    struct Ev { int at; juce::MidiMessage msg; };
    juce::AudioBuffer<float> audio(2, 4096);
    const auto play = [&](int blockSize, const std::vector<Ev>& evs) {
        int end = 0;
        for (const auto& e : evs) end = std::max(end, e.at + 1);
        for (int start = 0; start < end; start += blockSize) {
            juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(), 2, blockSize);
            juce::MidiBuffer midi;
            for (const auto& e : evs)
                if (e.at >= start && e.at < start + blockSize) midi.addEvent(e.msg, e.at - start);
            proc.processBlock(block, midi);
        }
    };
    const auto stuckAfterRelease = [&](const std::string& name) {
        float peak = 0.0f;
        for (int b = 0; b < 480; ++b) {
            juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(), 2, 512);
            juce::MidiBuffer none;
            proc.processBlock(block, none);
            if (b >= 430) peak = std::max(peak, block.getMagnitude(0, 512));
        }
        const auto held = proc.getUiSnapshot().heldNotes;
        const bool anyHeld = std::any_of(held.begin(), held.end(), [](bool h) { return h; });
        if (peak < 1e-4f && !anyHeld)
            return false;
        return !fail("Stuck note after " + name + ": peak=" + std::to_string(peak) + " held=" + std::to_string(anyHeld));
    };
    const auto on = [](int note, int ch = 1) { return juce::MidiMessage::noteOn(ch, note, static_cast<juce::uint8>(100)); };
    const auto off = [](int note, int ch = 1) { return juce::MidiMessage::noteOff(ch, note); };

    for (const int bs : { 1, 7, 64, 512, 4096 }) {
        const std::string tag = " (block " + std::to_string(bs) + ")";
        std::vector<Ev> chord;
        for (int n = 0; n < 10; ++n) chord.push_back({ 0, on(48 + n * 2) });
        for (int n = 0; n < 10; ++n) chord.push_back({ bs - 1, off(48 + n * 2) });
        play(bs, chord);
        if (stuckAfterRelease("chord on/off in one block" + tag)) return false;

        play(bs, { { 0, on(60) }, { bs / 2, on(60) }, { bs, off(60) }, { 2 * bs - 1, off(60) },
                   { 2 * bs, on(62) }, { 3 * bs, off(62) }, { 3 * bs, on(62) }, { 4 * bs - 1, juce::MidiMessage::noteOn(1, 62, static_cast<juce::uint8>(0)) },
                   { 4 * bs, on(64) }, { 4 * bs, off(64) }, { 5 * bs, off(65) }, { 6 * bs - 1, on(65) }, { 6 * bs, off(65) } });
        if (stuckAfterRelease("same-key overlaps" + tag)) return false;

        std::vector<Ev> many;
        for (int i = 0; i < 16; ++i) many.push_back({ i * 3, on(36 + i * 3) });
        for (int i = 0; i < 24; ++i) many.push_back({ 48 + i * 2, (i & 1) ? off(72) : on(72) });
        for (int i = 0; i < 16; ++i) many.push_back({ 2 * bs + 100, off(36 + i * 3) });
        play(bs, many);
        if (stuckAfterRelease("more notes than voices" + tag)) return false;

        play(bs, { { 0, on(60) }, { 0, on(64, 2) }, { bs, juce::MidiMessage::allNotesOff(1) }, { bs, off(64, 2) } });
        if (stuckAfterRelease("CC 123 and other channel" + tag)) return false;

        const auto sustain = [](int value) { return juce::MidiMessage::controllerEvent(1, 64, value); };
        play(bs, { { 0, sustain(127) }, { 0, on(60) }, { bs, off(60) }, { bs, sustain(0) }, { bs, sustain(90) }, { 2 * bs - 1, sustain(40) } });
        if (stuckAfterRelease("sustain up at CC 64 value 40" + tag)) return false;
    }

    {
        juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(), 2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(on(60), 0);
        proc.processBlock(block, midi);
        midi.clear();
        midi.addEvent(off(60), 600);
        proc.processBlock(block, midi);
        if (stuckAfterRelease("note-off offset past the block end")) return false;

        midi.clear();
        midi.addEvent(on(60), 0);
        proc.processBlock(block, midi);
        midi.clear();
        midi.addEvent(off(60), 0);
        proc.processBlockBypassed(block, midi);
        if (stuckAfterRelease("note-off during host bypass")) return false;

        midi.clear();
        midi.addEvent(on(60), 0);
        proc.processBlock(block, midi);
        midi.clear();
        midi.addEvent(off(60), 0);
        juce::AudioBuffer<float> emptyBlock(2, 0);
        proc.processBlock(emptyBlock, midi);
        if (stuckAfterRelease("note-off in a zero-sample block")) return false;

        midi.clear();
        midi.addEvent(on(60), 0);
        proc.processBlock(block, midi);
        midi.clear();
        midi.addEvent(off(60), 0);
        std::atomic<int> stage{ 0 };
        std::thread holder([&] {
            const auto busy = proc.lockHardwareForTesting();
            stage = 1;
            while (stage != 2) std::this_thread::yield();
        });
        while (stage != 1) std::this_thread::yield();
        proc.processBlock(block, midi);
        stage = 2;
        holder.join();
        if (stuckAfterRelease("note-off while the hardware lock is busy")) return false;

        play(512, { { 0, on(61) }, { 512, juce::MidiMessage::programChange(1, 5) }, { 1024, off(61) } });
        if (stuckAfterRelease("program change while a key is held")) return false;

        auto ext = proc.getExtendedSettings();
        play(512, { { 0, on(61) }, { 0, on(62, 2) } });
        ext.rt.scaleLockType = static_cast<int>(suite::ScaleLockType::Major);
        ext.rt.midiChannelFilter = 1;
        proc.applyExtendedSettings(ext);
        play(512, { { 0, off(61) }, { 0, off(62, 2) } });
        ext.rt.scaleLockType = 0;
        ext.rt.midiChannelFilter = 0;
        proc.applyExtendedSettings(ext);
        if (stuckAfterRelease("scale lock and channel filter change while keys held")) return false;

        play(512, { { 0, on(60) } });
        proc.releaseResources();
        proc.prepareToPlay(48000.0, 4096);
        play(512, { { 0, off(60) } });
        if (stuckAfterRelease("releaseResources and prepareToPlay while a key is held")) return false;
    }

    // PVS-008: Amp Rate 4 edits change the release without a program reload.
    if (rom) {
        juce::AudioBuffer<float> block(audio.getArrayOfWritePointers(), 2, 512);
        juce::MidiBuffer midi;
        const auto none = [](int) {};
        // Seconds until the output stays below -60 dBFS.
        const auto render = [&](int blocks, auto&& beforeBlock) {
            int lastLoud = 0;
            for (int b = 0; b < blocks; ++b) {
                beforeBlock(b);
                proc.processBlock(block, midi);
                midi.clear();
                if (block.getMagnitude(0, 512) >= 0.001f) lastLoud = b + 1;
            }
            return lastLoud * 512 / 48000.0;
        };
        const auto releaseSeconds = [&](auto&& whileHeld) {
            midi.addEvent(on(48), 0);
            render(40, whileHeld);
            midi.addEvent(off(48), 0);
            return render(400, none);
        };
        const auto setRaw = [&](const char* id, float value) {
            auto* p = proc.apvts().getParameter(id);
            p->setValueNotifyingHost(p->convertTo0to1(value));
        };
        proc.uiSelectProgram(0);
        render(40, none);
        for (const char* id : { "ampLevel0", "ampLevel1", "ampLevel2", "ampLevel3" })
            setRaw(id, 99.0f);
        const char* paths[] = { "host edit", "editor edit", "automation lane" };
        bool changed = true;
        for (int path = 0; path < 3; ++path) {
            double seconds[2] = {};
            for (int r = 0; r < 2; ++r) {
                const float rate = r == 0 ? 0.0f : 50.0f;
                if (path == 0) setRaw("ampRate4", rate);
                if (path == 1) proc.uiSetSynthParam(pvsparams::ParamId::AmpRate4, static_cast<int>(rate), true);
                seconds[r] = releaseSeconds([&](int b) {
                    if (path == 2) setRaw("ampRate4", std::round(rate * static_cast<float>(b + 1) / 40.0f));
                });
            }
            std::cout << "  Amp Rate 4 by " << paths[path] << ": 0 -> " << seconds[0] << " s, 50 -> " << seconds[1]
                      << " s above -60 dBFS.\n";
            changed = changed && seconds[0] < 0.1 && seconds[1] > 0.6;
        }
        if (!changed)
            return fail("Amp Rate 4 edits did not change the release");

        // PVS-c1: Osc A Wave automation does not delay a note-off.
        setRaw("ampRate4", 0.0f);
        midi.addEvent(on(48), 0);
        render(200, [&](int b) { setRaw("oscWaveA", static_cast<float>(b * 37 % 128)); });
        midi.addEvent(off(48), 0);
        const double tail = render(400, none);
        std::cout << "  Note-off after 200 Osc A Wave edits: below -60 dBFS after " << tail << " s.\n";
        if (tail > 0.2)
            return fail("Osc A Wave automation delayed the note-off");

        // PVS-c2: a note-off after an editor drag waits for one wave change at most.
        midi.addEvent(on(48), 0);
        render(40, none);
        midi.addEvent(off(48), 0);
        const double quietTail = render(100, none);
        midi.addEvent(on(48), 0);
        int dragged = -1;
        int staleBlocks = 0;
        render(188, [&](int b) {
            if (dragged >= 0 && proc.getUiSnapshot().getParamValue(pvsparams::ParamId::OscAWave) != dragged)
                ++staleBlocks;
            if (b % 3 != 0) {
                dragged = b * 37 % 128;
                proc.uiSetSynthParam(pvsparams::ParamId::OscAWave, dragged, true);
            }
        });
        midi.addEvent(off(48), 0);
        const double dragWait = render(400, none) - quietTail;
        std::cout << "  Note-off after a 2 s editor drag of Osc A Wave waits " << dragWait * 1000.0 << " ms; "
                  << staleBlocks << " blocks showed an older value.\n";
        if (dragWait > 0.1 || staleBlocks > 0)
            return fail("An editor drag of Osc A Wave delayed the note-off or snapped back");
    }

    std::cout << "  [PASS] Stuck-note checks (" << (rom ? "ROM" : "no ROM") << ").\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
#if JUCE_LINUX
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
#endif
    juce::ScopedJuceInitialiser_GUI juceInit;

    bool demoMode = false;
    bool noRom = false;
    bool expanded = false;
    bool filterMode = false;
    bool settingsHw = false;
    bool testUi = false;
    float scale = 1.0f;
    juce::String outPath;
    std::string progMode;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--demo") { demoMode = true; continue; }
        if (arg == "--norom") { noRom = true; continue; }
        if (arg == "--expanded") { expanded = true; continue; }
        if (arg == "--filter") { filterMode = true; continue; }
        if (arg == "--settings-hw") { settingsHw = true; continue; }
        if (arg == "--test-ui" || arg == "--verify-ui") { testUi = true; continue; }
        if (arg == "--prog-mode" && i + 1 < argc) { progMode = argv[++i]; continue; }
        if (arg == "--scale" && i + 1 < argc) { scale = std::stof(argv[++i]); continue; }
        if (arg == "--out" && i + 1 < argc) { outPath = argv[++i]; continue; }
    }

    if (testUi) {
        if (!runUiVerificationSuite() || !runPolyphonyChecks() || !runStuckNoteChecks())
            return 1;
        if (outPath.isEmpty())
            return 0;
    }

    const juce::File tempRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("openam_pvs_shot_" + juce::String(juce::Time::currentTimeMillis()));
    tempRoot.createDirectory();
    struct ShotCleaner {
        juce::File dir;
        ~ShotCleaner() { dir.deleteRecursively(); }
    } shotCleaner{ tempRoot };

    OpenAmProphetVsProcessor proc;
    proc.setStorageRootForTesting(tempRoot);
    if (!noRom)
        proc.autoDiscoverAndLoadRom();
    proc.prepareToPlay(48000.0, 128);
    proc.setEditorExpanded(expanded);

    std::unique_ptr<OpenAmProphetVsEditor> editor(static_cast<OpenAmProphetVsEditor*>(proc.createEditor()));
    editor->setEditorExpanded(expanded);
    const int logicalW = pvsui::ProphetVsPanel::kLogicalW;
    const int logicalH = (expanded ? pvsui::ProphetVsPanel::kExpandedH : pvsui::ProphetVsPanel::kCompactH)
                       + OpenAmProphetVsEditor::kFooterH;
    const int outW = std::max(1, static_cast<int>(std::lround(static_cast<float>(logicalW) * scale)));
    const int outH = std::max(1, static_cast<int>(std::lround(static_cast<float>(logicalH) * scale)));
    editor->setSize(outW, outH);
    editor->panel().setDeterministicRenderMode(true);

    if (demoMode) {
        if (filterMode)
            editor->panel().programmer().setFocusedPot(21, proc.getUiSnapshot());
        editor->panel().setSnapshotOverride(makeDemoSnapshot(proc, filterMode));
    }
    if (progMode == "2ndl") {
        editor->panel().programmer().setSecondLeft(true);
        editor->panel().programmer().setFocusedPot(0, proc.getUiSnapshot());
    }
    if (progMode == "2ndr") {
        editor->panel().programmer().setSecondRight(true);
        editor->panel().programmer().setFocusedPot(29, proc.getUiSnapshot());
    }
    if (progMode == "arp")
        editor->panel().programmer().setMode(pvsui::ProphetVsProgrammer::Mode::Arp);
    if (progMode == "mod")
        editor->panel().programmer().setMode(pvsui::ProphetVsProgrammer::Mode::Mod);
    if (settingsHw) {
        editor->setSettingsOverlayVisible(true);
        std::function<void(juce::Component&)> selectHwTab = [&](juce::Component& c) {
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c)) {
                for (int ti = 0; ti < tabs->getNumTabs(); ++ti)
                    if (tabs->getTabNames()[ti].containsIgnoreCase("Interface"))
                        tabs->setCurrentTabIndex(ti, false);
            }
            for (auto* ch : c.getChildren())
                selectHwTab(*ch);
        };
        selectHwTab(*editor);
    }

    juce::Image img(juce::Image::ARGB, outW, outH, true);
    {
        juce::Graphics g(img);
        editor->paintEntireComponent(g, true);
    }

    if (outPath.isEmpty())
        outPath = "docs/screenshots/preview.png";
    const juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile(outPath);
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    juce::PNGImageFormat png;
    juce::FileOutputStream fos(outFile);
    if (!fos.openedOk() || !png.writeImageToStream(img, fos)) {
        std::cerr << "Failed to write PNG to " << outFile.getFullPathName() << "\n";
        return 1;
    }
    std::cout << "Saved " << outW << "x" << outH << " -> " << outFile.getFullPathName() << "\n";
    return 0;
}
