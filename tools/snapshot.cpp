// Headless HiDPI screenshot & automated regression verifier for OpenAM-ProphetVS.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "suite/MidiOutFramer.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace {

OpenAmProphetVsProcessor::UiSnapshot makeDemoSnapshot() {
    OpenAmProphetVsProcessor::UiSnapshot s;
    s.romLoaded = true;
    std::strncpy(s.romStatus, "Prophet VS OS r1.2 (Demo)", sizeof(s.romStatus) - 1);
    s.audioUnmuted = true;
    s.currentProgram = 0;
    std::strncpy(s.programName, "VECTOR 1", sizeof(s.programName) - 1);
    s.segLeft = 0;
    s.segRight = 0;
    std::strncpy(s.lcdAscii0, "00 VECTOR 1     ", sizeof(s.lcdAscii0) - 1);
    std::strncpy(s.lcdAscii1, "CUT 68  RES 26  ", sizeof(s.lcdAscii1) - 1);
    for (size_t i = 0; i < 16; ++i) {
        s.lcdLine0[i] = static_cast<uint8_t>(s.lcdAscii0[i]);
        s.lcdLine1[i] = static_cast<uint8_t>(s.lcdAscii1[i]);
    }
    s.ledChorusL = true;
    s.ledChorusR = true;
    s.joyX = 0.24f;
    s.joyY = 0.28f;
    s.dataSlider = 0.68f;
    s.modWheel = 0.28f;
    s.masterVol = 0.92f;
    s.authenticDac = true;
    s.mixEnvX = { -0.45f, 0.35f, 0.20f, -0.25f, 0.0f };
    s.mixEnvY = { 0.30f, 0.45f, -0.35f, -0.20f, 0.0f };
    for (int o = 0; o < 4; ++o) {
        for (int k = 0; k < 128; ++k) {
            const float ph = static_cast<float>(k) / 128.0f * 6.2831853f;
            s.cornerWaves[static_cast<size_t>(o)][static_cast<size_t>(k)] =
                0.6f * std::sin(ph * static_cast<float>(o + 1)) + 0.3f * std::cos(ph * static_cast<float>(o + 2));
        }
    }
    for (int n : { 48, 55, 59, 62, 64, 69 }) s.heldNotes[static_cast<size_t>(n)] = true;
    s.activeVoiceMask = 0x3F;
    s.activeVoiceCount = 6;
    s.peakL = 0.62f;
    s.peakR = 0.58f;
    for (int i = 0; i < 256; ++i) {
        const float t = static_cast<float>(i) / 255.0f;
        s.scope[static_cast<size_t>(i)] = 0.5f * std::sin(t * 25.1327f) + 0.25f * std::sin(t * 50.2655f);
    }
    return s;
}

int runAutomatedChecks() {
    int fails = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) {
            std::printf("FAIL: %s\n", msg);
            ++fails;
        }
    };

    // 1. State round-trip + APVTS sync + authenticDac non-clobber + live edit buffer persistence
    {
        OpenAmProphetVsProcessor p1;
        p1.prepareToPlay(48000.0, 256);
        p1.uiSetJoystick(0.42f, -0.31f);
        p1.uiSetModWheel(0.73f);
        p1.uiSetDataSlider(0.84f);
        p1.uiSetMasterVolume(0.65f);
        p1.uiSetStereoBalance(-0.25f);
        p1.uiSetAuthenticDac(false);
        p1.uiSetMixEnvPoint(2, 0.55f, -0.35f);
        p1.uiSetOscWave(1, 91);

        auto ext = p1.getExtendedSettings();
        ext.rt.ignoreProgramChange = true;
        ext.rt.midiChannelFilter = 4;
        ext.rt.turboMidi = false;
        p1.applyExtendedSettings(ext);

        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        p1.processBlock(buf, midi);

        juce::MemoryBlock state;
        p1.getStateInformation(state);
        check(state.getSize() > 100, "State serialization non-empty");

        OpenAmProphetVsProcessor p2;
        p2.prepareToPlay(48000.0, 256);
        p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

        // Run first processBlock and verify syncApvtsToBoardLocked does NOT clobber authenticDac=false!
        buf.clear();
        midi.clear();
        p2.processBlock(buf, midi);

        const auto snap = p2.getUiSnapshot();
        check(snap.authenticDac == false, "authenticDac=false preserved after processBlock");
        check(std::abs(snap.joyX - 0.42f) < 0.01f, "joyX restored");
        check(std::abs(snap.joyY - (-0.31f)) < 0.01f, "joyY restored");
        check(std::abs(snap.modWheel - 0.73f) < 0.01f, "modWheel restored");
        check(std::abs(snap.dataSlider - 0.84f) < 0.01f, "dataSlider restored");
        check(std::abs(snap.masterVol - 0.65f) < 0.01f, "masterVol restored");
        check(std::abs(snap.stereoBal - (-0.25f)) < 0.01f, "stereoBal restored");
        check(snap.oscWave[1] == 91, "Live edit-buffer oscWave[1] preserved");
        check(std::abs(snap.mixEnvX[2] - 0.55f) < 0.05f, "Live edit-buffer mixEnvX[2] preserved");
        check(p2.getExtendedSettings().rt.ignoreProgramChange == true, "ExtendedSettings ignorePC restored");
        check(p2.getExtendedSettings().rt.midiChannelFilter == 4, "ExtendedSettings midiChannelFilter restored");
        check(p2.apvts().getRawParameterValue("authenticDac")->load() < 0.5f, "APVTS authenticDac synced");
    }

    // 2. Legacy v1 state blob backward compatibility (without APVTS child)
    {
        juce::ValueTree v1("OpenAMProphetVSState");
        v1.setProperty("version", 1, nullptr);
        v1.setProperty("joyX", 0.5, nullptr);
        v1.setProperty("joyY", -0.25, nullptr);
        v1.setProperty("masterVol", 0.75, nullptr);
        v1.setProperty("stereoBal", 0.2, nullptr);
        v1.setProperty("authenticDac", false, nullptr);
        juce::MemoryBlock v1Blob;
        if (auto xml = v1.createXml())
            juce::AudioProcessor::copyXmlToBinary(*xml, v1Blob);

        OpenAmProphetVsProcessor p;
        p.prepareToPlay(48000.0, 256);
        p.setStateInformation(v1Blob.getData(), static_cast<int>(v1Blob.getSize()));
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        p.processBlock(buf, midi);
        const auto s = p.getUiSnapshot();
        check(s.authenticDac == false, "v1 blob authenticDac=false not clobbered by APVTS");
        check(std::abs(s.joyX - 0.5f) < 0.01f, "v1 blob joyX restored");
        check(p.apvts().getRawParameterValue("authenticDac")->load() < 0.5f, "v1 blob updates APVTS authenticDac");
    }

    // 3. MidiOutFramer streaming SysEx + realtime interleaving
    {
        suite::MidiOutFramer<> framer;
        juce::MidiBuffer out;
        const uint8_t stream[] = { 0xF0, 0x01, 0x0A, 0xF8, 0x02, 0x00, 0xF7, 0x90, 0x3C, 0x64 };
        for (uint8_t b : stream) framer.pushByteToMidiBuffer(b, 0, out);
        int sysexCount = 0, clockCount = 0, noteCount = 0;
        for (const auto m : out) {
            const auto msg = m.getMessage();
            if (msg.isSysEx()) ++sysexCount;
            else if (msg.isMidiClock()) ++clockCount;
            else if (msg.isNoteOn()) ++noteCount;
        }
        check(sysexCount == 1 && clockCount == 1 && noteCount == 1, "MidiOutFramer emits SysEx + interleaved clock + NoteOn");
    }

    // 4. PatchBankManager + UI Editor instantiation + overlays + QWERTY default OFF
    {
        OpenAmProphetVsProcessor proc;
        proc.rebuildPatchManagerBanks();
        check(proc.patchManager().banks().size() >= 2, "NVRAM + Virtual Cartridge banks populated");
        std::unique_ptr<OpenAmProphetVsEditor> ed(static_cast<OpenAmProphetVsEditor*>(proc.createEditor()));
        check(ed != nullptr, "Editor instantiated");
        check(!ed->getWantsKeyboardFocus(), "QWERTY capture OFF by default in plugin");
        ed->setBrowserOverlayVisible(true);
        ed->setSettingsOverlayVisible(true);
        ed->toggleVectorEditorOverlay();
        ed->toggleVectorEditorOverlay();
    }

    std::printf("OpenAmPvsShot --verify-ui: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 1 && std::strcmp(argv[1], "--verify-ui") == 0)
        return runAutomatedChecks();

    juce::String outPath = (argc > 1) ? juce::String(argv[1]) : "docs/screenshots/preview.png";
    float scale = (argc > 2) ? juce::String(argv[2]).getFloatValue() : 1.0f;
    if (scale < 1.0f || scale > 3.0f) scale = 1.0f;

    OpenAmProphetVsProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<OpenAmProphetVsEditor> ed(static_cast<OpenAmProphetVsEditor*>(proc.createEditor()));
    if (!proc.getUiSnapshot().romLoaded) {
        ed->panel().setInjectedSnapshot(makeDemoSnapshot());
    } else {
        juce::AudioBuffer<float> buf(2, 512);
        proc.uiSelectProgram(0);
        juce::MidiBuffer chord;
        for (int n : { 48, 55, 59, 62, 64, 69 })
            chord.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(108)), 0);
        for (int b = 0; b < 55; ++b) {
            buf.clear();
            juce::MidiBuffer m;
            if (b == 10) m = chord;
            proc.processBlock(buf, m);
        }
        ed->panel().refreshSnapshot();
    }

    juce::Image img(juce::Image::ARGB,
                    static_cast<int>(ed->getWidth() * scale),
                    static_cast<int>(ed->getHeight() * scale),
                    true);
    {
        juce::Graphics g(img);
        g.addTransform(juce::AffineTransform::scale(scale));
        ed->paintEntireComponent(g, false);
    }

    juce::File outFile = juce::File::isAbsolutePath(outPath)
        ? juce::File(outPath)
        : juce::File::getCurrentWorkingDirectory().getChildFile(outPath);
    outFile.getParentDirectory().createDirectory();
    juce::FileOutputStream fos(outFile);
    if (!fos.openedOk()) return 2;
    fos.setPosition(0);
    fos.truncate();
    juce::PNGImageFormat png;
    return png.writeImageToStream(img, fos) ? 0 : 3;
}
