#include "ProphetVsEditorDeck.h"
#include <algorithm>
#include <cmath>

namespace pvsui {

namespace {

constexpr const char* kModSourceNames[7] = {
    "LFO 1", "LFO 2", "PRESSURE", "VELOCITY", "KEYBOARD", "FIL ENV", "MOD WHL"
};

constexpr const char* kModDestCols[15] = {
    "FRQ A", "FRQ B", "FRQ C", "FRQ D", "FILT",
    "MIX X", "MIX Y", "L1 RT", "L1 AM", "L2 RT",
    "L2 AM", "AMP",   "PAN",   "CH RT", "CH DP"
};

struct ModBitPlacement {
    pvsparams::ParamId id;
    int row;
    int col;
    const char* label;
};

constexpr ModBitPlacement kModPlacements[49] = {
    // Row 0: LFO 1 (10)
    { pvsparams::ParamId::ModLfo1FreqA,    0,  0, "FRQ A" },
    { pvsparams::ParamId::ModLfo1FreqB,    0,  1, "FRQ B" },
    { pvsparams::ParamId::ModLfo1FreqC,    0,  2, "FRQ C" },
    { pvsparams::ParamId::ModLfo1FreqD,    0,  3, "FRQ D" },
    { pvsparams::ParamId::ModLfo1Filter,   0,  4, "FILT"  },
    { pvsparams::ParamId::ModLfo1MixX,     0,  5, "MIX X" },
    { pvsparams::ParamId::ModLfo1MixY,     0,  6, "MIX Y" },
    { pvsparams::ParamId::ModLfo1Lfo2Rate, 0,  9, "L2 RT" },
    { pvsparams::ParamId::ModLfo1Lfo2Amt,  0, 10, "L2 AM" },
    { pvsparams::ParamId::ModLfo1Pan,      0, 12, "PAN"   },
    // Row 1: LFO 2 (10)
    { pvsparams::ParamId::ModLfo2FreqA,    1,  0, "FRQ A" },
    { pvsparams::ParamId::ModLfo2FreqB,    1,  1, "FRQ B" },
    { pvsparams::ParamId::ModLfo2FreqC,    1,  2, "FRQ C" },
    { pvsparams::ParamId::ModLfo2FreqD,    1,  3, "FRQ D" },
    { pvsparams::ParamId::ModLfo2Filter,   1,  4, "FILT"  },
    { pvsparams::ParamId::ModLfo2MixX,     1,  5, "MIX X" },
    { pvsparams::ParamId::ModLfo2MixY,     1,  6, "MIX Y" },
    { pvsparams::ParamId::ModLfo2Lfo1Rate, 1,  7, "L1 RT" },
    { pvsparams::ParamId::ModLfo2Lfo1Amt,  1,  8, "L1 AM" },
    { pvsparams::ParamId::ModLfo2Pan,      1, 12, "PAN"   },
    // Row 2: Pressure (15)
    { pvsparams::ParamId::ModPresFreqA,       2,  0, "FRQ A" },
    { pvsparams::ParamId::ModPresFreqB,       2,  1, "FRQ B" },
    { pvsparams::ParamId::ModPresFreqC,       2,  2, "FRQ C" },
    { pvsparams::ParamId::ModPresFreqD,       2,  3, "FRQ D" },
    { pvsparams::ParamId::ModPresFilter,      2,  4, "FILT"  },
    { pvsparams::ParamId::ModPresMixX,        2,  5, "MIX X" },
    { pvsparams::ParamId::ModPresMixY,        2,  6, "MIX Y" },
    { pvsparams::ParamId::ModPresLfo1Rate,    2,  7, "L1 RT" },
    { pvsparams::ParamId::ModPresLfo1Amt,     2,  8, "L1 AM" },
    { pvsparams::ParamId::ModPresLfo2Rate,    2,  9, "L2 RT" },
    { pvsparams::ParamId::ModPresLfo2Amt,     2, 10, "L2 AM" },
    { pvsparams::ParamId::ModPresAmp,         2, 11, "AMP"   },
    { pvsparams::ParamId::ModPresPan,         2, 12, "PAN"   },
    { pvsparams::ParamId::ModPresChorusRate,  2, 13, "CH RT" },
    { pvsparams::ParamId::ModPresChorusDepth, 2, 14, "CH DP" },
    // Row 3: Velocity (5)
    { pvsparams::ParamId::ModVelFilter, 3,  4, "FILT"  },
    { pvsparams::ParamId::ModVelMixX,   3,  5, "MIX X" },
    { pvsparams::ParamId::ModVelMixY,   3,  6, "MIX Y" },
    { pvsparams::ParamId::ModVelAmp,    3, 11, "AMP"   },
    { pvsparams::ParamId::ModVelPan,    3, 12, "PAN"   },
    // Row 4: Keyboard (4)
    { pvsparams::ParamId::ModKbdFilter, 4,  4, "FILT"  },
    { pvsparams::ParamId::ModKbdMixX,   4,  5, "MIX X" },
    { pvsparams::ParamId::ModKbdMixY,   4,  6, "MIX Y" },
    { pvsparams::ParamId::ModKbdPan,    4, 12, "PAN"   },
    // Row 5: Filter Env (2)
    { pvsparams::ParamId::ModFEnvFreq,  5,  0, "FREQ"  },
    { pvsparams::ParamId::ModFEnvPan,   5, 12, "PAN"   },
    // Row 6: Mod Wheel (3)
    { pvsparams::ParamId::ModWhlLfo1Amt,     6,  8, "L1 AM" },
    { pvsparams::ParamId::ModWhlLfo2Amt,     6, 10, "L2 AM" },
    { pvsparams::ParamId::ModWhlChorusDepth, 6, 14, "CH DP" },
};

} // namespace

ProphetVsEditorDeck::ProphetVsEditorDeck() {
    buildLayout();
}

void ProphetVsEditorDeck::addSlot(pvsparams::ParamId id, juce::Rectangle<float> r,
                                  bool compact, bool modCell, const char* cellText) {
    slots_.push_back({ id, r, compact, modCell, cellText });
}

void ProphetVsEditorDeck::buildLayout() {
    cards_.clear();
    slots_.clear();
    slots_.reserve(pvsparams::kParamCount);

    constexpr float kHdrH = 16.0f;

    // Row 1 (h = 126): OSCILLATORS A-D + MIX ENVELOPE & VECTOR STAGE
    {
        const juce::Rectangle<float> oscCard(12.0f, kDeckTopY + 28.0f, 616.0f, 126.0f);
        cards_.push_back({ "OSCILLATORS A - D  (I-625 12-BIT WAVETABLES)", oscCard });
        const float bodyY = oscCard.getY() + kHdrH + 3.0f;
        const float colW = 150.0f;
        const float gapX = 3.0f;
        const float startX = oscCard.getX() + 4.0f;

        static constexpr pvsparams::ParamId kWaveIds[4] = {
            pvsparams::ParamId::OscAWave, pvsparams::ParamId::OscBWave,
            pvsparams::ParamId::OscCWave, pvsparams::ParamId::OscDWave
        };
        static constexpr pvsparams::ParamId kCoarseIds[4] = {
            pvsparams::ParamId::OscACoarse, pvsparams::ParamId::OscBCoarse,
            pvsparams::ParamId::OscCCoarse, pvsparams::ParamId::OscDCoarse
        };
        static constexpr pvsparams::ParamId kFineIds[4] = {
            pvsparams::ParamId::OscAFine, pvsparams::ParamId::OscBFine,
            pvsparams::ParamId::OscCFine, pvsparams::ParamId::OscDFine
        };

        for (int o = 0; o < 4; ++o) {
            const float cx = startX + static_cast<float>(o) * (colW + gapX);
            oscWaveRects_[static_cast<size_t>(o)] = juce::Rectangle<float>(cx + 2.0f, bodyY, colW - 4.0f, 34.0f);
            const float ky = bodyY + 37.0f;
            const float kw = 48.0f;
            const float kh = 65.0f;
            addSlot(kWaveIds[o],   juce::Rectangle<float>(cx + 1.0f,          ky, kw, kh), false);
            addSlot(kCoarseIds[o], juce::Rectangle<float>(cx + 1.0f + 50.0f,  ky, kw, kh), false);
            addSlot(kFineIds[o],   juce::Rectangle<float>(cx + 1.0f + 100.0f, ky, kw, kh), false);
        }
    }

    {
        const juce::Rectangle<float> mixCard(634.0f, kDeckTopY + 28.0f, 794.0f, 126.0f);
        cards_.push_back({ "MIX ENVELOPE & VECTOR STAGE  (5-STAGE 2D TRAJECTORY)", mixCard });
        const float bodyY = mixCard.getY() + kHdrH + 3.0f;
        mixDiamondRect_ = juce::Rectangle<float>(mixCard.getX() + 6.0f, bodyY, 104.0f, 103.0f);

        const float rx = mixDiamondRect_.getRight() + 8.0f;
        const float rw = mixCard.getRight() - rx - 6.0f; // 670 px
        const float topH = 49.0f;
        const float botY = bodyY + 53.0f;
        const float botH = 50.0f;

        // Upper row: R1..R4A (5 knobs) + LOOP + REP (2 menus) = 7 controls
        static constexpr pvsparams::ParamId kMixRates[5] = {
            pvsparams::ParamId::MixRate1, pvsparams::ParamId::MixRate2,
            pvsparams::ParamId::MixRate3, pvsparams::ParamId::MixRate4,
            pvsparams::ParamId::MixRate4A
        };
        const float rateW = 90.0f;
        for (int i = 0; i < 5; ++i)
            addSlot(kMixRates[i], juce::Rectangle<float>(rx + static_cast<float>(i) * (rateW + 4.0f), bodyY, rateW, topH), true);
        addSlot(pvsparams::ParamId::MixLoop,   juce::Rectangle<float>(rx + 5.0f * (rateW + 4.0f), bodyY, 102.0f, topH), true);
        addSlot(pvsparams::ParamId::MixRepeat, juce::Rectangle<float>(rx + 5.0f * (rateW + 4.0f) + 106.0f, bodyY, 92.0f, topH), true);

        // Lower row: X0, Y0, X1, Y1, X2, Y2, X3, Y3, X4, Y4 (10 controls in 670 px)
        static constexpr pvsparams::ParamId kMixXY[10] = {
            pvsparams::ParamId::MixX0, pvsparams::ParamId::MixY0,
            pvsparams::ParamId::MixX1, pvsparams::ParamId::MixY1,
            pvsparams::ParamId::MixX2, pvsparams::ParamId::MixY2,
            pvsparams::ParamId::MixX3, pvsparams::ParamId::MixY3,
            pvsparams::ParamId::MixX4, pvsparams::ParamId::MixY4
        };
        const float xyW = (rw - 9.0f * 3.0f) / 10.0f; // 64.3 px
        for (int i = 0; i < 10; ++i)
            addSlot(kMixXY[i], juce::Rectangle<float>(rx + static_cast<float>(i) * (xyW + 3.0f), botY, xyW, botH), true);
    }

    // Row 2 (h = 118): CEM3379 FILTER & FILTER ENV + AMP ENVELOPE
    {
        const juce::Rectangle<float> filCard(12.0f, kDeckTopY + 160.0f, 816.0f, 118.0f);
        cards_.push_back({ "CEM3379 24DB LOW-PASS FILTER & FILTER ENVELOPE", filCard });
        const float bodyY = filCard.getY() + kHdrH + 3.0f;
        const float bodyH = 95.0f;

        // 3 hero filter knobs on left
        addSlot(pvsparams::ParamId::FilterCutoff, juce::Rectangle<float>(filCard.getX() + 6.0f,   bodyY + 2.0f, 60.0f, bodyH - 4.0f), false);
        addSlot(pvsparams::ParamId::FilterRes,    juce::Rectangle<float>(filCard.getX() + 70.0f,  bodyY + 2.0f, 60.0f, bodyH - 4.0f), false);
        addSlot(pvsparams::ParamId::FilterEnvAmt, juce::Rectangle<float>(filCard.getX() + 134.0f, bodyY + 2.0f, 60.0f, bodyH - 4.0f), false);

        filEnvPlotRect_ = juce::Rectangle<float>(filCard.getX() + 202.0f, bodyY + 2.0f, 134.0f, bodyH - 4.0f);

        const float rx = filEnvPlotRect_.getRight() + 8.0f;
        const float rowH = 46.0f;
        const float botY = bodyY + 49.0f;
        static constexpr pvsparams::ParamId kFilRates[5] = {
            pvsparams::ParamId::FilRate1, pvsparams::ParamId::FilRate2,
            pvsparams::ParamId::FilRate3, pvsparams::ParamId::FilRate4,
            pvsparams::ParamId::FilRate4A
        };
        static constexpr pvsparams::ParamId kFilLevels[5] = {
            pvsparams::ParamId::FilLevel0, pvsparams::ParamId::FilLevel1,
            pvsparams::ParamId::FilLevel2, pvsparams::ParamId::FilLevel3,
            pvsparams::ParamId::FilLevel4
        };
        const float kw = 72.0f;
        for (int i = 0; i < 5; ++i) {
            addSlot(kFilRates[i],  juce::Rectangle<float>(rx + static_cast<float>(i) * (kw + 3.0f), bodyY, kw, rowH), true);
            addSlot(kFilLevels[i], juce::Rectangle<float>(rx + static_cast<float>(i) * (kw + 3.0f), botY,  kw, rowH), true);
        }
        const float mx = rx + 5.0f * (kw + 3.0f);
        addSlot(pvsparams::ParamId::FilLoop,   juce::Rectangle<float>(mx, bodyY, 92.0f, rowH), true);
        addSlot(pvsparams::ParamId::FilRepeat, juce::Rectangle<float>(mx, botY,  92.0f, rowH), true);
    }

    {
        const juce::Rectangle<float> ampCard(834.0f, kDeckTopY + 160.0f, 594.0f, 118.0f);
        cards_.push_back({ "AMP ENVELOPE  (5-STAGE VCA CONTOUR)", ampCard });
        const float bodyY = ampCard.getY() + kHdrH + 3.0f;
        const float bodyH = 95.0f;

        ampEnvPlotRect_ = juce::Rectangle<float>(ampCard.getX() + 6.0f, bodyY + 2.0f, 132.0f, bodyH - 4.0f);
        const float rx = ampEnvPlotRect_.getRight() + 8.0f;
        const float rowH = 46.0f;
        const float botY = bodyY + 49.0f;
        static constexpr pvsparams::ParamId kAmpRates[5] = {
            pvsparams::ParamId::AmpRate1, pvsparams::ParamId::AmpRate2,
            pvsparams::ParamId::AmpRate3, pvsparams::ParamId::AmpRate4,
            pvsparams::ParamId::AmpRate4A
        };
        static constexpr pvsparams::ParamId kAmpLevels[4] = {
            pvsparams::ParamId::AmpLevel0, pvsparams::ParamId::AmpLevel1,
            pvsparams::ParamId::AmpLevel2, pvsparams::ParamId::AmpLevel3
        };
        const float kw = 68.0f;
        for (int i = 0; i < 5; ++i)
            addSlot(kAmpRates[i], juce::Rectangle<float>(rx + static_cast<float>(i) * (kw + 3.0f), bodyY, kw, rowH), true);
        for (int i = 0; i < 4; ++i)
            addSlot(kAmpLevels[i], juce::Rectangle<float>(rx + static_cast<float>(i) * (kw + 3.0f), botY, kw, rowH), true);
        const float mx = rx + 5.0f * (kw + 3.0f);
        addSlot(pvsparams::ParamId::AmpLoop,   juce::Rectangle<float>(mx, bodyY, 86.0f, rowH), true);
        addSlot(pvsparams::ParamId::AmpRepeat, juce::Rectangle<float>(mx, botY,  86.0f, rowH), true);
    }

    // Row 3 (h = 114): LFO 1 & 2 + VOICE CONTROL / CHORUS + ARPEGGIATOR
    {
        const juce::Rectangle<float> lfoCard(12.0f, kDeckTopY + 284.0f, 246.0f, 114.0f);
        cards_.push_back({ "LFO 1 & 2", lfoCard });
        const float bodyY = lfoCard.getY() + kHdrH + 3.0f;
        const float rowH = 44.0f;
        const float botY = bodyY + 47.0f;
        const float x0 = lfoCard.getX() + 6.0f;

        addSlot(pvsparams::ParamId::Lfo1Shape,  juce::Rectangle<float>(x0,          bodyY, 82.0f, rowH), true);
        addSlot(pvsparams::ParamId::Lfo1Rate,   juce::Rectangle<float>(x0 + 86.0f,  bodyY, 72.0f, rowH), true);
        addSlot(pvsparams::ParamId::ModAmtLfo1, juce::Rectangle<float>(x0 + 162.0f, bodyY, 72.0f, rowH), true);

        addSlot(pvsparams::ParamId::Lfo2Shape,  juce::Rectangle<float>(x0,          botY,  82.0f, rowH), true);
        addSlot(pvsparams::ParamId::Lfo2Rate,   juce::Rectangle<float>(x0 + 86.0f,  botY,  72.0f, rowH), true);
        addSlot(pvsparams::ParamId::ModAmtLfo2, juce::Rectangle<float>(x0 + 162.0f, botY,  72.0f, rowH), true);
    }

    {
        const juce::Rectangle<float> vcCard(264.0f, kDeckTopY + 284.0f, 764.0f, 114.0f);
        cards_.push_back({ "VOICE CONTROL, KEYBOARD MODE, BBD CHORUS & 8-VOICE PAN", vcCard });
        const float bodyY = vcCard.getY() + kHdrH + 3.0f;
        const float rowH = 44.0f;
        const float botY = bodyY + 47.0f;
        const float x0 = vcCard.getX() + 6.0f;
        const float usableW = vcCard.getWidth() - 12.0f; // 752 px

        static constexpr pvsparams::ParamId kTopVc[11] = {
            pvsparams::ParamId::KbMode,
            pvsparams::ParamId::SplitPoint,
            pvsparams::ParamId::LinkProgram,
            pvsparams::ParamId::DoubleDetune,
            pvsparams::ParamId::DoubleDelay,
            pvsparams::ParamId::UnisonDetune,
            pvsparams::ParamId::Glide,
            pvsparams::ParamId::ChorusMode,
            pvsparams::ParamId::ChorusRate,
            pvsparams::ParamId::ChorusDepth,
            pvsparams::ParamId::ProgramVol
        };
        const float topW = (usableW - 10.0f * 2.0f) / 11.0f; // 66.5 px
        for (int i = 0; i < 11; ++i)
            addSlot(kTopVc[i], juce::Rectangle<float>(x0 + static_cast<float>(i) * (topW + 2.0f), bodyY, topW, rowH), true);

        static constexpr pvsparams::ParamId kPans[8] = {
            pvsparams::ParamId::VoicePan1, pvsparams::ParamId::VoicePan2,
            pvsparams::ParamId::VoicePan3, pvsparams::ParamId::VoicePan4,
            pvsparams::ParamId::VoicePan5, pvsparams::ParamId::VoicePan6,
            pvsparams::ParamId::VoicePan7, pvsparams::ParamId::VoicePan8
        };
        const float panW = (usableW - 7.0f * 4.0f) / 8.0f; // 90.5 px
        for (int i = 0; i < 8; ++i)
            addSlot(kPans[i], juce::Rectangle<float>(x0 + static_cast<float>(i) * (panW + 4.0f), botY, panW, rowH), true);
    }

    {
        const juce::Rectangle<float> arpCard(1034.0f, kDeckTopY + 284.0f, 394.0f, 114.0f);
        cards_.push_back({ "ARPEGGIATOR", arpCard });
        const float bodyY = arpCard.getY() + kHdrH + 3.0f;
        const float rowH = 44.0f;
        const float botY = bodyY + 47.0f;
        const float x0 = arpCard.getX() + 6.0f;
        const float cw = (arpCard.getWidth() - 12.0f - 4.0f * 4.0f) / 5.0f; // 73.2 px

        static constexpr pvsparams::ParamId kArpTop[5] = {
            pvsparams::ParamId::ArpRate, pvsparams::ParamId::ArpMode,
            pvsparams::ParamId::ArpScan, pvsparams::ParamId::ArpOctaves,
            pvsparams::ParamId::ArpRepeats
        };
        static constexpr pvsparams::ParamId kArpBot[5] = {
            pvsparams::ParamId::ArpSplit, pvsparams::ParamId::ArpVoicing,
            pvsparams::ParamId::ArpVelocity, pvsparams::ParamId::ArpLayer,
            pvsparams::ParamId::ArpRest
        };
        for (int i = 0; i < 5; ++i) {
            addSlot(kArpTop[i], juce::Rectangle<float>(x0 + static_cast<float>(i) * (cw + 4.0f), bodyY, cw, rowH), true);
            addSlot(kArpBot[i], juce::Rectangle<float>(x0 + static_cast<float>(i) * (cw + 4.0f), botY,  cw, rowH), true);
        }
    }

    // Row 4 (h = 146): INTERACTIVE 7x15 MODULATION MATRIX & BIPOLAR AMOUNTS
    {
        const juce::Rectangle<float> modCard(12.0f, kDeckTopY + 404.0f, 1416.0f, 146.0f);
        cards_.push_back({ "INTERACTIVE MODULATION MATRIX  (ALL 7 SOURCES x OS r1.2 ROUTING BITS & BIPOLAR AMOUNTS)", modCard });
        const float bodyY = modCard.getY() + kHdrH + 3.0f;

        // Left 2x2 bipolar amount knobs (Pressure, Velocity, Keyboard, Filter Env)
        const float ax = modCard.getX() + 6.0f;
        const float aw = 88.0f;
        const float ah = 60.0f;
        addSlot(pvsparams::ParamId::ModAmtPressure, juce::Rectangle<float>(ax,           bodyY,          aw, ah), false);
        addSlot(pvsparams::ParamId::ModAmtVelocity, juce::Rectangle<float>(ax + aw + 4.f, bodyY,          aw, ah), false);
        addSlot(pvsparams::ParamId::ModAmtKeyboard, juce::Rectangle<float>(ax,           bodyY + ah + 3.f, aw, ah), false);
        addSlot(pvsparams::ParamId::ModAmtFilEnv,   juce::Rectangle<float>(ax + aw + 4.f, bodyY + ah + 3.f, aw, ah), false);

        // Right 7-row x 15-col interactive routing matrix
        const float mx = ax + 2.0f * aw + 14.0f; // 208 px
        const float mw = modCard.getRight() - mx - 6.0f; // 1214 px
        modMatrixGridRect_ = juce::Rectangle<float>(mx, bodyY, mw, 123.0f);

        const float srcColW = 72.0f;
        const float colAreaX = mx + srcColW + 4.0f;
        const float colPitch = (mw - srcColW - 6.0f) / 15.0f; // ~75.7 px
        const float cellW = colPitch - 3.0f;
        const float gridTopY = bodyY + 15.0f;
        const float rowPitch = 15.4f;
        const float cellH = 13.8f;

        for (const auto& p : kModPlacements) {
            const float cx = colAreaX + static_cast<float>(p.col) * colPitch;
            const float cy = gridTopY + static_cast<float>(p.row) * rowPitch;
            addSlot(p.id, juce::Rectangle<float>(cx, cy, cellW, cellH), true, true, p.label);
        }
    }
}

int ProphetVsEditorDeck::hitTestParam(juce::Point<float> lp) const noexcept {
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].bounds.contains(lp))
            return static_cast<int>(i);
    }
    return -1;
}

juce::Point<float> ProphetVsEditorDeck::mixPointToScreen(float nx, float ny) const noexcept {
    const auto c = mixDiamondRect_.getCentre();
    const float r = std::min(mixDiamondRect_.getWidth(), mixDiamondRect_.getHeight()) * 0.37f;
    return { c.x + std::clamp(nx, -1.0f, 1.0f) * r,
             c.y - std::clamp(ny, -1.0f, 1.0f) * r };
}

juce::Point<float> ProphetVsEditorDeck::screenToMixPoint(juce::Point<float> lp) const noexcept {
    const auto c = mixDiamondRect_.getCentre();
    const float r = std::max(8.0f, std::min(mixDiamondRect_.getWidth(), mixDiamondRect_.getHeight()) * 0.37f);
    float nx = (lp.x - c.x) / r;
    float ny = (c.y - lp.y) / r;
    const float l1 = std::abs(nx) + std::abs(ny);
    if (l1 > 1.0f) {
        nx /= l1;
        ny /= l1;
    }
    return { std::clamp(nx, -1.0f, 1.0f), std::clamp(ny, -1.0f, 1.0f) };
}

int ProphetVsEditorDeck::hitTestMixPoint(juce::Point<float> lp, const OpenAmProphetVsProcessor::UiSnapshot& snap) const noexcept {
    if (!mixDiamondRect_.contains(lp))
        return -1;
    int best = -1;
    float bestDist = 13.0f;
    for (int pt = 0; pt < 5; ++pt) {
        const auto pos = mixPointToScreen(snap.mixEnvX[static_cast<size_t>(pt)],
                                          snap.mixEnvY[static_cast<size_t>(pt)]);
        const float d = pos.getDistanceFrom(lp);
        if (d < bestDist) {
            bestDist = d;
            best = pt;
        }
    }
    return best;
}

juce::Rectangle<float> ProphetVsEditorDeck::getControlRect(pvsparams::ParamId id) const noexcept {
    for (const auto& s : slots_) {
        if (s.id == id)
            return s.bounds;
    }
    return {};
}

void ProphetVsEditorDeck::drawCardFrame(juce::Graphics& g, const CardBox& card) const {
    const auto r = card.bounds;
    // Recessed charcoal panel card bolted onto the steel deck
    g.setColour(juce::Colour(0xC814161A));
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawLine(r.getX() + 2.0f, r.getY() + 0.6f, r.getRight() - 2.0f, r.getY() + 0.6f, 0.8f);
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 1.0f);

    // Electric-blue italic uppercase group header bar
    const auto hdr = juce::Rectangle<float>(r.getX() + 1.0f, r.getY() + 1.0f, r.getWidth() - 2.0f, 15.0f);
    juce::ColourGradient hdrGrad(col::kSeqBlueLit, hdr.getX(), hdr.getY(),
                                 col::kSeqBlueDark, hdr.getX(), hdr.getBottom(), false);
    g.setGradientFill(hdrGrad);
    g.fillRoundedRectangle(hdr, 2.0f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::BoldItalic, 10.0f));
    g.drawText(card.title, hdr.reduced(7.0f, 0.0f), juce::Justification::centredLeft, false);
}

void ProphetVsEditorDeck::drawOscWaveScope(juce::Graphics& g, juce::Rectangle<float> r,
                                           int oscIdx, int waveNum,
                                           const std::array<float, 128>& wave) const {
    g.setColour(juce::Colour(0xFF0C1418));
    g.fillRoundedRectangle(r, 2.5f);

    // Clean dedicated top header strip so OSC label and wave number never collide with waveform peaks
    const auto hdr = r.withHeight(11.0f);
    g.setColour(juce::Colour(0xFF121C22));
    g.fillRoundedRectangle(hdr, 2.0f);
    g.setColour(juce::Colour(0xFF283640));
    g.drawHorizontalLine(static_cast<int>(hdr.getBottom()), r.getX() + 1.0f, r.getRight() - 1.0f);
    g.drawRoundedRectangle(r.reduced(0.5f), 2.5f, 0.8f);

    const auto plot = r.withTrimmedTop(12.0f).reduced(3.0f, 2.0f);
    // Subtle seafoam EL zero-crossing line
    g.setColour(col::kLcdLitCenter.withAlpha(0.16f));
    g.drawHorizontalLine(static_cast<int>(plot.getCentreY()), plot.getX(), plot.getRight());

    juce::Path wp;
    for (int i = 0; i < 128; ++i) {
        const float x = plot.getX() + (static_cast<float>(i) / 127.0f) * plot.getWidth();
        const float y = plot.getCentreY() - std::clamp(wave[static_cast<size_t>(i)], -1.0f, 1.0f) * (plot.getHeight() * 0.44f);
        if (i == 0) {
            wp.startNewSubPath(x, y);
            continue;
        }
        wp.lineTo(x, y);
    }
    g.setColour(col::kLcdLitCenter.withAlpha(0.28f));
    g.strokePath(wp, juce::PathStrokeType(2.8f));
    g.setColour(col::kLcdLitCenter.withAlpha(0.92f));
    g.strokePath(wp, juce::PathStrokeType(1.15f));

    static constexpr const char* kOscTag[4] = { "OSC A", "OSC B", "OSC C", "OSC D" };
    g.setColour(col::kSeqBlueLit);
    g.setFont(FontStore::get(FontRole::BoldItalic, 8.2f));
    g.drawText(kOscTag[std::clamp(oscIdx, 0, 3)], hdr.reduced(4.0f, 0.0f), juce::Justification::centredLeft, false);

    g.setColour(col::kLcdLitCenter);
    g.setFont(FontStore::get(FontRole::Mono, 7.8f));
    const juce::String wLbl = (waveNum == 127) ? "NOISE" : (waveNum < 32 ? ("U" + juce::String(waveNum)) : ("W" + juce::String(waveNum)));
    g.drawText(wLbl, hdr.reduced(4.0f, 0.0f), juce::Justification::centredRight, false);
}

void ProphetVsEditorDeck::drawMixDiamond(juce::Graphics& g,
                                         const OpenAmProphetVsProcessor::UiSnapshot& snap,
                                         int dragMixPt) const {
    const auto r = mixDiamondRect_;
    g.setColour(juce::Colour(0xFF0C1217));
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(juce::Colour(0xFF2A3540));
    g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 0.9f);

    const auto c = r.getCentre();
    const float rad = std::min(r.getWidth(), r.getHeight()) * 0.37f;
    for (int ring = 1; ring <= 2; ++ring) {
        const float rr = rad * (static_cast<float>(ring) * 0.5f);
        juce::Path d;
        d.startNewSubPath(c.x, c.y - rr);
        d.lineTo(c.x + rr, c.y);
        d.lineTo(c.x, c.y + rr);
        d.lineTo(c.x - rr, c.y);
        d.closeSubPath();
        g.setColour(col::kSeqBlue.withAlpha(ring == 2 ? 0.50f : 0.22f));
        g.strokePath(d, juce::PathStrokeType(1.0f));
    }
    g.setColour(col::kSeqBlue.withAlpha(0.24f));
    g.drawLine(c.x - rad, c.y, c.x + rad, c.y, 0.8f);
    g.drawLine(c.x, c.y - rad, c.x, c.y + rad, 0.8f);

    g.setColour(col::kSeqBlueLit);
    g.setFont(FontStore::get(FontRole::BoldItalic, 8.5f));
    g.drawText("A", juce::Rectangle<float>(r.getX() + 2.0f, c.y - 6.0f, 12.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("C", juce::Rectangle<float>(r.getRight() - 14.0f, c.y - 6.0f, 12.0f, 12.0f), juce::Justification::centred, false);
    g.drawText("B", juce::Rectangle<float>(c.x - 6.0f, r.getY() + 1.0f, 12.0f, 11.0f), juce::Justification::centred, false);
    g.drawText("D", juce::Rectangle<float>(c.x - 6.0f, r.getBottom() - 12.0f, 12.0f, 11.0f), juce::Justification::centred, false);

    juce::Path traj;
    for (int pt = 0; pt < 5; ++pt) {
        const auto pos = mixPointToScreen(snap.mixEnvX[static_cast<size_t>(pt)],
                                          snap.mixEnvY[static_cast<size_t>(pt)]);
        if (pt == 0) {
            traj.startNewSubPath(pos);
            continue;
        }
        traj.lineTo(pos);
    }
    g.setColour(col::kLcdLitCenter.withAlpha(0.28f));
    g.strokePath(traj, juce::PathStrokeType(3.0f));
    g.setColour(col::kLcdLitCenter.withAlpha(0.88f));
    g.strokePath(traj, juce::PathStrokeType(1.3f));

    for (int pt = 0; pt < 5; ++pt) {
        const auto pos = mixPointToScreen(snap.mixEnvX[static_cast<size_t>(pt)],
                                          snap.mixEnvY[static_cast<size_t>(pt)]);
        const bool active = (dragMixPt == pt);
        g.setColour(active ? col::kRubyMid : col::kLcdLitCenter);
        g.fillEllipse(pos.x - 4.5f, pos.y - 4.5f, 9.0f, 9.0f);
        g.setColour(juce::Colour(0xFF0A1014));
        g.setFont(FontStore::get(FontRole::Mono, 7.5f));
        g.drawText(juce::String(pt), juce::Rectangle<float>(pos.x - 4.5f, pos.y - 4.5f, 9.0f, 9.0f),
                   juce::Justification::centred, false);
    }
}

void ProphetVsEditorDeck::drawEnvCurve(juce::Graphics& g, juce::Rectangle<float> r,
                                       const std::array<int, 5>& levels,
                                       const std::array<int, 5>& rates,
                                       int loopMode, bool isAmp) const {
    g.setColour(juce::Colour(0xFF0C1217));
    g.fillRoundedRectangle(r, 3.0f);
    const auto hdr = r.withHeight(12.0f);
    g.setColour(juce::Colour(0xFF121A20));
    g.fillRoundedRectangle(hdr, 2.0f);
    g.setColour(juce::Colour(0xFF2A3540));
    g.drawHorizontalLine(static_cast<int>(hdr.getBottom()), r.getX() + 1.0f, r.getRight() - 1.0f);
    g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 0.9f);

    const auto plot = r.withTrimmedTop(16.5f).reduced(7.0f, 6.5f);
    // Horizontal grid lines
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawHorizontalLine(static_cast<int>(plot.getY()), plot.getX(), plot.getRight());
    g.drawHorizontalLine(static_cast<int>(plot.getCentreY()), plot.getX(), plot.getRight());
    g.drawHorizontalLine(static_cast<int>(plot.getBottom()), plot.getX(), plot.getRight());

    auto segW = [](int rateVal) -> float {
        return 0.14f + (static_cast<float>(std::clamp(rateVal, 0, 99)) / 99.0f) * 0.86f;
    };
    const float d1 = segW(rates[0]);
    const float d2 = segW(rates[1]);
    const float d3 = segW(rates[2]);
    const float dSus = 0.35f;
    const float d4 = segW(rates[3]);
    const float total = d1 + d2 + d3 + dSus + d4;

    auto ptX = [&](float acc) -> float { return plot.getX() + (acc / total) * plot.getWidth(); };
    auto ptY = [&](int lvl) -> float {
        const float n = static_cast<float>(std::clamp(lvl, 0, 99)) / 99.0f;
        return plot.getBottom() - n * plot.getHeight();
    };

    const std::array<juce::Point<float>, 6> pts = {{
        { ptX(0.0f),                 ptY(levels[0]) },
        { ptX(d1),                   ptY(levels[1]) },
        { ptX(d1 + d2),              ptY(levels[2]) },
        { ptX(d1 + d2 + d3),         ptY(levels[3]) },
        { ptX(d1 + d2 + d3 + dSus),  ptY(levels[3]) },
        { ptX(total),                ptY(isAmp ? 0 : levels[4]) }
    }};

    // Dashed sustain / Key-off vertical marker
    g.setColour(col::kInkMuted.withAlpha(0.35f));
    const float offX = pts[4].x;
    for (float y = plot.getY(); y < plot.getBottom(); y += 5.0f)
        g.drawLine(offX, y, offX, std::min(y + 2.5f, plot.getBottom()), 0.8f);

    juce::Path curve;
    curve.startNewSubPath(pts[0]);
    for (size_t i = 1; i < pts.size(); ++i)
        curve.lineTo(pts[i]);

    const juce::Colour lineCol = isAmp ? col::kLcdLitCenter : col::kSeqBlueLit;
    g.setColour(lineCol.withAlpha(0.26f));
    g.strokePath(curve, juce::PathStrokeType(3.2f));
    g.setColour(lineCol);
    g.strokePath(curve, juce::PathStrokeType(1.4f));

    for (size_t i = 0; i < 6; ++i) {
        if (i == 4)
            continue;
        g.setColour(col::kInkBright);
        g.fillEllipse(pts[i].x - 2.3f, pts[i].y - 2.3f, 4.6f, 4.6f);
    }

    g.setColour(col::kInkMuted);
    g.setFont(FontStore::get(FontRole::BoldItalic, 8.0f));
    g.drawText(isAmp ? "AMP CONTOUR" : "FIL CONTOUR", hdr.reduced(5.0f, 0.0f), juce::Justification::centredLeft, false);

    if (loopMode > 0) {
        g.setColour(col::kRubyHot);
        g.setFont(FontStore::get(FontRole::Mono, 7.6f));
        g.drawText(pvsparams::kEnvLoops[std::clamp(loopMode, 0, 6)],
                   hdr.reduced(5.0f, 0.0f), juce::Justification::centredRight, false);
    }
}

void ProphetVsEditorDeck::drawKnobSlot(juce::Graphics& g, const ControlSlot& slot,
                                       const pvsparams::ParamSpec& s, int rawVal,
                                       bool hovered, bool dragging) const {
    const auto r = slot.bounds;
    const float norm = pvsparams::paramToNorm(s, rawVal);
    const juce::String valStr(pvsparams::formatValue(s, rawVal));

    if (slot.compact) {
        // Horizontal compact studio slot: knob left, italic label + dark mono value pill right
        g.setColour(hovered ? juce::Colour(0xFF232830) : juce::Colour(0xFF191C21));
        g.fillRoundedRectangle(r, 2.5f);
        g.setColour(dragging ? col::kLcdLitCenter.withAlpha(0.75f)
                             : (hovered ? col::kSeqBlueLit.withAlpha(0.60f) : juce::Colour(0xFF2C313A)));
        g.drawRoundedRectangle(r.reduced(0.5f), 2.5f, 0.8f);

        const float knobR = std::min(12.0f, (r.getHeight() - 10.0f) * 0.5f);
        const juce::Point<float> kc(r.getX() + knobR + 5.0f, r.getCentreY());
        drawProphetKnob(g, kc, knobR, norm, s.bipolar, hovered, dragging, 7);

        const float tx = kc.x + knobR + 5.0f;
        const float tw = std::max(10.0f, r.getRight() - tx - 3.0f);
        g.setColour(col::kInkMain);
        g.setFont(FontStore::get(FontRole::SemiBoldItalic, 8.8f));
        g.drawText(s.shortLabel, juce::Rectangle<float>(tx, r.getY() + 3.0f, tw, 13.0f),
                   juce::Justification::centredLeft, false);

        const auto pill = juce::Rectangle<float>(tx, r.getBottom() - 19.0f, tw, 15.0f);
        g.setColour(juce::Colour(0xFF0C0F14));
        g.fillRoundedRectangle(pill, 2.0f);
        g.setColour(dragging ? col::kLcdLitCenter : col::kInkBright);
        g.setFont(FontStore::get(FontRole::Mono, 8.6f));
        g.drawText(valStr, pill.reduced(2.0f, 0.0f), juce::Justification::centred, false);
        return;
    }

    // Standard vertical rotary slot (Osc A-D, Filter hero knobs, Mod bipolar amounts)
    g.setColour(hovered ? juce::Colour(0xFF22272F) : juce::Colour(0xFF171A1F));
    g.fillRoundedRectangle(r, 2.5f);
    g.setColour(dragging ? col::kLcdLitCenter.withAlpha(0.75f)
                         : (hovered ? col::kSeqBlueLit.withAlpha(0.55f) : juce::Colour(0xFF282D35)));
    g.drawRoundedRectangle(r.reduced(0.5f), 2.5f, 0.8f);

    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 9.0f));
    g.drawText(s.shortLabel, juce::Rectangle<float>(r.getX() + 2.0f, r.getY() + 2.0f, r.getWidth() - 4.0f, 12.0f),
               juce::Justification::centred, false);

    const float pillH = 14.0f;
    const float knobAreaTop = r.getY() + 14.0f;
    const float knobAreaBot = r.getBottom() - pillH - 3.0f;
    const float availH = std::max(14.0f, knobAreaBot - knobAreaTop);
    const float knobR = std::clamp(std::min(r.getWidth() * 0.31f, (availH - 12.0f) * 0.5f), 9.0f, 18.0f);
    const juce::Point<float> kc(r.getCentreX(), (knobAreaTop + knobAreaBot) * 0.5f + 1.0f);
    drawProphetKnob(g, kc, knobR, norm, s.bipolar, hovered, dragging, (knobR >= 15.0f) ? 11 : 7);

    const auto pill = juce::Rectangle<float>(r.getX() + 3.0f, r.getBottom() - pillH - 2.0f, r.getWidth() - 6.0f, pillH);
    g.setColour(juce::Colour(0xFF0C0F14));
    g.fillRoundedRectangle(pill, 2.0f);
    const juce::Colour valCol = dragging ? col::kLcdLitCenter
                                         : ((s.bipolar && rawVal != 0) ? col::kLcdLitCenter.withAlpha(0.92f) : col::kInkBright);
    g.setColour(valCol);
    g.setFont(FontStore::get(FontRole::Mono, 8.6f));
    g.drawText(valStr, pill.reduced(1.0f, 0.0f), juce::Justification::centred, false);
}

void ProphetVsEditorDeck::drawMenuSlot(juce::Graphics& g, const ControlSlot& slot,
                                       const pvsparams::ParamSpec& s, int rawVal, bool hovered) const {
    const auto r = slot.bounds;
    const juce::String valStr(pvsparams::formatValue(s, rawVal));

    g.setColour(hovered ? juce::Colour(0xFF232830) : juce::Colour(0xFF191C21));
    g.fillRoundedRectangle(r, 2.5f);
    g.setColour(hovered ? col::kSeqBlueLit.withAlpha(0.75f) : juce::Colour(0xFF2C313A));
    g.drawRoundedRectangle(r.reduced(0.5f), 2.5f, 0.8f);

    g.setColour(col::kInkMuted);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 8.8f));
    g.drawText(s.shortLabel, juce::Rectangle<float>(r.getX() + 4.0f, r.getY() + 3.0f, r.getWidth() - 8.0f, 13.0f),
               juce::Justification::centredLeft, false);

    const auto box = juce::Rectangle<float>(r.getX() + 4.0f, r.getBottom() - 21.0f, r.getWidth() - 8.0f, 17.0f);
    g.setColour(juce::Colour(0xFF0E1319));
    g.fillRoundedRectangle(box, 2.0f);
    g.setColour(col::kSeqBlue.withAlpha(hovered ? 0.85f : 0.45f));
    g.drawRoundedRectangle(box.reduced(0.4f), 2.0f, 0.8f);

    g.setColour(col::kLcdLitCenter);
    g.setFont(FontStore::get(FontRole::Mono, 8.8f));
    g.drawText(valStr, box.reduced(3.0f, 0.0f).withTrimmedRight(8.0f), juce::Justification::centredLeft, false);

    // Crisp chevron arrow on right of selector box
    juce::Path chev;
    const float cx = box.getRight() - 6.0f;
    const float cy = box.getCentreY();
    chev.startNewSubPath(cx - 2.6f, cy - 1.5f);
    chev.lineTo(cx, cy + 1.9f);
    chev.lineTo(cx + 2.6f, cy - 1.5f);
    g.setColour(col::kInkMain.withAlpha(0.78f));
    g.strokePath(chev, juce::PathStrokeType(1.2f));
}

void ProphetVsEditorDeck::drawToggleSlot(juce::Graphics& g, const ControlSlot& slot,
                                         const pvsparams::ParamSpec& s, int rawVal, bool hovered) const {
    const auto r = slot.bounds;
    const bool on = (rawVal != 0);

    g.setColour(hovered ? juce::Colour(0xFF232830) : juce::Colour(0xFF191C21));
    g.fillRoundedRectangle(r, 2.5f);
    g.setColour(hovered ? col::kSeqBlueLit.withAlpha(0.75f) : juce::Colour(0xFF2C313A));
    g.drawRoundedRectangle(r.reduced(0.5f), 2.5f, 0.8f);

    g.setColour(col::kInkMain);
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 8.8f));
    g.drawText(s.shortLabel, juce::Rectangle<float>(r.getX() + 4.0f, r.getY() + 3.0f, r.getWidth() - 8.0f, 13.0f),
               juce::Justification::centredLeft, false);

    // Stepped Prophet VS Omron-style toggle pill with round ruby LED dome
    const auto cap = juce::Rectangle<float>(r.getX() + 5.0f, r.getBottom() - 21.0f, r.getWidth() - 10.0f, 17.0f);
    g.setColour(on ? col::kCapTealTop : col::kCapBlackTop);
    g.fillRoundedRectangle(cap, 2.0f);
    g.setColour(juce::Colours::white.withAlpha(on ? 0.24f : 0.12f));
    g.drawLine(cap.getX() + 1.5f, cap.getY() + 1.0f, cap.getRight() - 1.5f, cap.getY() + 1.0f, 0.8f);

    drawRubyLedDome(g, { cap.getX() + 9.0f, cap.getCentreY() }, 3.0f, on);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::Mono, 8.5f));
    g.drawText(juce::String(pvsparams::formatValue(s, rawVal)), cap.withTrimmedLeft(16.0f).withTrimmedRight(3.0f),
               juce::Justification::centred, false);
}

void ProphetVsEditorDeck::drawModMatrixCell(juce::Graphics& g, const ControlSlot& slot,
                                            int rawVal, bool hovered) const {
    const auto r = slot.bounds;
    const bool on = (rawVal != 0);

    g.setColour(on ? juce::Colour(0xFF233845) : (hovered ? juce::Colour(0xFF252930) : juce::Colour(0xFF171A1F)));
    g.fillRoundedRectangle(r, 2.0f);
    g.setColour(on ? col::kSeqBlueLit.withAlpha(0.85f)
                   : (hovered ? col::kSeqBlue.withAlpha(0.65f) : juce::Colour(0xFF2B3038)));
    g.drawRoundedRectangle(r.reduced(0.4f), 2.0f, 0.75f);

    drawRubyLedDome(g, { r.getX() + 7.5f, r.getCentreY() }, 2.4f, on);

    g.setColour(on ? col::kInkBright : col::kInkMuted);
    g.setFont(FontStore::get(FontRole::Mono, 8.0f));
    g.drawText(slot.cellText != nullptr ? slot.cellText : "",
               r.withTrimmedLeft(13.0f).withTrimmedRight(2.0f),
               juce::Justification::centred, false);
}

void ProphetVsEditorDeck::drawModMatrixChrome(juce::Graphics& g, juce::Rectangle<float> matrixArea) const {
    g.setColour(juce::Colour(0x880B0E12));
    g.fillRoundedRectangle(matrixArea.expanded(2.0f, 1.0f), 2.5f);
    g.setColour(juce::Colour(0xFF252C36));
    g.drawRoundedRectangle(matrixArea.expanded(2.0f, 1.0f).reduced(0.4f), 2.5f, 0.8f);

    const float srcColW = 72.0f;
    const float colAreaX = matrixArea.getX() + srcColW + 4.0f;
    const float colPitch = (matrixArea.getWidth() - srcColW - 6.0f) / 15.0f;
    const float gridTopY = matrixArea.getY() + 15.0f;
    const float rowPitch = 15.4f;

    // Column destination headings
    g.setFont(FontStore::get(FontRole::BoldItalic, 8.4f));
    for (int c = 0; c < 15; ++c) {
        const float cx = colAreaX + static_cast<float>(c) * colPitch;
        g.setColour(col::kSeqBlueLit);
        g.drawText(kModDestCols[c], juce::Rectangle<float>(cx, matrixArea.getY(), colPitch - 3.0f, 13.0f),
                   juce::Justification::centred, false);
    }

    // Subtle alternating row bands + source labels + faint unroutable placeholder dots
    g.setFont(FontStore::get(FontRole::SemiBoldItalic, 8.8f));
    for (int row = 0; row < 7; ++row) {
        const float ry = gridTopY + static_cast<float>(row) * rowPitch;
        if ((row & 1) == 1) {
            g.setColour(juce::Colours::white.withAlpha(0.025f));
            g.fillRect(matrixArea.getX(), ry - 0.5f, matrixArea.getWidth(), rowPitch);
        }
        g.setColour(col::kInkMain);
        g.drawText(kModSourceNames[row], juce::Rectangle<float>(matrixArea.getX() + 2.0f, ry, srcColW - 4.0f, 13.8f),
                   juce::Justification::centredRight, false);
        for (int c = 0; c < 15; ++c) {
            const float cx = colAreaX + static_cast<float>(c) * colPitch + (colPitch - 3.0f) * 0.5f;
            g.setColour(juce::Colours::white.withAlpha(0.08f));
            g.fillEllipse(cx - 1.2f, ry + 5.7f, 2.4f, 2.4f);
        }
    }
}

void ProphetVsEditorDeck::paint(juce::Graphics& g,
                                const OpenAmProphetVsProcessor::UiSnapshot& snap,
                                const juce::Image& steelTile,
                                int hoverSlotIdx,
                                int dragSlotIdx,
                                int dragMixPt) const {
    const juce::Rectangle<float> deckRect(0.0f, kDeckTopY, 1440.0f, kDeckHeight);

    // Powder-coated charcoal steel chassis continuation
    if (steelTile.isValid()) {
        g.setTiledImageFill(steelTile, 0, static_cast<int>(kDeckTopY), 1.0f);
        g.fillRect(deckRect);
    }
    if (!steelTile.isValid()) {
        g.setColour(col::kChassisBase);
        g.fillRect(deckRect);
    }

    // Directional studio lighting vignette across deck
    {
        juce::ColourGradient shade(juce::Colours::black.withAlpha(0.32f), 0.0f, kDeckTopY,
                                   juce::Colours::black.withAlpha(0.46f), 0.0f, kDeckBottomY, false);
        shade.addColour(0.08, juce::Colours::black.withAlpha(0.10f));
        g.setGradientFill(shade);
        g.fillRect(deckRect);
    }

    // Bolted steel seam + electric-blue trim bar + live hover readout strip (y = 1068..1092)
    g.setColour(juce::Colour(0xFF0B0D10));
    g.fillRect(0.0f, kDeckTopY, 1440.0f, 2.0f);
    g.setColour(col::kSeqBlue);
    g.fillRect(12.0f, kDeckTopY + 3.0f, 1416.0f, 2.5f);

    g.setColour(col::kInkBright);
    g.setFont(FontStore::get(FontRole::BoldItalic, 11.2f));
    g.drawText("PROPHET VS FULL PARAMETER EDITOR  //  ALL 116 OS r1.2 PATCH BYTES (SCALED NRPN)",
               juce::Rectangle<float>(16.0f, kDeckTopY + 7.0f, 640.0f, 17.0f),
               juce::Justification::centredLeft, false);

    // Live parameter hover/drag readout strip (never displays any lock badge or "(Locked)" suffix)
    const int activeSlot = (dragSlotIdx >= 0) ? dragSlotIdx : hoverSlotIdx;
    const juce::Rectangle<float> readoutRect(670.0f, kDeckTopY + 7.0f, 758.0f, 17.0f);
    g.setColour(juce::Colour(0xFF0E1217));
    g.fillRoundedRectangle(readoutRect, 2.5f);
    g.setColour(col::kSeqBlue.withAlpha(activeSlot >= 0 ? 0.80f : 0.30f));
    g.drawRoundedRectangle(readoutRect.reduced(0.4f), 2.5f, 0.8f);

    juce::String readoutText = "HOVER OR DRAG ANY PARAMETER  |  RIGHT-CLICK OR ALT-CLICK FOR LOCK / CC / VALUE MENU";
    if (activeSlot >= 0 && activeSlot < static_cast<int>(slots_.size())) {
        const auto& s = pvsparams::spec(slots_[static_cast<size_t>(activeSlot)].id);
        const int v = snap.getParamValue(s.id);
        const juce::String nrpnHex = juce::String::toHexString(static_cast<int>(s.nrpn)).toUpperCase().paddedLeft('0', 4);
        readoutText = juce::String(s.fullName).toUpperCase()
                    + "  (NRPN 0x" + nrpnHex + ")  =  "
                    + juce::String(pvsparams::formatValue(s, v));
    }
    g.setColour(activeSlot >= 0 ? col::kLcdLitCenter : col::kInkMuted);
    g.setFont(FontStore::get(FontRole::Mono, 9.6f));
    g.drawText(readoutText, readoutRect.reduced(8.0f, 0.0f), juce::Justification::centredRight, false);

    // Draw all 8 module card frames
    for (const auto& card : cards_)
        drawCardFrame(g, card);

    // Draw Oscillator A-D 12-bit live waveform scopes
    for (int o = 0; o < 4; ++o) {
        drawOscWaveScope(g, oscWaveRects_[static_cast<size_t>(o)], o,
                         snap.oscWave[static_cast<size_t>(o)],
                         snap.cornerWaves[static_cast<size_t>(o)]);
    }

    // Draw interactive 2D Mix Envelope diamond
    drawMixDiamond(g, snap, dragMixPt);

    // Draw live Filter & Amp 5-stage envelope contour displays
    const std::array<int, 5> filLvls = {
        snap.getParamValue(pvsparams::ParamId::FilLevel0),
        snap.getParamValue(pvsparams::ParamId::FilLevel1),
        snap.getParamValue(pvsparams::ParamId::FilLevel2),
        snap.getParamValue(pvsparams::ParamId::FilLevel3),
        snap.getParamValue(pvsparams::ParamId::FilLevel4)
    };
    const std::array<int, 5> filRates = {
        snap.getParamValue(pvsparams::ParamId::FilRate1),
        snap.getParamValue(pvsparams::ParamId::FilRate2),
        snap.getParamValue(pvsparams::ParamId::FilRate3),
        snap.getParamValue(pvsparams::ParamId::FilRate4),
        snap.getParamValue(pvsparams::ParamId::FilRate4A)
    };
    drawEnvCurve(g, filEnvPlotRect_, filLvls, filRates, snap.getParamValue(pvsparams::ParamId::FilLoop), false);

    const std::array<int, 5> ampLvls = {
        snap.getParamValue(pvsparams::ParamId::AmpLevel0),
        snap.getParamValue(pvsparams::ParamId::AmpLevel1),
        snap.getParamValue(pvsparams::ParamId::AmpLevel2),
        snap.getParamValue(pvsparams::ParamId::AmpLevel3),
        0
    };
    const std::array<int, 5> ampRates = {
        snap.getParamValue(pvsparams::ParamId::AmpRate1),
        snap.getParamValue(pvsparams::ParamId::AmpRate2),
        snap.getParamValue(pvsparams::ParamId::AmpRate3),
        snap.getParamValue(pvsparams::ParamId::AmpRate4),
        snap.getParamValue(pvsparams::ParamId::AmpRate4A)
    };
    drawEnvCurve(g, ampEnvPlotRect_, ampLvls, ampRates, snap.getParamValue(pvsparams::ParamId::AmpLoop), true);

    // Draw Mod Matrix labels & column grid chrome behind the 49 toggle cells
    drawModMatrixChrome(g, modMatrixGridRect_);

    // Draw all 143 parameter controls
    for (size_t i = 0; i < slots_.size(); ++i) {
        const auto& slot = slots_[i];
        const auto& s = pvsparams::spec(slot.id);
        const int rawVal = snap.getParamValue(slot.id);
        const bool hov = (static_cast<int>(i) == hoverSlotIdx);
        const bool drg = (static_cast<int>(i) == dragSlotIdx);

        if (slot.modMatrixCell) {
            drawModMatrixCell(g, slot, rawVal, hov);
            continue;
        }
        if (s.kind == pvsparams::ControlKind::Menu) {
            drawMenuSlot(g, slot, s, rawVal, hov);
            continue;
        }
        if (s.kind == pvsparams::ControlKind::Toggle) {
            drawToggleSlot(g, slot, s, rawVal, hov);
            continue;
        }
        drawKnobSlot(g, slot, s, rawVal, hov, drg);
    }
}

} // namespace pvsui
