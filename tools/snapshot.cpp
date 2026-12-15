// Headless HiDPI screenshot & verification tool for OpenAM-ProphetVS.
// Boots the real Prophet VS v1.2 68000 ROM, plays a lush 6-voice vector chord so the
// true 5x7 dot-matrix HD44780 LCD, ruby 7-segment display, switch LEDs, 4-oscillator
// 12-bit waveforms, live vector diamond cloud, CEM3379 voice meters, stereo oscilloscope,
// and 61-key keybed are all authentically driven by the live emulated silicon!
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include <cstdio>
#include <memory>

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::String outPath = (argc > 1) ? juce::String(argv[1]) : "docs/screenshots/preview.png";
    float scale = (argc > 2) ? juce::String(argv[2]).getFloatValue() : 2.0f;
    if (scale < 1.0f || scale > 3.0f) scale = 2.0f;

    OpenAmProphetVsProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    auto snap0 = proc.getUiSnapshot();
    if (!snap0.romLoaded) {
        std::printf("ERROR: Prophet VS ROM not found for screenshot!\n");
        return 1;
    }

    juce::AudioBuffer<float> buf(2, 512);
    auto pump = [&](int blocks, juce::MidiBuffer* midi = nullptr) {
        for (int b = 0; b < blocks; ++b) {
            buf.clear();
            juce::MidiBuffer m;
            if (b == 0 && midi) m = *midi;
            proc.processBlock(buf, m);
        }
    };

    // Select Program 00 (VECTOR 1 — rich 4-osc vector pad with Chorus L+R ON)
    proc.uiSelectProgram(0);
    pump(20);
    proc.uiSetJoystick(0.24f, 0.28f);
    proc.uiSetDataSlider(0.68f);
    proc.uiSetModWheel(0.28f);

    // Play a lush C-major-9 vector chord (C3, G3, B3, D4, E4, A4) across 6 voices!
    juce::MidiBuffer chord;
    for (int n : { 48, 55, 59, 62, 64, 69 }) {
        chord.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(108)), 0);
    }
    pump(55, &chord);

    auto renderTo = [&](const juce::String& path) -> bool {
        auto snap = proc.getUiSnapshot();
        float peak = buf.getMagnitude(0, 512);
        std::printf("Snapshot [%s]: LCD='%s' / '%s' 7seg=%d%d voices=0x%02X peak=%.4f\n",
                    path.toRawUTF8(), snap.lcdAscii0.c_str(), snap.lcdAscii1.c_str(),
                    snap.segLeft, snap.segRight, snap.activeVoiceMask, peak);

        std::unique_ptr<OpenAmProphetVsEditor> ed(static_cast<OpenAmProphetVsEditor*>(proc.createEditor()));
        ed->setSize(pvsui::ProphetVsPanel::kLogicalW, pvsui::ProphetVsPanel::kLogicalH);
        ed->panel().refreshSnapshot();

        juce::Image img(juce::Image::ARGB,
                        static_cast<int>(ed->getWidth() * scale),
                        static_cast<int>(ed->getHeight() * scale),
                        true);
        {
            juce::Graphics g(img);
            g.addTransform(juce::AffineTransform::scale(scale));
            ed->paintEntireComponent(g, false);
        }

        juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile(path);
        outFile.getParentDirectory().createDirectory();
        juce::FileOutputStream fos(outFile);
        if (!fos.openedOk()) {
            std::printf("ERROR: failed to open %s\n", outFile.getFullPathName().toRawUTF8());
            return false;
        }
        fos.setPosition(0);
        fos.truncate();
        juce::PNGImageFormat png;
        bool ok = png.writeImageToStream(img, fos);
        std::printf("Saved screenshot (%dx%d): %s [%s]\n",
                    img.getWidth(), img.getHeight(), outFile.getFullPathName().toRawUTF8(),
                    ok ? "OK" : "FAIL");
        return ok;
    };

    bool ok1 = renderTo(outPath);

    // Also render live parameter-edit screenshot (tapping real FilterCutoff hardware button!)
    proc.uiTapButton(pvs::ButtonId::FilterCutoff, 35);
    pump(24);
    bool ok2 = renderTo("docs/screenshots/filter_edit.png");

    return (ok1 && ok2) ? 0 : 3;
}
