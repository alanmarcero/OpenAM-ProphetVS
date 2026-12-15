#include "ProphetVsPanel.h"
#include "Hd44780Font5x7.h"
#include "PvsFontData.h"
#include <algorithm>
#include <cmath>

namespace pvsui {

namespace {

// 1986 Sequential Circuits Prophet VS Palette
const juce::Colour kBgDeep       (0xFF0E1015);
const juce::Colour kChassisTop   (0xFF1F232C);
const juce::Colour kChassisBot   (0xFF151820);
const juce::Colour kModuleFill   (0xFF171B23);
const juce::Colour kModuleBorder (0xFF2D3444);
const juce::Colour kCyan         (0xFF36DCED);
const juce::Colour kCyanDim      (0xFF1B5B66);
const juce::Colour kIceBlue      (0xFF79BFE8);
const juce::Colour kAmber        (0xFFF3B54A);
const juce::Colour kCrimson      (0xFFE83A44);
const juce::Colour kVfdLit       (0xFF5DFFD3);
const juce::Colour kVfdGlow      (0xFF25C49E);
const juce::Colour kVfdGhost     (0xFF0E2924);
const juce::Colour kTextBright   (0xFFEAF0F6);
const juce::Colour kTextMuted    (0xFF8B96A8);

bool isBlackKey(int note) {
    int m = note % 12;
    return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
}

void drawScrew(juce::Graphics& g, float cx, float cy, float r) {
    juce::ColourGradient grad(juce::Colour(0xFF4B5260), cx - r * 0.5f, cy - r * 0.5f,
                              juce::Colour(0xFF181B22), cx + r * 0.6f, cy + r * 0.6f, true);
    g.setGradientFill(grad);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    g.setColour(juce::Colour(0xFF090B0E));
    g.drawEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f, 0.9f);
    g.setColour(juce::Colour(0xFF121419));
    g.drawLine(cx - r * 0.55f, cy - r * 0.25f, cx + r * 0.55f, cy + r * 0.25f, 1.2f);
    g.setColour(juce::Colour(0x38FFFFFF));
    g.drawLine(cx - r * 0.5f, cy - r * 0.35f, cx + r * 0.5f, cy + r * 0.15f, 0.6f);
}

void drawLedJewel(juce::Graphics& g, float cx, float cy, float r, bool on, juce::Colour litCol) {
    // Dark metal bezel ring
    g.setColour(juce::Colour(0xFF090A0D));
    g.fillEllipse(cx - r - 1.3f, cy - r - 1.3f, (r + 1.3f) * 2.0f, (r + 1.3f) * 2.0f);
    g.setColour(juce::Colour(0xFF39404F));
    g.drawEllipse(cx - r - 1.1f, cy - r - 1.1f, (r + 1.1f) * 2.0f, (r + 1.1f) * 2.0f, 0.7f);

    if (on) {
        // Soft optical bloom halo
        juce::ColourGradient halo(litCol.withAlpha(0.55f), cx, cy,
                                  litCol.withAlpha(0.0f), cx + r * 3.1f, cy + r * 3.1f, true);
        g.setGradientFill(halo);
        g.fillEllipse(cx - r * 3.0f, cy - r * 3.0f, r * 6.0f, r * 6.0f);

        juce::ColourGradient core(juce::Colours::white.interpolatedWith(litCol, 0.35f),
                                  cx - r * 0.25f, cy - r * 0.25f,
                                  litCol.darker(0.35f), cx + r, cy + r, true);
        g.setGradientFill(core);
        g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    } else {
        juce::ColourGradient offGrad(litCol.darker(0.82f), cx - r * 0.3f, cy - r * 0.3f,
                                     juce::Colour(0xFF140D0E), cx + r, cy + r, true);
        g.setGradientFill(offGrad);
        g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.setColour(juce::Colour(0x28FFFFFF));
        g.fillEllipse(cx - r * 0.45f, cy - r * 0.5f, r * 0.5f, r * 0.35f);
    }
}

void drawBeveledSevenSeg(juce::Graphics& g, juce::Rectangle<float> r, int digit,
                         juce::Colour lit, juce::Colour ghost) {
    // Classic slanted 7-segment LED polygon renderer
    static constexpr uint8_t kSegs[16] = {
        0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07,
        0x7F, 0x6F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    uint8_t mask = (digit >= 0 && digit < 16) ? kSegs[digit] : 0;

    const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float t = std::max(2.6f, w * 0.145f);
    const float slant = 2.6f; // subtle hardware italic lean
    const float halfH = h * 0.5f;

    auto pt = [&](float px, float py) -> juce::Point<float> {
        float tNorm = 1.0f - (py - y) / h;
        return { px + (tNorm - 0.5f) * slant, py };
    };

    auto drawHoriz = [&](bool on, float yMid) {
        juce::Path p;
        float x0 = x + t * 0.85f, x1 = x + w - t * 0.85f;
        float ht = t * 0.5f;
        p.startNewSubPath(pt(x0, yMid));
        p.lineTo(pt(x0 + ht, yMid - ht));
        p.lineTo(pt(x1 - ht, yMid - ht));
        p.lineTo(pt(x1, yMid));
        p.lineTo(pt(x1 - ht, yMid + ht));
        p.lineTo(pt(x0 + ht, yMid + ht));
        p.closeSubPath();
        if (on) {
            g.setColour(lit.withAlpha(0.24f));
            g.strokePath(p, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(lit);
        } else {
            g.setColour(ghost);
        }
        g.fillPath(p);
    };

    auto drawVert = [&](bool on, float xMid, float y0, float y1) {
        juce::Path p;
        float ht = t * 0.5f;
        float ya = y0 + t * 0.55f, yb = y1 - t * 0.55f;
        p.startNewSubPath(pt(xMid, ya));
        p.lineTo(pt(xMid + ht, ya + ht));
        p.lineTo(pt(xMid + ht, yb - ht));
        p.lineTo(pt(xMid, yb));
        p.lineTo(pt(xMid - ht, yb - ht));
        p.lineTo(pt(xMid - ht, ya + ht));
        p.closeSubPath();
        if (on) {
            g.setColour(lit.withAlpha(0.24f));
            g.strokePath(p, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(lit);
        } else {
            g.setColour(ghost);
        }
        g.fillPath(p);
    };

    drawHoriz((mask & 0x01) != 0, y + t * 0.55f);
    drawVert ((mask & 0x02) != 0, x + w - t * 0.55f, y, y + halfH);
    drawVert ((mask & 0x04) != 0, x + w - t * 0.55f, y + halfH, y + h);
    drawHoriz((mask & 0x08) != 0, y + h - t * 0.55f);
    drawVert ((mask & 0x10) != 0, x + t * 0.55f, y + halfH, y + h);
    drawVert ((mask & 0x20) != 0, x + t * 0.55f, y, y + halfH);
    drawHoriz((mask & 0x40) != 0, y + halfH);
}

void drawKnurledKnob(juce::Graphics& g, juce::Rectangle<float> bounds, float norm01,
                     bool bipolar, juce::Colour accent, const juce::Font& lblFont, const char* label) {
    const auto c = bounds.getCentre();
    const float r = std::min(bounds.getWidth(), bounds.getHeight()) * 0.48f;
    const float startAng = -2.356f;
    const float endAng   = +2.356f;
    const float curAng   = startAng + std::clamp(norm01, 0.0f, 1.0f) * (endAng - startAng);

    // Outer calibrated arc track
    const float arcR = r + 5.0f;
    juce::Path bgArc;
    bgArc.addCentredArc(c.x, c.y, arcR, arcR, 0.0f, startAng, endAng, true);
    g.setColour(juce::Colour(0xFF28303E));
    g.strokePath(bgArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active illuminated value arc
    juce::Path valArc;
    float a0 = bipolar ? 0.0f : startAng;
    float a1 = curAng;
    if (std::abs(a1 - a0) > 0.01f) {
        valArc.addCentredArc(c.x, c.y, arcR, arcR, 0.0f, std::min(a0, a1), std::max(a0, a1), true);
        g.setColour(accent.withAlpha(0.35f));
        g.strokePath(valArc, juce::PathStrokeType(4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(accent);
        g.strokePath(valArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Cast shadow onto chassis
    g.setColour(juce::Colour(0x88000000));
    g.fillEllipse(c.x - r + 2.0f, c.y - r + 4.0f, r * 2.0f, r * 2.0f);

    // Outer metallic skirt + subtle knurling ridges
    juce::ColourGradient skirt(juce::Colour(0xFF3E4554), c.x - r, c.y - r,
                               juce::Colour(0xFF14171E), c.x + r, c.y + r, false);
    g.setGradientFill(skirt);
    g.fillEllipse(c.x - r, c.y - r, r * 2.0f, r * 2.0f);

    for (int k = 0; k < 24; ++k) {
        float ang = k * (6.2831853f / 24.0f);
        g.setColour((k & 1) ? juce::Colour(0x28FFFFFF) : juce::Colour(0x40000000));
        g.drawLine(c.x + std::cos(ang) * (r * 0.78f), c.y + std::sin(ang) * (r * 0.78f),
                   c.x + std::cos(ang) * (r * 0.98f), c.y + std::sin(ang) * (r * 0.98f), 1.0f);
    }

    // Recessed brushed aluminum top cap
    float capR = r * 0.76f;
    juce::ColourGradient cap(juce::Colour(0xFF343B48), c.x - capR * 0.7f, c.y - capR * 0.7f,
                             juce::Colour(0xFF1A1E27), c.x + capR * 0.8f, c.y + capR * 0.8f, false);
    g.setGradientFill(cap);
    g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);
    g.setColour(juce::Colour(0x38FFFFFF));
    g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 0.85f);

    // Crisp illuminated pointer notch
    float px0 = c.x + std::sin(curAng) * (capR * 0.25f);
    float py0 = c.y - std::cos(curAng) * (capR * 0.25f);
    float px1 = c.x + std::sin(curAng) * (capR * 0.88f);
    float py1 = c.y - std::cos(curAng) * (capR * 0.88f);
    g.setColour(accent.withAlpha(0.45f));
    g.drawLine(px0, py0, px1, py1, 4.2f);
    g.setColour(juce::Colours::white);
    g.drawLine(px0, py0, px1, py1, 2.0f);

    // Silkscreen label below
    g.setFont(lblFont);
    g.setColour(kTextMuted);
    g.drawText(label, juce::Rectangle<float>(c.x - 36.0f, bounds.getBottom() + 4.0f, 72.0f, 14.0f),
               juce::Justification::centred);
}

} // namespace

ProphetVsPanel::ProphetVsPanel(OpenAmProphetVsProcessor& proc) : proc_(proc) {
    setWantsKeyboardFocus(false);
    setTitle("Sequential Circuits Prophet VS Front Panel");
    setDescription("Hardware-accurate Prophet VS vector synthesizer control surface with joystick, 4 I-625 waveforms, 16x2 LCD, and 61-key keyboard");
    loadFonts();
    buildLayout();
    refreshSnapshot();
    startTimerHz(30);
}

ProphetVsPanel::~ProphetVsPanel() {
    stopTimer();
}

void ProphetVsPanel::loadFonts() {
    tfMichroma_    = juce::Typeface::createSystemTypefaceFor(pvsfonts::MichromaRegular_ttf, pvsfonts::MichromaRegular_ttfSize);
    tfArchivo_     = juce::Typeface::createSystemTypefaceFor(pvsfonts::ArchivoCondensedBold_ttf, pvsfonts::ArchivoCondensedBold_ttfSize);
    tfArchivoSemi_ = juce::Typeface::createSystemTypefaceFor(pvsfonts::ArchivoSemiCondensedBold_ttf, pvsfonts::ArchivoSemiCondensedBold_ttfSize);
    tfJost_        = juce::Typeface::createSystemTypefaceFor(pvsfonts::JostMedium_ttf, pvsfonts::JostMedium_ttfSize);
    tfJostSemi_    = juce::Typeface::createSystemTypefaceFor(pvsfonts::JostSemiBold_ttf, pvsfonts::JostSemiBold_ttfSize);
    tfMono_        = juce::Typeface::createSystemTypefaceFor(pvsfonts::JetBrainsMonoMedium_ttf, pvsfonts::JetBrainsMonoMedium_ttfSize);
}

void ProphetVsPanel::refreshSnapshot() {
    if (!injectedSnapshot_)
        snap_ = proc_.getUiSnapshot();
}

void ProphetVsPanel::timerCallback() {
    refreshSnapshot();
    repaint();
}

void ProphetVsPanel::buildLayout() {
    modules_.clear();
    buttons_.clear();

    // Top studio bar integrated between the walnut end-cheeks (x = 26..1334)
    topBarRect_   = { 26.0f, 0.0f, 1308.0f, 44.0f };
    btnProgPrev_  = { 344.0f, 9.0f, 24.0f, 26.0f };
    btnProgMenu_  = { 370.0f, 9.0f, 186.0f, 26.0f };
    btnProgNext_  = { 558.0f, 9.0f, 24.0f, 26.0f };

    btnLoadRom_   = { 736.0f, 9.0f, 84.0f, 26.0f };
    btnLoadSyx_   = { 826.0f, 9.0f, 84.0f, 26.0f };
    btnSaveSyx_   = { 916.0f, 9.0f, 84.0f, 26.0f };
    btnDacMode_   = { 1006.0f, 9.0f, 118.0f, 26.0f };
    btnInitPatch_ = { 1130.0f, 9.0f, 54.0f, 26.0f };
    btnPanic_     = { 1190.0f, 9.0f, 62.0f, 26.0f };
    meterRect_    = { 1262.0f, 9.0f, 58.0f, 26.0f };

    // LEFT HERO BAY: Vector Joystick + 4 Corner Wave Tiles + Data Fader + Vol/Bal + Filter Telemetry
    vectorPanelRect_ = { 40.0f, 56.0f, 382.0f, 444.0f };
    joyRect_         = { 52.0f, 82.0f, 272.0f, 272.0f };
    for (int i = 0; i < 4; ++i) {
        waveTileRects_[i] = { 52.0f + i * 69.5f, 362.0f, 63.5f, 58.0f };
    }
    filterStripRect_ = { 52.0f, 430.0f, 358.0f, 60.0f };

    dataSliderRect_  = { 340.0f, 80.0f, 66.0f, 164.0f };
    masterVolRect_   = { 346.0f, 266.0f, 54.0f, 54.0f };
    stereoBalRect_   = { 346.0f, 348.0f, 54.0f, 54.0f };

    // CENTER-TOP UNIFIED SMOKED-GLASS INSTRUMENT BRIDGE
    bridgeRect_   = { 434.0f, 56.0f, 886.0f, 108.0f };
    lcdRect_      = { 446.0f, 68.0f, 396.0f, 84.0f };
    segRect_      = { 854.0f, 68.0f, 96.0f, 84.0f };
    scopeRect_    = { 962.0f, 68.0f, 188.0f, 84.0f };
    voiceBarRect_ = { 1162.0f, 68.0f, 146.0f, 84.0f };

    auto addMod = [&](float x, float y, float w, float h, const char* title, juce::Colour accent) {
        modules_.push_back({ { x, y, w, h }, title, accent });
    };
    auto addBtn = [&](float x, float y, float w, float h, const char* lbl, pvs::ButtonId id, int led = -1, int st = 0) {
        buttons_.push_back({ { x, y, w, h }, lbl, id, led, st });
    };

    // Helper to place a row of evenly spaced buttons inside a module frame
    auto populateRow = [&](float mx, float my, float mw, float mh, const char* title, juce::Colour acc,
                           std::initializer_list<std::tuple<const char*, pvs::ButtonId, int, int>> items) {
        addMod(mx, my, mw, mh, title, acc);
        int n = static_cast<int>(items.size());
        float padX = 9.0f, gap = 6.0f;
        float bw = (mw - 2.0f * padX - gap * (n - 1)) / static_cast<float>(n);
        float bh = 38.0f;
        float by = my + mh - bh - 9.0f;
        int i = 0;
        for (const auto& [lbl, id, led, st] : items) {
            addBtn(mx + padX + i * (bw + gap), by, bw, bh, lbl, id, led, st);
            ++i;
        }
    };

    // CENTER ARCHITECTURAL PARAMETER MODULES (x = 434..1026 -> 592 px wide, y = 174..500)
    const float cx = 434.0f;
    const float mh = 74.0f;
    const float mg = 10.0f;

    // Row 1 (y = 174): OSCILLATORS (4) + CEM3379 FILTER (3)
    populateRow(cx, 174.0f, 336.0f, mh, "OSCILLATORS  (A / B / C / D)", kCyan, {
        { "SELECT", pvs::ButtonId::SelectOsc, -1, 0 },
        { "WAVE #", pvs::ButtonId::OscWave,   -1, 0 },
        { "COARSE", pvs::ButtonId::OscCoarse, -1, 0 },
        { "FINE",   pvs::ButtonId::OscFine,   -1, 0 },
    });
    populateRow(cx + 346.0f, 174.0f, 246.0f, mh, "CEM3379 ANALOG FILTER", kAmber, {
        { "CUTOFF",  pvs::ButtonId::FilterCutoff, -1, 1 },
        { "RES",     pvs::ButtonId::FilterRes,    -1, 1 },
        { "ENV AMT", pvs::ButtonId::FilterEnvAmt, -1, 1 },
    });

    // Row 2 (y = 258): 5-STAGE ENVELOPES (6) + STEREO BBD CHORUS (3)
    populateRow(cx, 258.0f, 386.0f, mh, "5-STAGE ENVELOPES  (AMP / FIL / MIX)", kCyan, {
        { "ENV SEL", pvs::ButtonId::SelectEnv, -1, 0 },
        { "POINT",   pvs::ButtonId::EnvPoint,  -1, 0 },
        { "RATE",    pvs::ButtonId::EnvRate,   -1, 0 },
        { "LEVEL",   pvs::ButtonId::EnvLevel,  -1, 0 },
        { "LOOP",    pvs::ButtonId::EnvLoop,   -1, 0 },
        { "REPEAT",  pvs::ButtonId::EnvRepeat, -1, 0 },
    });
    populateRow(cx + 396.0f, 258.0f, 196.0f, mh, "BBD CHORUS", kVfdLit, {
        { "LEFT",   pvs::ButtonId::ChorusLeft,    3, 0 },
        { "RIGHT",  pvs::ButtonId::ChorusRight,   4, 0 },
        { "RT/DEP", pvs::ButtonId::ChorusRateDep, -1, 0 },
    });

    // Row 3 (y = 342): LFO & MOD MATRIX (5) + VOICE CONTROL (4)
    populateRow(cx, 342.0f, 326.0f, mh, "LFO & MODULATION MATRIX", kIceBlue, {
        { "LFO SEL", pvs::ButtonId::SelectLfo, -1, 0 },
        { "RATE",    pvs::ButtonId::LfoRate,   -1, 0 },
        { "SHAPE",   pvs::ButtonId::LfoShape,  -1, 0 },
        { "SOURCE",  pvs::ButtonId::ModSource, -1, 0 },
        { "DEST",    pvs::ButtonId::ModDest,   -1, 0 },
    });
    populateRow(cx + 336.0f, 342.0f, 256.0f, mh, "VOICE & OUTPUT", kIceBlue, {
        { "UNISON", pvs::ButtonId::Unison,     -1, 0 },
        { "GLIDE",  pvs::ButtonId::Glide,      -1, 0 },
        { "PAN",    pvs::ButtonId::VoicePan,   -1, 0 },
        { "PROG V", pvs::ButtonId::ProgramVol, -1, 0 },
    });

    // Row 4 (y = 426): KEY MODE (3) + ARPEGGIATOR (3) + MIDI & SYSTEM (4)
    populateRow(cx, 426.0f, 174.0f, mh, "KEY MODE", kIceBlue, {
        { "SPLIT",  pvs::ButtonId::Split,  0, 0 },
        { "DOUBLE", pvs::ButtonId::Double, 1, 0 },
        { "LINK",   pvs::ButtonId::Link,  -1, 0 },
    });
    populateRow(cx + 184.0f, 426.0f, 174.0f, mh, "ARPEGGIATOR", kAmber, {
        { "ARP ON", pvs::ButtonId::ArpOn,      7, 0 },
        { "HOLD",   pvs::ButtonId::ArpHold,    6, 0 },
        { "OPT",    pvs::ButtonId::ArpOptions, -1, 0 },
    });
    populateRow(cx + 368.0f, 426.0f, 224.0f, mh, "MIDI & SYSTEM", kTextMuted, {
        { "MIDI CH", pvs::ButtonId::MidiChannels,  -1, 0 },
        { "MIDI OP", pvs::ButtonId::MidiOptions,   -1, 0 },
        { "TUNE",    pvs::ButtonId::MasterTune,    -1, 0 },
        { "PB RNG",  pvs::ButtonId::PitchWheelRng, -1, 0 },
    });

    // RIGHT PROGRAMMER & NUMERIC KEYPAD BAY (x = 1038..1320 -> 282 px wide, y = 174..500)
    addMod(1038.0f, 174.0f, 282.0f, 326.0f, "PROGRAMMER & WAVE MEMORY", kCrimson);
    const float kx = 1048.0f, ky = 204.0f;
    const float kw = 47.6f, kh = 38.0f, kg = 6.0f;
    const pvs::ButtonId kIds[10] = {
        pvs::ButtonId::Key0, pvs::ButtonId::Key1, pvs::ButtonId::Key2, pvs::ButtonId::Key3, pvs::ButtonId::Key4,
        pvs::ButtonId::Key5, pvs::ButtonId::Key6, pvs::ButtonId::Key7, pvs::ButtonId::Key8, pvs::ButtonId::Key9
    };
    for (int d = 0; d < 10; ++d) {
        int col = d % 5;
        int row = d / 5;
        addBtn(kx + col * (kw + kg), ky + row * (kh + 7.0f), kw, kh,
               juce::String(d).toRawUTF8(), kIds[d], -1, 2);
    }

    // Memory / Bank / Wave Edit row
    const float uw = 61.0f;
    float uy = ky + 2.0f * (kh + 7.0f) + 6.0f;
    addBtn(kx + 0 * (uw + 6.0f), uy, uw, 38.0f, "CART",    pvs::ButtonId::CartInt,      5, 0);
    addBtn(kx + 1 * (uw + 6.0f), uy, uw, 38.0f, "NAME",    pvs::ButtonId::Name,        -1, 0);
    addBtn(kx + 2 * (uw + 6.0f), uy, uw, 38.0f, "COMPARE", pvs::ButtonId::CompareMix,   8, 0);
    addBtn(kx + 3 * (uw + 6.0f), uy, uw, 38.0f, "WAVE ED", pvs::ButtonId::EditWaveform, 9, 0);

    // Iconic high-contrast STORE / WRITE + ENTER pair
    float ay = uy + 46.0f;
    addBtn(kx,          ay, 128.0f, 40.0f, "STORE / WRITE", pvs::ButtonId::Store, 2, 3);
    addBtn(kx + 134.0f, ay, 128.0f, 40.0f, "ENTER",         pvs::ButtonId::Enter, -1, 4);

    // Quick Hardware Combo Macro Pills (real 68000 Enter+Key combos & Sustain Latch!)
    float my = ay + 52.0f;
    btnMacroRand_     = { kx,          my, 84.0f, 26.0f };
    btnMacroBasicMix_ = { kx + 89.0f,  my, 84.0f, 26.0f };
    btnMacroSustain_  = { kx + 178.0f, my, 84.0f, 26.0f };

    // LOWER PERFORMANCE DECK: Recessed Wheel Bay + 61-Key Synth Action Keybed
    wheelBayRect_   = { 40.0f, 514.0f, 118.0f, 186.0f };
    pitchWheelRect_ = { 54.0f, 536.0f, 38.0f, 134.0f };
    modWheelRect_   = { 106.0f, 536.0f, 38.0f, 134.0f };
    keyboardRect_   = { 170.0f, 514.0f, 1150.0f, 186.0f };
}

juce::Point<float> ProphetVsPanel::toLogical(juce::Point<float> p) const {
    float sx = static_cast<float>(kLogicalW) / std::max(1.0f, static_cast<float>(getWidth()));
    float sy = static_cast<float>(kLogicalH) / std::max(1.0f, static_cast<float>(getHeight()));
    return { p.x * sx, p.y * sy };
}

void ProphetVsPanel::paintWoodCheeks(juce::Graphics& g) const {
    auto drawCheek = [&](float x, bool isLeft) {
        juce::Rectangle<float> r(x, 0.0f, 26.0f, static_cast<float>(kLogicalH));
        // Rich American walnut wood base gradient
        juce::ColourGradient base(juce::Colour(0xFF5D341B), isLeft ? x : x + 26.0f, 0.0f,
                                  juce::Colour(0xFF2D160A), isLeft ? x + 26.0f : x, 0.0f, false);
        base.addColour(0.32, juce::Colour(0xFF703F21));
        base.addColour(0.70, juce::Colour(0xFF422311));
        g.setGradientFill(base);
        g.fillRect(r);

        // Subtle organic vertical wood grain fibers
        for (int i = 0; i < 18; ++i) {
            float gx = x + 1.5f + i * 1.35f;
            float alpha = (i % 3 == 0) ? 0.16f : 0.09f;
            g.setColour((i & 1) ? juce::Colour(0xFF1A0B04).withAlpha(alpha)
                                : juce::Colour(0xFFA66638).withAlpha(alpha * 0.7f));
            juce::Path grain;
            grain.startNewSubPath(gx, 0.0f);
            for (float gy = 40.0f; gy <= static_cast<float>(kLogicalH); gy += 40.0f) {
                float wobble = std::sin(gy * 0.013f + i * 1.1f) * 1.4f;
                grain.lineTo(gx + wobble, gy);
            }
            g.strokePath(grain, juce::PathStrokeType(1.0f));
        }

        // Studio specular edge highlight + recessed inner seam shadow
        g.setColour(juce::Colour(0x38FFCEA0));
        g.fillRect(isLeft ? x + 2.0f : x + 23.0f, 0.0f, 1.5f, static_cast<float>(kLogicalH));
        g.setColour(juce::Colour(0xB0000000));
        g.fillRect(isLeft ? x + 24.0f : x, 0.0f, 2.0f, static_cast<float>(kLogicalH));
    };

    drawCheek(0.0f, true);
    drawCheek(static_cast<float>(kLogicalW) - 26.0f, false);
}

void ProphetVsPanel::paintChassis(juce::Graphics& g) const {
    juce::Rectangle<float> body(26.0f, 0.0f, 1308.0f, static_cast<float>(kLogicalH));

    // Studio overhead-lit brushed anodized charcoal-obsidian chassis
    juce::ColourGradient bg(kChassisTop, 0.0f, 44.0f, kChassisBot, 0.0f, static_cast<float>(kLogicalH), false);
    bg.addColour(0.55, juce::Colour(0xFF191D26));
    g.setGradientFill(bg);
    g.fillRect(body);

    // Subtle horizontal brushed-metal micro-texture
    for (int y = 46; y < kLogicalH; y += 3) {
        g.setColour(((y / 3) & 1) ? juce::Colour(0x06FFFFFF) : juce::Colour(0x08000000));
        g.fillRect(26.0f, static_cast<float>(y), 1308.0f, 1.0f);
    }

    // Subtle metallic side mounting bevels along walnut seams
    g.setColour(juce::Colour(0x1CFFFFFF));
    g.fillRect(26.0f, 44.0f, 1.2f, static_cast<float>(kLogicalH - 44));
    g.fillRect(1332.8f, 44.0f, 1.2f, static_cast<float>(kLogicalH - 44));

    // Bottom beveled aluminum front lip rail
    juce::ColourGradient lip(juce::Colour(0xFF282E3A), 0.0f, 704.0f, juce::Colour(0xFF0E1015), 0.0f, 720.0f, false);
    g.setGradientFill(lip);
    g.fillRect(26.0f, 704.0f, 1308.0f, 16.0f);
    g.setColour(juce::Colour(0x28FFFFFF));
    g.fillRect(26.0f, 704.0f, 1308.0f, 1.0f);

    // 4 subtle recessed chassis hex screws in corners
    drawScrew(g, 33.0f, 52.0f, 3.6f);
    drawScrew(g, 1327.0f, 52.0f, 3.6f);
    drawScrew(g, 33.0f, 696.0f, 3.6f);
    drawScrew(g, 1327.0f, 696.0f, 3.6f);
}

void ProphetVsPanel::paintTopBar(juce::Graphics& g) const {
    juce::ColourGradient barGrad(juce::Colour(0xFF14171F), 0.0f, 0.0f, juce::Colour(0xFF0C0E13), 0.0f, 44.0f, false);
    g.setGradientFill(barGrad);
    g.fillRect(topBarRect_);

    // Iconic 1986 Sequential Prophet VS Signature Pinstripe (Electric Cyan + Crimson accent)
    g.setColour(kCyan.withAlpha(0.85f));
    g.fillRect(26.0f, 42.5f, 1308.0f, 1.5f);
    g.setColour(kCrimson.withAlpha(0.95f));
    g.fillRect(26.0f, 42.5f, 312.0f, 1.5f);

    // Vector Diamond Geometric Emblem (left of wordmark)
    const float ex = 50.0f, ey = 21.5f, er = 10.5f;
    juce::Path outerD, innerD;
    outerD.startNewSubPath(ex, ey - er);
    outerD.lineTo(ex + er, ey);
    outerD.lineTo(ex, ey + er);
    outerD.lineTo(ex - er, ey);
    outerD.closeSubPath();
    g.setColour(kCyan.withAlpha(0.22f));
    g.fillPath(outerD);
    g.setColour(kCyan);
    g.strokePath(outerD, juce::PathStrokeType(1.6f));
    g.setColour(kCrimson);
    g.fillEllipse(ex - 2.6f, ey - 2.6f, 5.2f, 5.2f);

    // Iconic Michroma Wordmark: razor-tight "PROPHET VS" + "OPENAM  |  VECTOR SYNTHESIZER"
    auto wordFont = juce::Font(juce::FontOptions(tfMichroma_).withHeight(17.5f));
    g.setFont(wordFont);
    g.setColour(kTextBright);
    g.drawText("PROPHET", 68, 5, 100, 22, juce::Justification::centredLeft);
    g.setColour(kCyan);
    g.drawText("VS", 162, 5, 44, 22, juce::Justification::centredLeft);

    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(10.0f)));
    g.setColour(kTextMuted);
    g.drawText("OPENAM  |  VECTOR SYNTHESIZER", 69, 25, 230, 13, juce::Justification::centredLeft);

    // Utility pill renderer
    auto drawPill = [&](juce::Rectangle<float> r, const juce::String& txt, juce::Colour bg,
                        juce::Colour border, juce::Colour textCol, float fontSize = 11.0f) {
        juce::ColourGradient pg(bg.brighter(0.12f), r.getX(), r.getY(),
                                bg.darker(0.14f), r.getX(), r.getBottom(), false);
        g.setGradientFill(pg);
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(border);
        g.drawRoundedRectangle(r, 4.0f, 1.0f);
        g.setColour(textCol);
        g.setFont(juce::Font(juce::FontOptions(tfArchivoSemi_).withHeight(fontSize)));
        g.drawText(txt, r, juce::Justification::centred);
    };

    // Program Browser Pill (< | 00  VECTOR 1  ▾ | >)
    drawPill(btnProgPrev_, "<", juce::Colour(0xFF202633), juce::Colour(0xFF394356), kTextBright, 13.0f);
    juce::String progLabel = juce::String::formatted("%02d  ", snap_.currentProgram)
                           + juce::String(snap_.programName).trim();
    {
        juce::ColourGradient pg(juce::Colour(0xFF152028), btnProgMenu_.getX(), btnProgMenu_.getY(),
                                juce::Colour(0xFF0E161C), btnProgMenu_.getX(), btnProgMenu_.getBottom(), false);
        g.setGradientFill(pg);
        g.fillRoundedRectangle(btnProgMenu_, 4.0f);
        g.setColour(kCyan.withAlpha(0.55f));
        g.drawRoundedRectangle(btnProgMenu_, 4.0f, 1.0f);
        g.setColour(kVfdLit);
        g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(12.5f)));
        g.drawText(progLabel, btnProgMenu_.reduced(9, 0).withTrimmedRight(16.0f), juce::Justification::centredLeft);

        // Crisp vector dropdown chevron triangle
        float cx = btnProgMenu_.getRight() - 12.0f;
        float cy = btnProgMenu_.getCentreY();
        juce::Path chev;
        chev.startNewSubPath(cx - 4.0f, cy - 2.0f);
        chev.lineTo(cx + 4.0f, cy - 2.0f);
        chev.lineTo(cx, cy + 3.0f);
        chev.closeSubPath();
        g.setColour(kCyan.withAlpha(0.85f));
        g.fillPath(chev);
    }
    drawPill(btnProgNext_, ">", juce::Colour(0xFF202633), juce::Colour(0xFF394356), kTextBright, 13.0f);

    // Live Hardware Silicon Status Badge
    juce::Rectangle<float> statusR(594.0f, 9.0f, 132.0f, 26.0f);
    g.setColour(juce::Colour(0xFF11141B));
    g.fillRoundedRectangle(statusR, 4.0f);
    g.setColour(juce::Colour(0xFF272E3C));
    g.drawRoundedRectangle(statusR, 4.0f, 1.0f);
    drawLedJewel(g, statusR.getX() + 12.0f, statusR.getCentreY(), 3.2f, snap_.romLoaded, kVfdLit);
    g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(10.0f)));
    g.setColour(snap_.romLoaded ? kTextBright : kAmber);
    g.drawText(snap_.romLoaded ? "MC68000 r1.2" : "NO ROM",
               statusR.withTrimmedLeft(22.0f), juce::Justification::centredLeft);

    // Action pills
    drawPill(btnLoadRom_,   "LOAD ROM",  juce::Colour(0xFF212734), juce::Colour(0xFF3C465A), kTextBright);
    drawPill(btnLoadSyx_,   "LOAD .SYX", juce::Colour(0xFF212734), juce::Colour(0xFF3C465A), kTextBright);
    drawPill(btnSaveSyx_,   "SAVE .SYX", juce::Colour(0xFF212734), juce::Colour(0xFF3C465A), kTextBright);
    drawPill(btnDacMode_,
             snap_.authenticDac ? "DAC: 12-BIT 31K" : "DAC: HI-FI LIN",
             snap_.authenticDac ? juce::Colour(0xFF173530) : juce::Colour(0xFF1C2C42),
             snap_.authenticDac ? kVfdGlow : kIceBlue,
             snap_.authenticDac ? kVfdLit : kIceBlue);
    drawPill(btnInitPatch_, "INIT",  juce::Colour(0xFF262B36), juce::Colour(0xFF434C5E), kTextBright);
    drawPill(btnPanic_,     "PANIC", juce::Colour(0xFF3E191D), kCrimson.withAlpha(0.8f), juce::Colour(0xFFFF9A9E));

    // Compact Stereo Output Peak Meter
    g.setColour(juce::Colour(0xFF0A0C10));
    g.fillRoundedRectangle(meterRect_, 3.0f);
    g.setColour(juce::Colour(0xFF2B3240));
    g.drawRoundedRectangle(meterRect_, 3.0f, 1.0f);
    auto drawBar = [&](float y, float pk) {
        float norm = std::clamp(std::sqrt(pk) * 1.15f, 0.0f, 1.0f);
        float bw = (meterRect_.getWidth() - 8.0f) * norm;
        g.setColour(juce::Colour(0xFF19202B));
        g.fillRoundedRectangle(meterRect_.getX() + 4.0f, y, meterRect_.getWidth() - 8.0f, 6.0f, 2.0f);
        if (bw > 1.0f) {
            juce::ColourGradient mg(kVfdLit, meterRect_.getX() + 4.0f, y,
                                    kAmber, meterRect_.getRight() - 4.0f, y, false);
            g.setGradientFill(mg);
            g.fillRoundedRectangle(meterRect_.getX() + 4.0f, y, bw, 6.0f, 2.0f);
        }
    };
    drawBar(meterRect_.getY() + 5.0f, snap_.peakL);
    drawBar(meterRect_.getY() + 14.5f, snap_.peakR);
}

void ProphetVsPanel::paintVectorStage(juce::Graphics& g) const {
    // Outer recessed brushed module panel
    juce::ColourGradient panelBg(juce::Colour(0xFF181C24), vectorPanelRect_.getX(), vectorPanelRect_.getY(),
                                 juce::Colour(0xFF12151C), vectorPanelRect_.getX(), vectorPanelRect_.getBottom(), false);
    g.setGradientFill(panelBg);
    g.fillRoundedRectangle(vectorPanelRect_, 7.0f);
    g.setColour(kModuleBorder);
    g.drawRoundedRectangle(vectorPanelRect_, 7.0f, 1.1f);

    // Module Header Bar with cyan signature pinstripe
    g.setColour(kCyan);
    g.fillRoundedRectangle(vectorPanelRect_.getX() + 12.0f, vectorPanelRect_.getY() + 9.0f, 3.0f, 12.0f, 1.5f);
    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(12.0f)));
    g.setColour(kTextBright);
    g.drawText("VECTOR MIXER  |  4x I-625 12-BIT",
               vectorPanelRect_.getX() + 20.0f, vectorPanelRect_.getY() + 7.0f, 260.0f, 16.0f,
               juce::Justification::centredLeft);

    // === 2D VECTOR JOYSTICK ARENA ===
    juce::ColourGradient wellGrad(juce::Colour(0xFF0A0E14), joyRect_.getCentreX(), joyRect_.getCentreY(),
                                  juce::Colour(0xFF05070B), joyRect_.getX(), joyRect_.getY(), true);
    g.setGradientFill(wellGrad);
    g.fillRoundedRectangle(joyRect_, 8.0f);
    g.setColour(juce::Colour(0xFF283446));
    g.drawRoundedRectangle(joyRect_, 8.0f, 1.4f);

    const auto jc = joyRect_.getCentre();
    const float jr = joyRect_.getWidth() * 0.375f;

    // Subtle radial coordinate grid + concentric intensity diamonds (25%, 50%, 75%, 100%)
    for (int ring = 1; ring <= 4; ++ring) {
        float rr = jr * (ring * 0.25f);
        juce::Path d;
        d.startNewSubPath(jc.x, jc.y - rr);
        d.lineTo(jc.x + rr, jc.y);
        d.lineTo(jc.x, jc.y + rr);
        d.lineTo(jc.x - rr, jc.y);
        d.closeSubPath();
        g.setColour(ring == 4 ? kCyan.withAlpha(0.50f) : kCyan.withAlpha(0.14f));
        g.strokePath(d, juce::PathStrokeType(ring == 4 ? 1.5f : 0.9f));
    }
    // Crosshair axes
    g.setColour(kCyan.withAlpha(0.20f));
    g.drawLine(jc.x - jr, jc.y, jc.x + jr, jc.y, 1.0f);
    g.drawLine(jc.x, jc.y - jr, jc.x, jc.y + jr, 1.0f);

    // Live 5-Stage Mix Envelope Vector Trajectory (P0 -> P1 -> P2 -> P3 -> P4)
    // Mapped strictly inside the Prophet VS L1 diamond (|x| + |y| <= 1) matching $0B4E!
    {
        auto mapEnvPt = [&](int pt) -> juce::Point<float> {
            float ex = snap_.mixEnvX[pt];
            float ey = snap_.mixEnvY[pt];
            float l1 = std::abs(ex) + std::abs(ey);
            if (l1 > 1.0f) { ex /= l1; ey /= l1; }
            return { jc.x + ex * (jr * 0.92f), jc.y - ey * (jr * 0.92f) };
        };
        juce::Path envPath;
        for (int pt = 0; pt < 5; ++pt) {
            auto p = mapEnvPt(pt);
            if (pt == 0) envPath.startNewSubPath(p.x, p.y);
            else         envPath.lineTo(p.x, p.y);
        }
        float dashes[2] = { 4.0f, 3.0f };
        juce::Path dashed;
        juce::PathStrokeType(1.3f).createDashedStroke(dashed, envPath, dashes, 2);
        g.setColour(kAmber.withAlpha(0.68f));
        g.fillPath(dashed);

        for (int pt = 0; pt < 5; ++pt) {
            auto p = mapEnvPt(pt);
            g.setColour(kAmber.withAlpha(0.28f));
            g.fillEllipse(p.x - 5.0f, p.y - 5.0f, 10.0f, 10.0f);
            g.setColour(kAmber);
            g.fillEllipse(p.x - 2.6f, p.y - 2.6f, 5.2f, 5.2f);
        }
    }

    // Live Animated Active-Voice Vector Cloud (computed directly from live CEM5510 gains!)
    std::array<float, 4> avgMix{};
    int activeCnt = 0;
    for (int v = 0; v < 8; ++v) {
        if ((snap_.activeVoiceMask & (1u << v)) == 0) continue;
        float gA = snap_.voiceMix[v][0];
        float gB = snap_.voiceMix[v][1];
        float gC = snap_.voiceMix[v][2];
        float gD = snap_.voiceMix[v][3];
        avgMix[0] += gA; avgMix[1] += gB; avgMix[2] += gC; avgMix[3] += gD;
        ++activeCnt;

        // Diamond coordinate from A(Left), B(Top), C(Right), D(Bottom)
        float vx = jc.x + (gC - gA) * jr;
        float vy = jc.y - (gB - gD) * jr;
        g.setColour(kVfdLit.withAlpha(0.28f));
        g.fillEllipse(vx - 8.5f, vy - 8.5f, 17.0f, 17.0f);
        g.setColour(kVfdLit);
        g.fillEllipse(vx - 3.5f, vy - 3.5f, 7.0f, 7.0f);
    }
    if (activeCnt > 0) {
        for (int o = 0; o < 4; ++o) avgMix[o] /= static_cast<float>(activeCnt);
    } else {
        // Fallback preview from joystick position when idle
        for (int o = 0; o < 4; ++o) avgMix[o] = snap_.voiceMix[0][o];
    }

    // Glowing Corner Oscillator Labels: A (Left), B (Top), C (Right), D (Bottom)
    const struct { const char* lbl; float x; float y; float mix; } corners[4] = {
        { "A", joyRect_.getX() + 18.0f,      jc.y,                          avgMix[0] },
        { "B", jc.x,                         joyRect_.getY() + 17.0f,       avgMix[1] },
        { "C", joyRect_.getRight() - 18.0f,  jc.y,                          avgMix[2] },
        { "D", jc.x,                         joyRect_.getBottom() - 17.0f,  avgMix[3] },
    };
    g.setFont(juce::Font(juce::FontOptions(tfMichroma_).withHeight(12.5f)));
    for (int i = 0; i < 4; ++i) {
        float glow = std::clamp(corners[i].mix * 1.4f, 0.15f, 1.0f);
        juce::Colour col = kTextMuted.interpolatedWith(kCyan, glow);
        if (glow > 0.35f) {
            g.setColour(kCyan.withAlpha(glow * 0.28f));
            g.fillEllipse(corners[i].x - 12.0f, corners[i].y - 12.0f, 24.0f, 24.0f);
        }
        g.setColour(col);
        g.drawText(corners[i].lbl,
                   juce::Rectangle<float>(corners[i].x - 14.0f, corners[i].y - 10.0f, 28.0f, 20.0f),
                   juce::Justification::centred);
    }

    // === 3D SCULPTED HARDWARE VECTOR JOYSTICK ===
    // Center rubber gimbal boot ring
    g.setColour(juce::Colour(0xFF141820));
    g.fillEllipse(jc.x - 18.0f, jc.y - 18.0f, 36.0f, 36.0f);
    g.setColour(juce::Colour(0xFF283142));
    g.drawEllipse(jc.x - 18.0f, jc.y - 18.0f, 36.0f, 36.0f, 1.2f);

    float jpx = jc.x + snap_.joyX * jr;
    float jpy = jc.y - snap_.joyY * jr;

    // Metallic shaft connecting gimbal center to thumb cap
    g.setColour(juce::Colour(0xAA000000));
    g.drawLine(jc.x + 2.0f, jc.y + 4.0f, jpx + 3.0f, jpy + 5.0f, 6.5f);
    g.setColour(juce::Colour(0xFF7B8596));
    g.drawLine(jc.x, jc.y, jpx, jpy, 5.0f);
    g.setColour(juce::Colour(0x80FFFFFF));
    g.drawLine(jc.x - 1.0f, jc.y - 1.0f, jpx - 1.0f, jpy - 1.0f, 1.5f);

    // Joystick cap cast shadow
    g.setColour(juce::Colour(0x99000000));
    g.fillEllipse(jpx - 16.0f + 3.0f, jpy - 16.0f + 5.0f, 32.0f, 32.0f);

    // Outer machined brushed aluminum collar
    juce::ColourGradient collar(juce::Colour(0xFF6B7485), jpx - 14.0f, jpy - 14.0f,
                                juce::Colour(0xFF1C2029), jpx + 14.0f, jpy + 14.0f, false);
    g.setGradientFill(collar);
    g.fillEllipse(jpx - 16.0f, jpy - 16.0f, 32.0f, 32.0f);
    g.setColour(juce::Colour(0x50FFFFFF));
    g.drawEllipse(jpx - 16.0f, jpy - 16.0f, 32.0f, 32.0f, 1.0f);

    // Inner concave crimson-anodized Sequential thumb dome
    juce::ColourGradient dome(juce::Colour(0xFFFF5A62), jpx - 5.0f, jpy - 6.0f,
                              juce::Colour(0xFF7A141B), jpx + 10.0f, jpy + 10.0f, true);
    g.setGradientFill(dome);
    g.fillEllipse(jpx - 11.5f, jpy - 11.5f, 23.0f, 23.0f);
    g.setColour(juce::Colour(0x55FFFFFF));
    g.fillEllipse(jpx - 5.5f, jpy - 6.5f, 6.5f, 4.0f);

    // === 4 LIVE CORNER 12-BIT WAVEFORM TILES (OSC A, B, C, D) ===
    static constexpr const char* kOscNames[4] = { "A", "B", "C", "D" };
    for (int o = 0; o < 4; ++o) {
        const auto& tr = waveTileRects_[o];
        float gain = std::clamp(avgMix[o], 0.0f, 1.0f);

        g.setColour(juce::Colour(0xFF0A0E14));
        g.fillRoundedRectangle(tr, 4.0f);
        g.setColour(kModuleBorder.interpolatedWith(kCyan, gain * 0.75f));
        g.drawRoundedRectangle(tr, 4.0f, 1.0f);

        // Header: "A  W33"
        g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(10.0f)));
        g.setColour(kCyan);
        g.drawText(kOscNames[o], tr.getX() + 5.0f, tr.getY() + 2.0f, 14.0f, 12.0f, juce::Justification::centredLeft);
        g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(9.5f)));
        g.setColour(kTextMuted);
        juce::String wStr = (snap_.oscWave[o] == 127) ? "NOIS" : juce::String::formatted("W%03d", snap_.oscWave[o]);
        g.drawText(wStr, tr.getX() + 18.0f, tr.getY() + 2.0f, tr.getWidth() - 22.0f, 12.0f, juce::Justification::centredRight);

        // Live 128-sample 12-bit waveform trace from 68000 Wave ROM / User RAM!
        juce::Rectangle<float> wr(tr.getX() + 4.0f, tr.getY() + 15.0f, tr.getWidth() - 8.0f, 30.0f);
        g.setColour(juce::Colour(0x18FFFFFF));
        g.drawHorizontalLine(static_cast<int>(wr.getCentreY()), wr.getX(), wr.getRight());
        juce::Path wp;
        for (int k = 0; k < 128; k += 2) {
            float x = wr.getX() + wr.getWidth() * (k / 126.0f);
            float y = wr.getCentreY() - snap_.cornerWaves[o][k] * (wr.getHeight() * 0.44f);
            if (k == 0) wp.startNewSubPath(x, y);
            else        wp.lineTo(x, y);
        }
        juce::Colour waveCol = kCyan.withAlpha(0.45f + 0.55f * gain);
        g.setColour(waveCol.withAlpha(0.25f));
        g.strokePath(wp, juce::PathStrokeType(3.0f));
        g.setColour(waveCol);
        g.strokePath(wp, juce::PathStrokeType(1.3f));

        // Bottom CEM5510 live gain meter bar
        float barY = tr.getBottom() - 7.0f;
        g.setColour(juce::Colour(0xFF17202C));
        g.fillRoundedRectangle(tr.getX() + 4.0f, barY, tr.getWidth() - 8.0f, 3.5f, 1.5f);
        g.setColour(kVfdLit);
        g.fillRoundedRectangle(tr.getX() + 4.0f, barY, (tr.getWidth() - 8.0f) * gain, 3.5f, 1.5f);
    }

    // === CEM3379 ANALOG FILTER & SYNTHESIS SUMMARY STRIP ===
    g.setColour(juce::Colour(0xFF0C1017));
    g.fillRoundedRectangle(filterStripRect_, 5.0f);
    g.setColour(juce::Colour(0xFF283242));
    g.drawRoundedRectangle(filterStripRect_, 5.0f, 1.0f);

    // Live 24 dB/oct CEM3379 frequency response curve plot on left side of strip
    juce::Rectangle<float> fr(filterStripRect_.getX() + 8.0f, filterStripRect_.getY() + 8.0f, 118.0f, 44.0f);
    g.setColour(juce::Colour(0xFF070A0F));
    g.fillRoundedRectangle(fr, 3.0f);
    {
        float cutNorm = std::clamp(snap_.cutoff / 99.0f, 0.02f, 0.98f);
        float resNorm = std::clamp(snap_.resonance / 99.0f, 0.0f, 1.0f);
        juce::Path fp, fillP;
        const int steps = 48;
        for (int i = 0; i <= steps; ++i) {
            float u = i / static_cast<float>(steps);
            float fRatio = std::pow(2.0f, (u - cutNorm) * 7.5f);
            float q = 0.707f + resNorm * 5.2f;
            float mag = 1.0f / std::sqrt(std::pow(1.0f - fRatio * fRatio, 2.0f) + std::pow(fRatio / q, 2.0f));
            // 4-pole rolloff above cutoff
            if (fRatio > 1.0f) mag /= (1.0f + (fRatio - 1.0f) * (fRatio - 1.0f) * 1.4f);
            float db = std::clamp(20.0f * std::log10(std::max(mag, 0.01f)), -28.0f, 14.0f);
            float yNorm = (db + 28.0f) / 42.0f;
            float x = fr.getX() + 3.0f + (fr.getWidth() - 6.0f) * u;
            float y = fr.getBottom() - 3.0f - (fr.getHeight() - 6.0f) * yNorm;
            if (i == 0) {
                fp.startNewSubPath(x, y);
                fillP.startNewSubPath(x, fr.getBottom() - 2.0f);
                fillP.lineTo(x, y);
            } else {
                fp.lineTo(x, y);
                fillP.lineTo(x, y);
            }
        }
        fillP.lineTo(fr.getRight() - 3.0f, fr.getBottom() - 2.0f);
        fillP.closeSubPath();
        g.setColour(kAmber.withAlpha(0.18f));
        g.fillPath(fillP);
        g.setColour(kAmber);
        g.strokePath(fp, juce::PathStrokeType(1.6f));
    }

    // Live numeric telemetry readouts beside filter curve
    auto drawStat = [&](float x, float y, const char* k, const juce::String& v, juce::Colour col) {
        g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.5f)));
        g.setColour(kTextMuted);
        g.drawText(k, juce::Rectangle<float>(x, y, 52.0f, 11.0f), juce::Justification::centredLeft);
        g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(12.5f)));
        g.setColour(col);
        g.drawText(v, juce::Rectangle<float>(x, y + 11.0f, 52.0f, 15.0f), juce::Justification::centredLeft);
    };
    float sx = filterStripRect_.getX() + 136.0f;
    float sy0 = filterStripRect_.getY() + 6.0f;
    float sy1 = filterStripRect_.getY() + 31.0f;
    drawStat(sx + 0.0f,   sy0, "CUTOFF",  juce::String::formatted("%02d", snap_.cutoff), kAmber);
    drawStat(sx + 56.0f,  sy0, "RESON",   juce::String::formatted("%02d", snap_.resonance), kAmber);
    drawStat(sx + 112.0f, sy0, "FIL ENV", juce::String::formatted("%02d", snap_.filterEnvAmt), kAmber);
    drawStat(sx + 168.0f, sy0, "CHORUS",
             (snap_.ledChorusL && snap_.ledChorusR) ? "L+R" : (snap_.ledChorusL ? "LEFT" : (snap_.ledChorusR ? "RGHT" : "OFF")),
             kVfdLit);
    drawStat(sx + 0.0f,   sy1, "LFO 1",   juce::String::formatted("%02d", snap_.lfo1Rate), kIceBlue);
    drawStat(sx + 56.0f,  sy1, "LFO 2",   juce::String::formatted("%02d", snap_.lfo2Rate), kIceBlue);
    drawStat(sx + 112.0f, sy1, "UNISON",  snap_.unisonDetune > 0 ? juce::String::formatted("D%d", snap_.unisonDetune) : "OFF", kCyan);
    drawStat(sx + 168.0f, sy1, "MODE",    snap_.kbMode == 0 ? "SNGL" : (snap_.kbMode == 1 ? "SPLT" : "DUBL"), kCyan);
}

void ProphetVsPanel::paintDataFaderAndKnobs(juce::Graphics& g) const {
    // === MACHINED DATA ENTRY LINEAR FADER ===
    const auto r = dataSliderRect_;
    const float cx = r.getCentreX();

    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(10.0f)));
    g.setColour(kTextMuted);
    g.drawText("DATA ENTRY", r.getX() - 4.0f, r.getY() - 15.0f, r.getWidth() + 8.0f, 13.0f, juce::Justification::centred);

    // Calibrated tick marks (0, 25, 50, 75, 99)
    float trackTop = r.getY() + 14.0f;
    float trackBot = r.getBottom() - 14.0f;
    float trackH = trackBot - trackTop;
    for (int i = 0; i <= 10; ++i) {
        float ty = trackBot - trackH * (i / 10.0f);
        bool major = (i % 5 == 0);
        float len = major ? 9.0f : 5.0f;
        g.setColour(major ? kCyan.withAlpha(0.65f) : juce::Colour(0xFF424B5C));
        g.drawLine(cx - 10.0f - len, ty, cx - 10.0f, ty, major ? 1.3f : 0.9f);
        g.drawLine(cx + 10.0f, ty, cx + 10.0f + len, ty, major ? 1.3f : 0.9f);
    }

    // Recessed dark fader dust slot
    juce::Rectangle<float> slot(cx - 4.0f, trackTop - 3.0f, 8.0f, trackH + 6.0f);
    g.setColour(juce::Colour(0xFF06080B));
    g.fillRoundedRectangle(slot, 3.0f);
    g.setColour(juce::Colour(0xFF2B3342));
    g.drawRoundedRectangle(slot, 3.0f, 1.0f);

    // Subtle illuminated cyan fill from bottom to fader cap
    float capY = trackBot - snap_.dataSlider * trackH;
    if (trackBot - capY > 2.0f) {
        g.setColour(kCyan.withAlpha(0.55f));
        g.fillRoundedRectangle(cx - 1.8f, capY, 3.6f, trackBot - capY, 1.5f);
    }

    // 3D Sculpted Concave Brushed Aluminum Fader Cap
    juce::Rectangle<float> cap(cx - 17.0f, capY - 12.0f, 34.0f, 24.0f);
    g.setColour(juce::Colour(0x99000000));
    g.fillRoundedRectangle(cap.translated(2.0f, 4.0f), 3.0f);

    juce::ColourGradient capGrad(juce::Colour(0xFF7B8596), cap.getX(), cap.getY(),
                                 juce::Colour(0xFF282E3A), cap.getX(), cap.getBottom(), false);
    capGrad.addColour(0.45, juce::Colour(0xFF1A1E27)); // concave center dip!
    capGrad.addColour(0.55, juce::Colour(0xFF475060));
    g.setGradientFill(capGrad);
    g.fillRoundedRectangle(cap, 3.0f);
    g.setColour(juce::Colour(0x45FFFFFF));
    g.drawRoundedRectangle(cap, 3.0f, 0.9f);

    // Signature Sequential Crimson hairline center indicator
    g.setColour(kCrimson);
    g.fillRect(cap.getX() + 3.0f, capY - 1.1f, cap.getWidth() - 6.0f, 2.2f);

    // === MASTER VOLUME & STEREO BALANCE KNURLED KNOBS ===
    auto lblFont = juce::Font(juce::FontOptions(tfArchivo_).withHeight(10.0f));
    drawKnurledKnob(g, masterVolRect_, snap_.masterVol, false, kCyan, lblFont, "VOLUME");
    drawKnurledKnob(g, stereoBalRect_, (snap_.stereoBal + 1.0f) * 0.5f, true, kIceBlue, lblFont, "BALANCE");
}

void ProphetVsPanel::paintDisplayBridge(juce::Graphics& g) const {
    // Unified recessed dark anodized bezel + smoked glass panoramic bridge
    g.setColour(juce::Colour(0xFF0A0C11));
    g.fillRoundedRectangle(bridgeRect_, 8.0f);
    g.setColour(juce::Colour(0xFF343E52));
    g.drawRoundedRectangle(bridgeRect_, 8.0f, 1.4f);
    g.setColour(juce::Colour(0x16FFFFFF));
    g.drawRoundedRectangle(bridgeRect_.reduced(1.5f), 7.0f, 0.8f);

    // === 1. TRUE 5x7 DOT-MATRIX HD44780 BACKLIT VFD/LCD ===
    juce::ColourGradient lcdBg(juce::Colour(0xFF08221D), lcdRect_.getCentreX(), lcdRect_.getCentreY(),
                               juce::Colour(0xFF041310), lcdRect_.getX(), lcdRect_.getY(), true);
    g.setGradientFill(lcdBg);
    g.fillRoundedRectangle(lcdRect_, 5.0f);
    g.setColour(juce::Colour(0xFF1F4E45));
    g.drawRoundedRectangle(lcdRect_, 5.0f, 1.2f);

    // Pixel matrix cell metrics (16 cols x 2 rows of 5x7 dot-matrix cells)
    const float padX = 14.0f, padY = 10.0f;
    const float cellW = (lcdRect_.getWidth() - padX * 2.0f) / 16.0f;
    const float cellH = (lcdRect_.getHeight() - padY * 2.0f - 8.0f) * 0.5f;
    const float dotPitchX = (cellW - 3.6f) / 5.0f;
    const float dotPitchY = (cellH - 1.0f) / 7.0f;
    const float dotSize = std::min(dotPitchX, dotPitchY) * 0.78f;

    for (int row = 0; row < 2; ++row) {
        const auto& line = (row == 0) ? snap_.lcdLine0 : snap_.lcdLine1;
        float ry = lcdRect_.getY() + padY + row * (cellH + 8.0f);
        for (int col = 0; col < 16; ++col) {
            float cx = lcdRect_.getX() + padX + col * cellW;
            const uint8_t* glyph = hd44780Glyph5x7(line[col], snap_.lcdCgram);
            bool isCursor = snap_.lcdCursorOn && snap_.lcdCursorRow == row && snap_.lcdCursorCol == col;

            for (int py = 0; py < 7; ++py) {
                uint8_t bits = glyph[py];
                for (int px = 0; px < 5; ++px) {
                    bool lit = ((bits >> (4 - px)) & 1u) != 0;
                    float dx = cx + px * dotPitchX;
                    float dy = ry + py * dotPitchY;
                    if (lit) {
                        g.setColour(kVfdGlow.withAlpha(0.32f));
                        g.fillEllipse(dx - 1.2f, dy - 1.2f, dotSize + 2.4f, dotSize + 2.4f);
                        g.setColour(kVfdLit);
                        g.fillRoundedRectangle(dx, dy, dotSize, dotSize, 0.7f);
                    } else {
                        g.setColour(kVfdGhost);
                        g.fillRoundedRectangle(dx, dy, dotSize, dotSize, 0.5f);
                    }
                }
            }
            if (isCursor) {
                g.setColour(kVfdLit.withAlpha(0.85f));
                g.fillRect(cx, ry + 7.0f * dotPitchY + 1.0f, 5.0f * dotPitchX - 1.0f, 2.0f);
            }
        }
    }

    // === 2. SCULPTED RUBY 2-DIGIT 7-SEGMENT PROGRAM CAVITY ===
    juce::ColourGradient segBg(juce::Colour(0xFF18080A), segRect_.getCentreX(), segRect_.getCentreY(),
                               juce::Colour(0xFF0A0405), segRect_.getX(), segRect_.getY(), true);
    g.setGradientFill(segBg);
    g.fillRoundedRectangle(segRect_, 5.0f);
    g.setColour(juce::Colour(0xFF471B20));
    g.drawRoundedRectangle(segRect_, 5.0f, 1.2f);

    drawBeveledSevenSeg(g, { segRect_.getX() + 14.0f, segRect_.getY() + 18.0f, 30.0f, 54.0f },
                        snap_.segLeft, juce::Colour(0xFFFF2F3C), juce::Colour(0xFF280D10));
    drawBeveledSevenSeg(g, { segRect_.getX() + 52.0f, segRect_.getY() + 18.0f, 30.0f, 54.0f },
                        snap_.segRight, juce::Colour(0xFFFF2F3C), juce::Colour(0xFF280D10));

    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.0f)));
    g.setColour(juce::Colour(0xFFB56B70));
    g.drawText("PROGRAM", segRect_.getX() + 8.0f, segRect_.getY() + 3.0f, 56.0f, 11.0f, juce::Justification::centredLeft);
    drawLedJewel(g, segRect_.getRight() - 12.0f, segRect_.getY() + 9.0f, 2.6f, snap_.ledMidi, kCrimson);

    // === 3. REAL-TIME GLOWING OSCILLOSCOPE ===
    g.setColour(juce::Colour(0xFF060B10));
    g.fillRoundedRectangle(scopeRect_, 5.0f);
    g.setColour(juce::Colour(0xFF1D3240));
    g.drawRoundedRectangle(scopeRect_, 5.0f, 1.1f);

    // Graticule grid
    g.setColour(kCyan.withAlpha(0.10f));
    for (int i = 1; i < 4; ++i) {
        g.drawHorizontalLine(static_cast<int>(scopeRect_.getY() + scopeRect_.getHeight() * (i * 0.25f)),
                             scopeRect_.getX() + 2.0f, scopeRect_.getRight() - 2.0f);
    }
    for (int i = 1; i < 6; ++i) {
        g.drawVerticalLine(static_cast<int>(scopeRect_.getX() + scopeRect_.getWidth() * (i / 6.0f)),
                           scopeRect_.getY() + 2.0f, scopeRect_.getBottom() - 2.0f);
    }

    {
        juce::Path sp;
        for (int i = 0; i < 160; ++i) {
            int idx = (snap_.scopePos - 160 + i) & 255;
            float x = scopeRect_.getX() + 5.0f + (scopeRect_.getWidth() - 10.0f) * (i / 159.0f);
            float y = scopeRect_.getCentreY() - std::clamp(snap_.scope[idx] * 1.45f, -0.95f, 0.95f) * (scopeRect_.getHeight() * 0.42f);
            if (i == 0) sp.startNewSubPath(x, y);
            else        sp.lineTo(x, y);
        }
        g.setColour(kCyan.withAlpha(0.28f));
        g.strokePath(sp, juce::PathStrokeType(4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(kVfdLit);
        g.strokePath(sp, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.0f)));
    g.setColour(kTextMuted.withAlpha(0.8f));
    g.drawText("AUDIO OUT", scopeRect_.getX() + 6.0f, scopeRect_.getY() + 3.0f, 70.0f, 11.0f, juce::Justification::centredLeft);

    // === 4. LIVE 8-VOICE CEM3379 ACTIVITY & PAN MATRIX ===
    g.setColour(juce::Colour(0xFF060B10));
    g.fillRoundedRectangle(voiceBarRect_, 5.0f);
    g.setColour(juce::Colour(0xFF1D3240));
    g.drawRoundedRectangle(voiceBarRect_, 5.0f, 1.1f);
    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.0f)));
    g.setColour(kTextMuted.withAlpha(0.8f));
    g.drawText("8x CEM3379 VOICES", voiceBarRect_.getX() + 6.0f, voiceBarRect_.getY() + 3.0f, 130.0f, 11.0f, juce::Justification::centredLeft);

    for (int v = 0; v < 8; ++v) {
        float vx = voiceBarRect_.getX() + 8.0f + v * 16.5f;
        float barTop = voiceBarRect_.getY() + 20.0f;
        float barH = voiceBarRect_.getHeight() - 34.0f;
        bool active = (snap_.activeVoiceMask & (1u << v)) != 0;

        // Stereo pan micro-dot above each voice meter
        float panX = vx + 1.5f + snap_.voicePan[v] * 8.0f;
        g.setColour(active ? kAmber : juce::Colour(0xFF283444));
        g.fillEllipse(panX - 1.5f, voiceBarRect_.getY() + 15.0f, 3.0f, 3.0f);

        // Background track
        g.setColour(juce::Colour(0xFF131B26));
        g.fillRoundedRectangle(vx, barTop, 11.0f, barH, 2.0f);

        // Live level fill (tinted Cyan -> Warm Amber based on voice's live CEM3379 Cutoff CV!)
        float lvl = std::clamp(snap_.voiceLevel[v] * 2.5f, 0.0f, 1.0f);
        float fh = lvl * barH;
        if (fh > 1.5f) {
            juce::Colour vc = kCyan.interpolatedWith(kVfdLit, std::clamp(snap_.voiceCutoff[v], 0.0f, 1.0f));
            g.setColour(vc.withAlpha(0.28f));
            g.fillRoundedRectangle(vx - 1.0f, barTop + barH - fh - 1.0f, 13.0f, fh + 2.0f, 2.5f);
            g.setColour(vc);
            g.fillRoundedRectangle(vx, barTop + barH - fh, 11.0f, fh, 2.0f);
        }

        g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(8.5f)));
        g.setColour(active ? kTextBright : juce::Colour(0xFF4B5566));
        g.drawText(juce::String(v + 1), juce::Rectangle<float>(vx - 1.0f, voiceBarRect_.getBottom() - 12.0f, 13.0f, 10.0f),
                   juce::Justification::centred);
    }

    // Subtle smoked-glass diagonal reflection overlay across entire display bridge
    juce::Path gloss;
    gloss.startNewSubPath(bridgeRect_.getX() + 8.0f, bridgeRect_.getY() + 2.0f);
    gloss.lineTo(bridgeRect_.getX() + 480.0f, bridgeRect_.getY() + 2.0f);
    gloss.lineTo(bridgeRect_.getX() + 360.0f, bridgeRect_.getY() + 42.0f);
    gloss.lineTo(bridgeRect_.getX() + 8.0f, bridgeRect_.getY() + 42.0f);
    gloss.closeSubPath();
    juce::ColourGradient gl(juce::Colour(0x10FFFFFF), bridgeRect_.getX(), bridgeRect_.getY(),
                            juce::Colour(0x00FFFFFF), bridgeRect_.getX(), bridgeRect_.getY() + 42.0f, false);
    g.setGradientFill(gl);
    g.fillPath(gloss);
}

void ProphetVsPanel::paintModulesAndButtons(juce::Graphics& g) const {
    // Draw architectural module housings with silkscreen headers
    for (const auto& m : modules_) {
        juce::ColourGradient mg(juce::Colour(0xFF1A1F28), m.rect.getX(), m.rect.getY(),
                                juce::Colour(0xFF13171F), m.rect.getX(), m.rect.getBottom(), false);
        g.setGradientFill(mg);
        g.fillRoundedRectangle(m.rect, 6.0f);
        g.setColour(kModuleBorder);
        g.drawRoundedRectangle(m.rect, 6.0f, 1.0f);

        // Colored accent bar + crisp condensed section title
        g.setColour(m.accent);
        g.fillRoundedRectangle(m.rect.getX() + 9.0f, m.rect.getY() + 8.0f, 3.0f, 11.0f, 1.2f);
        g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(11.0f)));
        g.setColour(m.accent.interpolatedWith(kTextBright, 0.55f));
        g.drawText(m.title, m.rect.getX() + 16.0f, m.rect.getY() + 6.0f, m.rect.getWidth() - 24.0f, 15.0f,
                   juce::Justification::centredLeft);

        // Hairline divider beneath section title
        g.setColour(m.accent.withAlpha(0.22f));
        g.fillRect(m.rect.getX() + 9.0f, m.rect.getY() + 23.0f, m.rect.getWidth() - 18.0f, 0.8f);
    }

    // Live hardware LEDs driven 100% by 68000 latch $E500
    const bool leds[10] = {
        snap_.ledSplit, snap_.ledDouble, snap_.ledWrite, snap_.ledChorusL, snap_.ledChorusR,
        snap_.ledCart, snap_.ledArpHold, snap_.ledArpOn, snap_.ledCompare, snap_.ledWaveform
    };

    // Draw all 46 3D sculpted hardware pushbuttons
    for (size_t i = 0; i < buttons_.size(); ++i) {
        const auto& b = buttons_[i];
        const bool pressed = (static_cast<int>(i) == pressedBtnIdx_);
        const bool hovered = (static_cast<int>(i) == hoveredBtnIdx_);
        const bool ledOn   = (b.ledIdx >= 0 && b.ledIdx < 10) ? leds[b.ledIdx] : false;

        juce::Rectangle<float> r = pressed ? b.rect.translated(0.0f, 1.2f) : b.rect;

        // Recessed button well shadow
        g.setColour(juce::Colour(0xAA06070A));
        g.fillRoundedRectangle(b.rect.expanded(0.8f).translated(0.0f, 1.5f), 4.5f);

        juce::Colour topC(0xFF2E3442), botC(0xFF1E232E), borderC(0xFF424B5E), txtC(kTextBright);
        if (b.style == 1) { // Filter amber-tinted graphite cap
            topC = juce::Colour(0xFF34322E); botC = juce::Colour(0xFF211F1C); borderC = kAmber.withAlpha(0.55f);
        } else if (b.style == 2) { // Sculpted numeric keypad keycap
            topC = juce::Colour(0xFF343B4B); botC = juce::Colour(0xFF222834); borderC = juce::Colour(0xFF505B72);
        } else if (b.style == 3) { // STORE / WRITE deep Sequential Crimson keycap
            topC = juce::Colour(0xFF6A2128); botC = juce::Colour(0xFF401216); borderC = kCrimson.withAlpha(0.85f);
        } else if (b.style == 4) { // ENTER electric cyan-slate keycap
            topC = juce::Colour(0xFF1A4B5A); botC = juce::Colour(0xFF10303B); borderC = kCyan.withAlpha(0.85f);
        }
        if (ledOn) {
            juce::Colour activeEdge = (b.ledIdx == 3 || b.ledIdx == 4) ? kVfdLit
                                    : (b.ledIdx == 6 || b.ledIdx == 7) ? kAmber
                                    : kCrimson;
            borderC = activeEdge.withAlpha(0.82f);
            topC = topC.brighter(0.10f);
        }
        if (hovered) { topC = topC.brighter(0.14f); borderC = borderC.brighter(0.25f); }
        if (pressed) { topC = botC.darker(0.15f); }

        juce::ColourGradient capG(topC, r.getX(), r.getY(), botC, r.getX(), r.getBottom(), false);
        g.setGradientFill(capG);
        g.fillRoundedRectangle(r, 4.0f);

        // Specular top edge highlight for tactile 3D molded-plastic realism
        g.setColour(juce::Colour(pressed ? 0x10FFFFFF : 0x26FFFFFF));
        g.fillRect(r.getX() + 3.0f, r.getY() + 1.0f, r.getWidth() - 6.0f, 1.2f);
        g.setColour(borderC);
        g.drawRoundedRectangle(r, 4.0f, 0.95f);

        // Hardware LED jewel dome (top-center or top-right of cap)
        float textYOff = 0.0f;
        if (b.ledIdx >= 0 && b.ledIdx < 10) {
            juce::Colour ledCol = (b.ledIdx == 3 || b.ledIdx == 4) ? kVfdLit
                                : (b.ledIdx == 6 || b.ledIdx == 7) ? kAmber
                                : kCrimson;
            drawLedJewel(g, r.getCentreX(), r.getY() + 7.5f, 2.7f, ledOn, ledCol);
            textYOff = 5.5f;
        }

        // Crisp label
        if (b.style == 2) {
            g.setFont(juce::Font(juce::FontOptions(tfJostSemi_).withHeight(15.5f)));
        } else {
            g.setFont(juce::Font(juce::FontOptions(tfArchivoSemi_).withHeight(10.5f)));
        }
        g.setColour(txtC);
        g.drawText(b.label, r.withTrimmedTop(textYOff), juce::Justification::centred);
    }

    // Quick Hardware Combo Macro Pills inside Programmer Bay
    auto drawMacro = [&](juce::Rectangle<float> r, const char* lbl, bool active, juce::Colour acc) {
        g.setColour(active ? acc.withAlpha(0.24f) : juce::Colour(0xFF191F29));
        g.fillRoundedRectangle(r, 3.5f);
        g.setColour(active ? acc : juce::Colour(0xFF364052));
        g.drawRoundedRectangle(r, 3.5f, 0.95f);
        g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.5f)));
        g.setColour(active ? kTextBright : kTextMuted);
        g.drawText(lbl, r, juce::Justification::centred);
    };
    drawMacro(btnMacroRand_,     "RAND PATCH", false, kAmber);
    drawMacro(btnMacroBasicMix_, "RESET MIX",  false, kCyan);
    drawMacro(btnMacroSustain_,  sustainLatched_ ? "SUSTAIN: ON" : "SUSTAIN", sustainLatched_, kVfdLit);

    // Hardware Signal Architecture Badge inside lower Programmer Bay
    juce::Rectangle<float> archBox(1048.0f, 444.0f, 262.0f, 28.0f);
    g.setColour(juce::Colour(0xFF0E1219));
    g.fillRoundedRectangle(archBox, 4.0f);
    g.setColour(juce::Colour(0xFF252E3D));
    g.drawRoundedRectangle(archBox, 4.0f, 0.9f);
    g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(8.6f)));
    g.setColour(kCyan.withAlpha(0.85f));
    g.drawText("4x I-625 > CEM5510 > 8x CEM3379 > BBD", archBox, juce::Justification::centred);

    // Subtle silkscreen legend at bottom of Programmer Bay
    g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.0f)));
    g.setColour(kTextMuted.withAlpha(0.70f));
    g.drawText("ENTER+1 BASIC  |  ENTER+3 RANDOM  |  DBL-CLICK JOY",
               1046.0f, 478.0f, 266.0f, 14.0f, juce::Justification::centred);
}

void ProphetVsPanel::paintWheelsAndKeyboard(juce::Graphics& g) const {
    // === RECESSED PITCH & MOD WHEEL BAY ===
    g.setColour(juce::Colour(0xFF11141B));
    g.fillRoundedRectangle(wheelBayRect_, 6.0f);
    g.setColour(kModuleBorder);
    g.drawRoundedRectangle(wheelBayRect_, 6.0f, 1.0f);

    auto drawWheel = [&](juce::Rectangle<float> wr, float norm01, bool isPitch, const char* lbl) {
        // Deep recessed wheel slot
        g.setColour(juce::Colour(0xFF040507));
        g.fillRoundedRectangle(wr.expanded(2.0f), 5.0f);

        // 3D cylindrical shaded wheel barrel
        juce::ColourGradient cyl(juce::Colour(0xFF0F1117), wr.getX(), wr.getY(),
                                 juce::Colour(0xFF0B0D12), wr.getX(), wr.getBottom(), false);
        cyl.addColour(0.28, juce::Colour(0xFF2D3340));
        cyl.addColour(0.50, juce::Colour(0xFF3E4658));
        cyl.addColour(0.75, juce::Colour(0xFF1C2029));
        g.setGradientFill(cyl);
        g.fillRoundedRectangle(wr, 4.0f);

        // Horizontal knurled rubber grip ribs
        for (float ry = wr.getY() + 6.0f; ry < wr.getBottom() - 4.0f; ry += 5.0f) {
            g.setColour(juce::Colour(0x38000000));
            g.fillRect(wr.getX() + 3.0f, ry, wr.getWidth() - 6.0f, 1.5f);
            g.setColour(juce::Colour(0x14FFFFFF));
            g.fillRect(wr.getX() + 3.0f, ry + 1.5f, wr.getWidth() - 6.0f, 0.8f);
        }

        // Tactile concave thumb notch moving along wheel arc
        float ny = wr.getBottom() - 16.0f - std::clamp(norm01, 0.0f, 1.0f) * (wr.getHeight() - 32.0f);
        juce::Rectangle<float> notch(wr.getX() + 3.0f, ny - 5.5f, wr.getWidth() - 6.0f, 11.0f);
        juce::ColourGradient ng(juce::Colour(0xFF101318), notch.getX(), notch.getY(),
                                juce::Colour(0xFF566075), notch.getX(), notch.getBottom(), false);
        g.setGradientFill(ng);
        g.fillRoundedRectangle(notch, 2.0f);
        g.setColour(isPitch ? kCrimson : kCyan);
        g.fillRect(notch.getX() + 4.0f, ny - 1.0f, notch.getWidth() - 8.0f, 2.0f);

        g.setColour(juce::Colour(0xFF394254));
        g.drawRoundedRectangle(wr, 4.0f, 1.0f);

        g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(10.0f)));
        g.setColour(kTextMuted);
        g.drawText(lbl, wr.getX() - 4.0f, wr.getBottom() + 6.0f, wr.getWidth() + 8.0f, 13.0f, juce::Justification::centred);
    };

    drawWheel(pitchWheelRect_, (snap_.pitchWheel + 1.0f) * 0.5f, true,  "PITCH");
    drawWheel(modWheelRect_,   snap_.modWheel,                   false, "MOD");

    g.setFont(juce::Font(juce::FontOptions(tfMono_).withHeight(8.5f)));
    g.setColour(kTextMuted.withAlpha(0.75f));
    g.drawText(juce::String::formatted("KEY Z/X: C%d", qwertyOctave_),
               wheelBayRect_.getX(), wheelBayRect_.getY() + 5.0f, wheelBayRect_.getWidth(), 12.0f,
               juce::Justification::centred);

    // === MUSEUM-GRADE 61-KEY C2..C7 SYNTH ACTION KEYBED ===
    // Recessed keybed surround
    g.setColour(juce::Colour(0xFF07080B));
    g.fillRoundedRectangle(keyboardRect_.expanded(2.0f), 4.0f);

    // Classic Sequential Circuits Crimson Velvet Dust-Felt Strip along top of keys
    juce::ColourGradient felt(juce::Colour(0xFF7D141C), keyboardRect_.getX(), keyboardRect_.getY(),
                              juce::Colour(0xFF3E080D), keyboardRect_.getX(), keyboardRect_.getY() + 7.0f, false);
    g.setGradientFill(felt);
    g.fillRect(keyboardRect_.getX(), keyboardRect_.getY(), keyboardRect_.getWidth(), 7.0f);

    const float keyTop = keyboardRect_.getY() + 6.0f;
    const float keyH   = keyboardRect_.getHeight() - 6.0f;
    const float lipH   = 13.0f;
    const int startNote = 36, endNote = 96; // C2..C7 (36 white keys)
    const float wkW = keyboardRect_.getWidth() / 36.0f;

    // 1. White Keys (warm ivory top gradient + 3D front lip + shadow under felt)
    float kx = keyboardRect_.getX();
    for (int n = startNote; n <= endNote; ++n) {
        if (isBlackKey(n)) continue;
        bool held = snap_.heldNotes[n];
        juce::Rectangle<float> kr(kx + 0.5f, keyTop, wkW - 1.0f, keyH);

        if (held) {
            juce::ColourGradient kg(juce::Colour(0xFF4ADCB5), kr.getX(), kr.getY(),
                                    juce::Colour(0xFF96FFE2), kr.getX(), kr.getBottom() - lipH, false);
            g.setGradientFill(kg);
            g.fillRoundedRectangle(kr.withTrimmedBottom(lipH - 2.0f), 2.5f);
            g.setColour(juce::Colour(0xFF28967A));
            g.fillRect(kr.getX(), kr.getBottom() - lipH + 2.0f, kr.getWidth(), lipH - 2.0f);
        } else {
            juce::ColourGradient kg(juce::Colour(0xFFDAD6CA), kr.getX(), kr.getY(),
                                    juce::Colour(0xFFF6F4EC), kr.getX(), kr.getBottom() - lipH, false);
            kg.addColour(0.12, juce::Colour(0xFFEFEDE4));
            g.setGradientFill(kg);
            g.fillRoundedRectangle(kr.withTrimmedBottom(lipH - 2.0f), 2.5f);

            // Sculpted 3D front key face lip
            juce::ColourGradient lipG(juce::Colour(0xFFC5C0B4), kr.getX(), kr.getBottom() - lipH,
                                      juce::Colour(0xFF9E998C), kr.getX(), kr.getBottom(), false);
            g.setGradientFill(lipG);
            g.fillRoundedRectangle(kr.getX(), kr.getBottom() - lipH, kr.getWidth(), lipH, 2.0f);
            g.setColour(juce::Colour(0x88FFFFFF));
            g.fillRect(kr.getX() + 1.0f, kr.getBottom() - lipH, kr.getWidth() - 2.0f, 1.0f);
        }

        // Subtle octave C labels (C2..C7)
        if ((n % 12) == 0) {
            int oct = (n / 12) - 1;
            g.setFont(juce::Font(juce::FontOptions(tfArchivo_).withHeight(9.5f)));
            g.setColour(held ? juce::Colour(0xFF0A3028) : juce::Colour(0xFF7B776D));
            g.drawText(juce::String("C") + juce::String(oct),
                       juce::Rectangle<float>(kr.getX(), kr.getBottom() - lipH - 16.0f, kr.getWidth(), 14.0f),
                       juce::Justification::centred);
        }

        kx += wkW;
    }

    // Soft cast shadow beneath crimson felt onto all white keys
    juce::ColourGradient topSh(juce::Colour(0x66000000), 0.0f, keyTop,
                               juce::Colour(0x00000000), 0.0f, keyTop + 10.0f, false);
    g.setGradientFill(topSh);
    g.fillRect(keyboardRect_.getX(), keyTop, keyboardRect_.getWidth(), 10.0f);

    // 2. Ebony 3D Sculpted Sharp Keys with angled facets & soft drop shadows
    kx = keyboardRect_.getX();
    const float bhKey = keyH * 0.60f;
    const float bwKey = wkW * 0.62f;
    for (int n = startNote; n <= endNote; ++n) {
        if (!isBlackKey(n)) { kx += wkW; continue; }
        bool held = snap_.heldNotes[n];
        float bx = kx - bwKey * 0.5f;
        juce::Rectangle<float> br(bx, keyTop, bwKey, bhKey);

        // Soft cast shadow onto white keys
        g.setColour(juce::Colour(0x52000000));
        g.fillRoundedRectangle(br.translated(2.5f, 3.0f), 2.5f);

        // Ebony key base
        juce::ColourGradient bodyG(held ? juce::Colour(0xFF1A8A6E) : juce::Colour(0xFF222630),
                                   br.getX(), br.getY(),
                                   held ? juce::Colour(0xFF0D4E3E) : juce::Colour(0xFF0A0B0F),
                                   br.getX(), br.getBottom(), false);
        g.setGradientFill(bodyG);
        g.fillRoundedRectangle(br, 2.5f);

        // Raised glossy top plateau facet
        juce::Rectangle<float> topFace(br.getX() + 2.4f, br.getY() + 1.0f, br.getWidth() - 4.8f, br.getHeight() - 10.0f);
        juce::ColourGradient faceG(held ? juce::Colour(0xFF3AE8BA) : juce::Colour(0xFF323745),
                                   topFace.getX(), topFace.getY(),
                                   held ? juce::Colour(0xFF1FA684) : juce::Colour(0xFF14171E),
                                   topFace.getX(), topFace.getBottom(), false);
        g.setGradientFill(faceG);
        g.fillRoundedRectangle(topFace, 1.5f);

        // Specular bevel highlight on front edge of ebony key
        g.setColour(juce::Colour(held ? 0x60FFFFFF : 0x26FFFFFF));
        g.fillRect(topFace.getX() + 1.0f, topFace.getBottom() - 1.5f, topFace.getWidth() - 2.0f, 1.3f);
    }
}

void ProphetVsPanel::paint(juce::Graphics& g) {
    float sx = static_cast<float>(getWidth()) / static_cast<float>(kLogicalW);
    float sy = static_cast<float>(getHeight()) / static_cast<float>(kLogicalH);
    g.addTransform(juce::AffineTransform::scale(sx, sy));

    paintWoodCheeks(g);
    paintChassis(g);
    paintTopBar(g);
    paintVectorStage(g);
    paintDataFaderAndKnobs(g);
    paintDisplayBridge(g);
    paintModulesAndButtons(g);
    paintWheelsAndKeyboard(g);
}

int ProphetVsPanel::hitKeyNote(juce::Point<float> lp) const {
    if (!keyboardRect_.contains(lp)) return -1;
    const int startNote = 36, endNote = 96;
    const float wkW = keyboardRect_.getWidth() / 36.0f;
    const float keyTop = keyboardRect_.getY() + 6.0f;
    const float keyH = keyboardRect_.getHeight() - 6.0f;
    const float bhKey = keyH * 0.60f;
    const float bwKey = wkW * 0.62f;

    float kx = keyboardRect_.getX();
    for (int n = startNote; n <= endNote; ++n) {
        if (!isBlackKey(n)) { kx += wkW; continue; }
        juce::Rectangle<float> br(kx - bwKey * 0.5f, keyTop, bwKey, bhKey);
        if (br.contains(lp)) return n;
    }
    kx = keyboardRect_.getX();
    for (int n = startNote; n <= endNote; ++n) {
        if (isBlackKey(n)) continue;
        juce::Rectangle<float> wr(kx, keyTop, wkW, keyH);
        if (wr.contains(lp)) return n;
        kx += wkW;
    }
    return -1;
}

void ProphetVsPanel::mouseMove(const juce::MouseEvent& e) {
    auto lp = toLogical(e.position);
    int hit = -1;
    for (size_t i = 0; i < buttons_.size(); ++i) {
        if (buttons_[i].rect.contains(lp)) {
            hit = static_cast<int>(i);
            break;
        }
    }
    if (hit != hoveredBtnIdx_) {
        hoveredBtnIdx_ = hit;
        repaint();
    }
    if (onHoverInfo) {
        auto emitParam = [&](const char* id, const char* desc) {
            if (auto* p = proc_.apvts().getParameter(id)) {
                const float v = proc_.midiCc().valueFor(id);
                onHoverInfo(p->getName(64), p->getText(p->convertTo0to1(v), 32),
                            proc_.midiCc().assignment(id), proc_.midiCc().isLocked(id),
                            proc_.midiCc().isLearning(id), desc);
            }
        };
        if (joyRect_.contains(lp)) {
            emitParam("joyX", "Drag 2D Vector Joystick (A-C / B-D). Right-click for Lock/MIDI CC; double-click to center.");
        } else if (dataSliderRect_.contains(lp)) {
            emitParam("dataSlider", "Data Entry Slider (Shift: fine drag, Double-click: center, Right-click: MIDI CC).");
        } else if (masterVolRect_.expanded(6.0f).contains(lp)) {
            emitParam("masterVol", "Prophet VS Master Output Volume (Shift: fine drag, Double-click: reset).");
        } else if (stereoBalRect_.expanded(6.0f).contains(lp)) {
            emitParam("stereoBal", "Stereo Output Balance (Shift: fine drag, Double-click: center).");
        } else if (modWheelRect_.expanded(4.0f).contains(lp)) {
            emitParam("modWheel", "Modulation Wheel (Right-click: MIDI CC).");
        } else if (btnDacMode_.contains(lp)) {
            emitParam("authenticDac", "Toggle authentic 12-bit 31.25 kHz zero-order-hold DAC vs clean linear readout.");
        } else if (hit >= 0) {
            onHoverInfo(buttons_[static_cast<size_t>(hit)].label, "Switch", -1, false, false,
                        "Hardware front-panel matrix switch (driven into MC68000 firmware).");
        } else {
            onHoverInfo({}, {}, -1, false, false, {});
        }
    }
}

void ProphetVsPanel::mouseExit(const juce::MouseEvent&) {
    if (hoveredBtnIdx_ != -1) {
        hoveredBtnIdx_ = -1;
        repaint();
    }
    if (onHoverInfo)
        onHoverInfo({}, {}, -1, false, false, {});
}

void ProphetVsPanel::mouseDown(const juce::MouseEvent& e) {
    if (qwertyEnabled_)
        grabKeyboardFocus();
    auto lp = toLogical(e.position);

    if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
        if (joyRect_.contains(lp)) { proc_.midiCc().showMenu({ "joyX", "joyY" }, *this); return; }
        if (dataSliderRect_.contains(lp)) { proc_.midiCc().showMenu("dataSlider", *this); return; }
        if (masterVolRect_.expanded(6.0f).contains(lp)) { proc_.midiCc().showMenu("masterVol", *this); return; }
        if (stereoBalRect_.expanded(6.0f).contains(lp)) { proc_.midiCc().showMenu("stereoBal", *this); return; }
        if (modWheelRect_.expanded(4.0f).contains(lp)) { proc_.midiCc().showMenu("modWheel", *this); return; }
        if (btnDacMode_.contains(lp)) { proc_.midiCc().showMenu("authenticDac", *this); return; }
        if (filterStripRect_.contains(lp)) { proc_.midiCc().showMenu({ "filterCutoff", "filterRes", "filterEnvAmt" }, *this); return; }
        for (int o = 0; o < 4; ++o) {
            if (waveTileRects_[static_cast<size_t>(o)].contains(lp)) {
                static constexpr const char* kOscIds[4] = { "oscWaveA", "oscWaveB", "oscWaveC", "oscWaveD" };
                proc_.midiCc().showMenu(kOscIds[o], *this);
                return;
            }
        }
    }

    if (btnProgPrev_.contains(lp)) { proc_.uiSelectProgram((snap_.currentProgram + 99) % 100); return; }
    if (btnProgNext_.contains(lp)) { proc_.uiSelectProgram((snap_.currentProgram + 1) % 100); return; }
    if (btnProgMenu_.contains(lp) || lcdRect_.contains(lp)) { openProgramMenu(); return; }
    if (btnLoadRom_.contains(lp))   { openLoadRomDialog(); return; }
    if (btnLoadSyx_.contains(lp))   { openLoadSysexDialog(); return; }
    if (btnSaveSyx_.contains(lp))   { openExportSysexDialog(); return; }
    if (btnDacMode_.contains(lp))   { proc_.uiSetAuthenticDac(!snap_.authenticDac); return; }
    if (btnInitPatch_.contains(lp)) { proc_.uiPressCombo(pvs::ButtonId::Enter, pvs::ButtonId::Key1); return; }
    if (btnPanic_.contains(lp))     { sustainLatched_ = false; proc_.uiSetSustain(false); proc_.uiPanicAllNotesOff(); return; }

    // Quick Hardware Macro Pills (real 68000 firmware combos!)
    if (btnMacroRand_.contains(lp))     { proc_.uiPressCombo(pvs::ButtonId::Enter, pvs::ButtonId::Key3); return; }
    if (btnMacroBasicMix_.contains(lp)) { proc_.uiPressCombo(pvs::ButtonId::Enter, pvs::ButtonId::Key2); return; }
    if (btnMacroSustain_.contains(lp))  {
        sustainLatched_ = !sustainLatched_;
        proc_.uiSetSustain(sustainLatched_);
        repaint();
        return;
    }

    // Clicking a corner waveform tile opens Wave # selection on the real 68000!
    for (int o = 0; o < 4; ++o) {
        if (waveTileRects_[o].contains(lp)) {
            proc_.uiTapButton(pvs::ButtonId::OscWave, 35);
            return;
        }
    }
    if (filterStripRect_.contains(lp)) {
        proc_.uiTapButton(pvs::ButtonId::FilterCutoff, 35);
        return;
    }

    if (joyRect_.contains(lp)) {
        dragTarget_ = DragTarget::Joystick;
        proc_.uiBeginParamGesture("joyX");
        proc_.uiBeginParamGesture("joyY");
        mouseDrag(e);
        return;
    }
    if (dataSliderRect_.contains(lp)) {
        dragTarget_ = DragTarget::DataSlider;
        proc_.uiBeginParamGesture("dataSlider");
        mouseDrag(e);
        return;
    }
    if (masterVolRect_.expanded(6.0f).contains(lp)) {
        dragTarget_ = DragTarget::MasterVol;
        proc_.uiBeginParamGesture("masterVol");
        dragStartVal_ = snap_.masterVol;
        dragStartY_ = lp.y;
        return;
    }
    if (stereoBalRect_.expanded(6.0f).contains(lp)) {
        dragTarget_ = DragTarget::StereoBal;
        proc_.uiBeginParamGesture("stereoBal");
        dragStartVal_ = snap_.stereoBal;
        dragStartY_ = lp.y;
        return;
    }
    if (pitchWheelRect_.expanded(4.0f).contains(lp)) {
        dragTarget_ = DragTarget::PitchWheel;
        mouseDrag(e);
        return;
    }
    if (modWheelRect_.expanded(4.0f).contains(lp)) {
        dragTarget_ = DragTarget::ModWheel;
        proc_.uiBeginParamGesture("modWheel");
        mouseDrag(e);
        return;
    }
    if (keyboardRect_.contains(lp)) {
        int note = hitKeyNote(lp);
        if (note >= 0) {
            dragTarget_ = DragTarget::Keyboard;
            dragLastNote_ = note;
            proc_.uiNoteOn(note, 108);
        }
        return;
    }

    for (size_t i = 0; i < buttons_.size(); ++i) {
        if (buttons_[i].rect.contains(lp)) {
            pressedBtnIdx_ = static_cast<int>(i);
            proc_.uiSetButtonHeld(buttons_[i].id, true);
            repaint();
            return;
        }
    }
}

void ProphetVsPanel::mouseDrag(const juce::MouseEvent& e) {
    auto lp = toLogical(e.position);
    switch (dragTarget_) {
        case DragTarget::Joystick: {
            auto c = joyRect_.getCentre();
            float r = joyRect_.getWidth() * 0.375f;
            float nx = (lp.x - c.x) / r;
            float ny = (c.y - lp.y) / r;
            // Clamp inside authentic diamond (|x| + |y| <= 1.0)
            float l1 = std::abs(nx) + std::abs(ny);
            if (l1 > 1.0f) { nx /= l1; ny /= l1; }
            proc_.uiSetJoystick(nx, ny);
            break;
        }
        case DragTarget::DataSlider: {
            float t = 1.0f - (lp.y - (dataSliderRect_.getY() + 14.0f)) / (dataSliderRect_.getHeight() - 28.0f);
            proc_.uiSetDataSlider(std::clamp(t, 0.0f, 1.0f));
            break;
        }
        case DragTarget::MasterVol: {
            const float sens = e.mods.isShiftDown() ? 0.25f : 1.0f;
            float delta = ((dragStartY_ - lp.y) / 140.0f) * sens;
            proc_.uiSetMasterVolume(std::clamp(dragStartVal_ + delta, 0.0f, 1.0f));
            break;
        }
        case DragTarget::StereoBal: {
            const float sens = e.mods.isShiftDown() ? 0.25f : 1.0f;
            float delta = ((dragStartY_ - lp.y) / 100.0f) * sens;
            proc_.uiSetStereoBalance(std::clamp(dragStartVal_ + delta, -1.0f, 1.0f));
            break;
        }
        case DragTarget::PitchWheel: {
            float t = 1.0f - (lp.y - (pitchWheelRect_.getY() + 16.0f)) / (pitchWheelRect_.getHeight() - 32.0f);
            proc_.uiSetPitchWheel(std::clamp(t * 2.0f - 1.0f, -1.0f, 1.0f));
            break;
        }
        case DragTarget::ModWheel: {
            float t = 1.0f - (lp.y - (modWheelRect_.getY() + 16.0f)) / (modWheelRect_.getHeight() - 32.0f);
            proc_.uiSetModWheel(std::clamp(t, 0.0f, 1.0f));
            break;
        }
        case DragTarget::Keyboard: {
            int note = hitKeyNote(lp);
            if (note >= 0 && note != dragLastNote_) {
                if (dragLastNote_ >= 0) proc_.uiNoteOff(dragLastNote_);
                dragLastNote_ = note;
                proc_.uiNoteOn(note, 108);
            }
            break;
        }
        default: break;
    }
}

void ProphetVsPanel::mouseUp(const juce::MouseEvent&) {
    if (dragTarget_ == DragTarget::Joystick) {
        proc_.uiEndParamGesture("joyX");
        proc_.uiEndParamGesture("joyY");
    } else if (dragTarget_ == DragTarget::DataSlider) {
        proc_.uiEndParamGesture("dataSlider");
    } else if (dragTarget_ == DragTarget::MasterVol) {
        proc_.uiEndParamGesture("masterVol");
    } else if (dragTarget_ == DragTarget::StereoBal) {
        proc_.uiEndParamGesture("stereoBal");
    } else if (dragTarget_ == DragTarget::ModWheel) {
        proc_.uiEndParamGesture("modWheel");
    } else if (dragTarget_ == DragTarget::PitchWheel) {
        proc_.uiSetPitchWheel(0.0f);
    } else if (dragTarget_ == DragTarget::Keyboard && dragLastNote_ >= 0) {
        proc_.uiNoteOff(dragLastNote_);
        dragLastNote_ = -1;
    }
    dragTarget_ = DragTarget::None;

    if (pressedBtnIdx_ >= 0 && pressedBtnIdx_ < static_cast<int>(buttons_.size())) {
        proc_.uiSetButtonHeld(buttons_[pressedBtnIdx_].id, false);
        pressedBtnIdx_ = -1;
        repaint();
    }
}

void ProphetVsPanel::mouseDoubleClick(const juce::MouseEvent& e) {
    auto lp = toLogical(e.position);
    if (joyRect_.contains(lp)) proc_.uiSetJoystick(0.0f, 0.0f);
    else if (dataSliderRect_.contains(lp)) proc_.uiSetDataSlider(0.5f);
    else if (modWheelRect_.expanded(4.0f).contains(lp)) proc_.uiSetModWheel(0.0f);
    else if (stereoBalRect_.expanded(6.0f).contains(lp)) proc_.uiSetStereoBalance(0.0f);
    else if (masterVolRect_.expanded(6.0f).contains(lp)) proc_.uiSetMasterVolume(0.92f);
}

void ProphetVsPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_) return;
    auto lp = toLogical(e.position);
    if (dataSliderRect_.contains(lp) || lcdRect_.contains(lp)) {
        proc_.uiSetDataSlider(std::clamp(snap_.dataSlider + wheel.deltaY * 0.04f, 0.0f, 1.0f));
    } else if (masterVolRect_.expanded(6.0f).contains(lp)) {
        proc_.uiSetMasterVolume(std::clamp(snap_.masterVol + wheel.deltaY * 0.05f, 0.0f, 1.0f));
    } else if (stereoBalRect_.expanded(6.0f).contains(lp)) {
        proc_.uiSetStereoBalance(std::clamp(snap_.stereoBal + wheel.deltaY * 0.08f, -1.0f, 1.0f));
    }
}

bool ProphetVsPanel::keyPressed(const juce::KeyPress& key) {
    if (!qwertyEnabled_) return false;
    if (key.getTextCharacter() == 'z' || key.getTextCharacter() == 'Z') {
        qwertyOctave_ = std::max(1, qwertyOctave_ - 1);
        repaint();
        return true;
    }
    if (key.getTextCharacter() == 'x' || key.getTextCharacter() == 'X') {
        qwertyOctave_ = std::min(6, qwertyOctave_ + 1);
        repaint();
        return true;
    }
    return false;
}

bool ProphetVsPanel::keyStateChanged(bool) {
    if (!qwertyEnabled_) return false;
    static constexpr const char* kKeys = "awsedftgyhujkolp;";
    for (int i = 0; kKeys[i] != '\0'; ++i) {
        int code = std::toupper(static_cast<unsigned char>(kKeys[i]));
        bool down = juce::KeyPress::isKeyCurrentlyDown(code);
        int note = qwertyOctave_ * 12 + i;
        if (down && !qwertyDown_[code]) {
            qwertyDown_[code] = true;
            proc_.uiNoteOn(note, 104);
        } else if (!down && qwertyDown_[code]) {
            qwertyDown_[code] = false;
            proc_.uiNoteOff(note);
        }
    }
    return false;
}

void ProphetVsPanel::openProgramMenu() {
    auto names = proc_.getProgramNames();
    juce::PopupMenu menu;
    for (int bank = 0; bank < 5; ++bank) {
        juce::PopupMenu sub;
        for (int i = 0; i < 20; ++i) {
            int p = bank * 20 + i;
            juce::String label = juce::String::formatted("%02d  ", p) + juce::String(names[p]);
            sub.addItem(p + 1, label, true, p == snap_.currentProgram);
        }
        menu.addSubMenu(juce::String::formatted("Programs %02d - %02d", bank * 20, bank * 20 + 19), sub);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                       [this](int res) {
                           if (res > 0) proc_.uiSelectProgram(res - 1);
                       });
}

void ProphetVsPanel::openLoadRomDialog() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Prophet VS v1.2 ROM (.zip or .bin)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        "*.zip;*.bin;*.BIN;*.rom");
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this](const juce::FileChooser& fc) {
                                  auto f = fc.getResult();
                                  if (f.existsAsFile()) {
                                      juce::String msg;
                                      proc_.loadRomFile(f, msg);
                                  }
                              });
}

void ProphetVsPanel::openLoadSysexDialog() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Load Prophet VS SysEx Bank / Patch (.syx)",
        juce::File::getCurrentWorkingDirectory(),
        "*.syx;*.SYX");
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this](const juce::FileChooser& fc) {
                                  auto f = fc.getResult();
                                  if (f.existsAsFile()) {
                                      juce::String msg;
                                      proc_.loadSysexFile(f, msg);
                                  }
                              });
}

void ProphetVsPanel::openExportSysexDialog() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Export Current Program as Prophet VS SysEx (.syx)",
        juce::File::getCurrentWorkingDirectory().getChildFile("prophet_vs_patch.syx"),
        "*.syx");
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                              [this](const juce::FileChooser& fc) {
                                  auto f = fc.getResult();
                                  if (f != juce::File()) {
                                      juce::String msg;
                                      proc_.exportCurrentProgramSysex(f, msg);
                                  }
                              });
}

} // namespace pvsui
