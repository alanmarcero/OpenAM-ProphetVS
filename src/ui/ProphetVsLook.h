#pragma once

#include "PvsFontData.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

namespace pvsui {

// Shared 1986 Sequential Circuits Prophet VS studio lighting & material palette.
inline constexpr float kLightX = -0.354f;
inline constexpr float kLightY = -0.612f;
inline constexpr float kLightZ = 0.707f;

namespace col {
inline const juce::Colour kChassisBase      { 0xFF232528 };
inline const juce::Colour kChassisLit       { 0xFF2B2E32 };
inline const juce::Colour kChassisShade     { 0xFF181A1D };
inline const juce::Colour kChassisDeep      { 0xFF111316 };
inline const juce::Colour kSeqBlue          { 0xFF2882D6 };
inline const juce::Colour kSeqBlueLit       { 0xFF3A94E8 };
inline const juce::Colour kSeqBlueDark      { 0xFF1C62A6 };
inline const juce::Colour kInkBright        { 0xFFF2F5F8 };
inline const juce::Colour kInkMain          { 0xFFE3E8EE };
inline const juce::Colour kInkMuted         { 0xFFAAB4C0 };
inline const juce::Colour kCapBlackTop      { 0xFF2C2F35 };
inline const juce::Colour kCapBlackSkirt    { 0xFF181A1E };
inline const juce::Colour kCapTealTop       { 0xFF538477 };
inline const juce::Colour kCapTealLit       { 0xFF6B9F91 };
inline const juce::Colour kCapTealSkirt     { 0xFF34564D };
inline const juce::Colour kCapStoreTop      { 0xFFE63F2E };
inline const juce::Colour kCapStoreLit      { 0xFFF46758 };
inline const juce::Colour kCapStoreSkirt    { 0xFFA22419 };
inline const juce::Colour kLcdLitCenter     { 0xFF7CE0D8 };
inline const juce::Colour kLcdLitEdge       { 0xFF5FB4DF };
inline const juce::Colour kLcdPixelLit      { 0xFF1A3138 };
inline const juce::Colour kLcdGhostLit      { 0xFF5EB9BF };
inline const juce::Colour kLcdDimBg         { 0xFF34413C };
inline const juce::Colour kLcdPixelDim      { 0xFF16201C };
inline const juce::Colour kSegWindowBg      { 0xFF1A060A };
inline const juce::Colour kSegUnlit         { 0xFF300B12 };
inline const juce::Colour kRubyCore         { 0xFFFFEEF4 };
inline const juce::Colour kRubyHot          { 0xFFFFB2CA };
inline const juce::Colour kRubyMid          { 0xFFFF1D46 };
inline const juce::Colour kRubyDeep         { 0xFFCC122F };
inline const juce::Colour kRubyUnlit        { 0xFF4D0E14 };
inline const juce::Colour kChromeLight      { 0xFFE2E7EE };
inline const juce::Colour kChromeMid        { 0xFF9EA6B2 };
inline const juce::Colour kChromeDark       { 0xFF4C525C };
inline const juce::Colour kUtilityBarTop    { 0xFF1B1D21 };
inline const juce::Colour kUtilityBarBot    { 0xFF131518 };
} // namespace col

enum class FontRole : uint8_t {
    BoldItalic,
    Italic,
    SemiBoldItalic,
    CondBoldItalic,
    SemiCondBold,
    Mono
};

// Plain-pointer font store freed on last editor close so JUCE leak checks pass.
class FontStore {
public:
    static void retain() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (refCount_ == 0) {
            store_ = new Data();
            store_->boldItalic = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::ArchivoBoldItalic_ttf, pvsfonts::ArchivoBoldItalic_ttfSize);
            store_->italic = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::ArchivoItalic_ttf, pvsfonts::ArchivoItalic_ttfSize);
            store_->semiBoldItalic = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::ArchivoSemiBoldItalic_ttf, pvsfonts::ArchivoSemiBoldItalic_ttfSize);
            store_->condBoldItalic = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::ArchivoCondensedBoldItalic_ttf, pvsfonts::ArchivoCondensedBoldItalic_ttfSize);
            store_->semiCondBold = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::ArchivoSemiCondensedBold_ttf, pvsfonts::ArchivoSemiCondensedBold_ttfSize);
            store_->mono = juce::Typeface::createSystemTypefaceFor(
                pvsfonts::JetBrainsMonoMedium_ttf, pvsfonts::JetBrainsMonoMedium_ttfSize);
        }
        ++refCount_;
    }

    static void release() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (refCount_ <= 0)
            return;
        --refCount_;
        if (refCount_ == 0 && store_ != nullptr) {
            delete store_;
            store_ = nullptr;
        }
    }

    static juce::Font get(FontRole role, float heightPx) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (store_ == nullptr)
            return juce::Font(juce::FontOptions(heightPx));
        juce::Typeface::Ptr tf;
        switch (role) {
            case FontRole::BoldItalic:     tf = store_->boldItalic; break;
            case FontRole::Italic:         tf = store_->italic; break;
            case FontRole::SemiBoldItalic: tf = store_->semiBoldItalic; break;
            case FontRole::CondBoldItalic: tf = store_->condBoldItalic; break;
            case FontRole::SemiCondBold:   tf = store_->semiCondBold; break;
            case FontRole::Mono:           tf = store_->mono; break;
        }
        if (tf == nullptr)
            return juce::Font(juce::FontOptions(heightPx));
        return juce::Font(juce::FontOptions(tf).withHeight(heightPx));
    }

private:
    struct Data {
        juce::Typeface::Ptr boldItalic;
        juce::Typeface::Ptr italic;
        juce::Typeface::Ptr semiBoldItalic;
        juce::Typeface::Ptr condBoldItalic;
        juce::Typeface::Ptr semiCondBold;
        juce::Typeface::Ptr mono;
    };

    static inline std::mutex mutex_{};
    static inline int refCount_ = 0;
    static inline Data* store_ = nullptr;
};

struct FontStoreGuard {
    FontStoreGuard() { FontStore::retain(); }
    ~FontStoreGuard() { FontStore::release(); }
    FontStoreGuard(const FontStoreGuard&) = delete;
    FontStoreGuard& operator=(const FontStoreGuard&) = delete;
};

// Pure file drop classifier prioritizing ROM archives/images before SysEx/MIDI banks.
struct DroppedFilesPlan {
    std::vector<juce::File> romFiles;
    std::vector<juce::File> sysexFiles;
    std::vector<juce::File> patchFiles;
    std::vector<juce::File> zipFiles;

    bool hasSupported() const noexcept {
        return !romFiles.empty() || !sysexFiles.empty() || !patchFiles.empty() || !zipFiles.empty();
    }
};

inline DroppedFilesPlan classifyDroppedFiles(const juce::StringArray& files) {
    DroppedFilesPlan plan;
    for (const auto& raw : files) {
        const juce::File f(raw);
        const auto name = f.getFileName().toLowerCase();
        if (name == ".ds_store" || name.startsWith("._"))
            continue;
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".bin" || ext == ".rom") {
            plan.romFiles.push_back(f);
            continue;
        }
        if (ext == ".zip") {
            plan.zipFiles.push_back(f);
            continue;
        }
        if (ext == ".syx" || ext == ".mid" || ext == ".smf") {
            plan.sysexFiles.push_back(f);
            continue;
        }
        if (ext == ".xml" || ext == ".fxp") {
            plan.patchFiles.push_back(f);
            continue;
        }
    }
    return plan;
}

inline float measureTextWidth(const juce::Font& font, const juce::String& text) {
    juce::GlyphArrangement ga;
    ga.addLineOfText(font, text, 0.0f, 0.0f);
    return ga.getBoundingBox(0, -1, false).getWidth();
}

// Deterministic fixed-seed pebble powder-coat steel micro-grain shaded by 11 o'clock light.
inline juce::Image createSteelGrainTile(int tileSize = 256, uint32_t seed = 0x19860501u) {
    juce::Image img(juce::Image::ARGB, tileSize, tileSize, true);
    std::vector<float> h(static_cast<size_t>(tileSize * tileSize), 0.0f);
    uint32_t s = seed;
    auto nextRand = [&s]() -> float {
        s ^= s << 13u;
        s ^= s >> 17u;
        s ^= s << 5u;
        return static_cast<float>(s & 0xFFFFu) / 65535.0f;
    };
    for (size_t i = 0; i < h.size(); ++i)
        h[i] = nextRand();

    // One-pass 3x3 wrap box smooth produces organic pebble wrinkle grain rather than digital static.
    std::vector<float> smooth(h.size(), 0.0f);
    for (int y = 0; y < tileSize; ++y) {
        const int ym = (y + tileSize - 1) % tileSize;
        const int yp = (y + 1) % tileSize;
        for (int x = 0; x < tileSize; ++x) {
            const int xm = (x + tileSize - 1) % tileSize;
            const int xp = (x + 1) % tileSize;
            const float avg = (h[static_cast<size_t>(ym * tileSize + xm)]
                             + h[static_cast<size_t>(ym * tileSize + x)] * 2.0f
                             + h[static_cast<size_t>(ym * tileSize + xp)]
                             + h[static_cast<size_t>(y  * tileSize + xm)] * 2.0f
                             + h[static_cast<size_t>(y  * tileSize + x)] * 4.0f
                             + h[static_cast<size_t>(y  * tileSize + xp)] * 2.0f
                             + h[static_cast<size_t>(yp * tileSize + xm)]
                             + h[static_cast<size_t>(yp * tileSize + x)] * 2.0f
                             + h[static_cast<size_t>(yp * tileSize + xp)]) / 16.0f;
            smooth[static_cast<size_t>(y * tileSize + x)] = 0.68f * avg + 0.32f * h[static_cast<size_t>(y * tileSize + x)];
        }
    }

    juce::Image::BitmapData bmp(img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < tileSize; ++y) {
        const int ym = (y + tileSize - 1) % tileSize;
        const int yp = (y + 1) % tileSize;
        for (int x = 0; x < tileSize; ++x) {
            const int xm = (x + tileSize - 1) % tileSize;
            const int xp = (x + 1) % tileSize;
            const float gx = smooth[static_cast<size_t>(y * tileSize + xp)] - smooth[static_cast<size_t>(y * tileSize + xm)];
            const float gy = smooth[static_cast<size_t>(yp * tileSize + x)] - smooth[static_cast<size_t>(ym * tileSize + x)];
            const float bump = (-gx * kLightX - gy * kLightY) * 24.0f;
            const float micro = (smooth[static_cast<size_t>(y * tileSize + x)] - 0.5f) * 9.0f;
            const int baseR = std::clamp(static_cast<int>(std::lround(35.0f + bump + micro)), 18, 56);
            const int baseG = std::clamp(static_cast<int>(std::lround(37.0f + bump + micro)), 20, 58);
            const int baseB = std::clamp(static_cast<int>(std::lround(41.0f + bump + micro)), 23, 63);
            bmp.setPixelColour(x, y, juce::Colour::fromRGB(
                static_cast<uint8_t>(baseR),
                static_cast<uint8_t>(baseG),
                static_cast<uint8_t>(baseB)));
        }
    }
    return img;
}

// 3-tier ruby-red optical bloom LED dome (uniform 3mm round hardware dome).
inline void drawRubyLedDome(juce::Graphics& g, juce::Point<float> center, float radius, bool on) {
    // Dark recessed bezel collar
    g.setColour(juce::Colour(0xD0060709));
    g.fillEllipse(center.x - radius - 0.9f, center.y - radius - 0.9f,
                  (radius + 0.9f) * 2.0f, (radius + 0.9f) * 2.0f);

    if (!on) {
        juce::ColourGradient offGrad(juce::Colour(0xFF781B22), center.x - radius * 0.35f, center.y - radius * 0.35f,
                                     col::kRubyUnlit, center.x + radius * 0.65f, center.y + radius * 0.65f, true);
        g.setGradientFill(offGrad);
        g.fillEllipse(center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.28f));
        g.fillEllipse(center.x - radius * 0.48f, center.y - radius * 0.52f, radius * 0.42f, radius * 0.34f);
        return;
    }

    // Tier 3: wide ambient ruby bounce onto stepped cap bevel and adjacent powder-coated steel grain
    {
        const float r3 = radius * 5.4f;
        juce::ColourGradient g3(col::kRubyMid.withAlpha(0.29f), center.x, center.y,
                                col::kRubyDeep.withAlpha(0.0f), center.x + r3, center.y, true);
        g3.addColour(0.42, col::kRubyMid.withAlpha(0.13f));
        g.setGradientFill(g3);
        g.fillEllipse(center.x - r3, center.y - r3, r3 * 2.0f, r3 * 2.0f);
    }
    // Tier 2: tight vivid ruby-crimson halo
    {
        const float r2 = radius * 2.35f;
        juce::ColourGradient g2(col::kRubyMid.withAlpha(0.72f), center.x, center.y,
                                col::kRubyMid.withAlpha(0.0f), center.x + r2, center.y, true);
        g2.addColour(0.48, col::kRubyMid.withAlpha(0.34f));
        g.setGradientFill(g2);
        g.fillEllipse(center.x - r2, center.y - r2, r2 * 2.0f, r2 * 2.0f);
    }
    // Tier 1: blazing white-pink incandescent core inside translucent ruby dome
    {
        juce::ColourGradient g1(col::kRubyCore, center.x - radius * 0.16f, center.y - radius * 0.18f,
                                col::kRubyMid, center.x + radius * 0.95f, center.y + radius * 0.95f, true);
        g1.addColour(0.38, col::kRubyHot);
        g.setGradientFill(g1);
        g.fillEllipse(center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f);
    }
    g.setColour(juce::Colours::white.withAlpha(0.88f));
    g.fillEllipse(center.x - radius * 0.38f, center.y - radius * 0.42f, radius * 0.46f, radius * 0.36f);
}

// Machined silver-ringed fluted Prophet VS rotary knob shared by faceplate & Editor Deck.
inline void drawProphetKnob(juce::Graphics& g,
                            juce::Point<float> center,
                            float radius,
                            float norm01,
                            bool bipolar,
                            bool hovered,
                            bool dragging,
                            int tickCount) {
    const float clamped = std::clamp(norm01, 0.0f, 1.0f);
    const float startAng = -2.3561945f; // -135 deg
    const float endAng   =  2.3561945f; // +135 deg
    const float angle    = startAng + clamped * (endAng - startAng);

    // Radial silkscreen ticks around knob collar
    if (tickCount >= 3) {
        for (int i = 0; i < tickCount; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(tickCount - 1);
            const float a = startAng + t * (endAng - startAng);
            const bool major = (i == 0 || i == tickCount - 1 || (bipolar && i == tickCount / 2));
            const float r0 = radius + 2.2f;
            const float r1 = radius + (major ? 5.6f : 4.2f);
            const float sx = std::sin(a);
            const float cy = -std::cos(a);
            g.setColour(major ? col::kInkBright.withAlpha(0.90f) : col::kInkMain.withAlpha(0.68f));
            g.drawLine(center.x + sx * r0, center.y + cy * r0,
                       center.x + sx * r1, center.y + cy * r1,
                       major ? 1.35f : 1.0f);
        }
    }

    // Soft multi-pass down-right cast shadow under 11 o'clock key light
    g.setColour(juce::Colours::black.withAlpha(0.46f));
    g.fillEllipse(center.x - radius + 2.2f, center.y - radius + 3.4f, radius * 2.0f, radius * 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.24f));
    g.fillEllipse(center.x - radius + 4.0f, center.y - radius + 5.6f, radius * 2.0f, radius * 2.0f);

    // Fluted black thermoplastic skirt
    {
        juce::ColourGradient skirt(juce::Colour(0xFF2B2F36), center.x - radius * 0.7f, center.y - radius * 0.7f,
                                   juce::Colour(0xFF0A0C0F), center.x + radius * 0.8f, center.y + radius * 0.8f, false);
        g.setGradientFill(skirt);
        g.fillEllipse(center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f);
    }

    // Subtle fluted grip ribs around perimeter
    const int flutes = (radius >= 16.0f) ? 18 : 12;
    for (int i = 0; i < flutes; ++i) {
        const float a = angle + static_cast<float>(i) * (juce::MathConstants<float>::twoPi / static_cast<float>(flutes));
        const float sx = std::sin(a);
        const float cy = -std::cos(a);
        const float lit = std::max(0.0f, -(sx * kLightX + cy * kLightY));
        g.setColour(juce::Colours::white.withAlpha(0.03f + lit * 0.12f));
        g.drawLine(center.x + sx * (radius * 0.82f), center.y + cy * (radius * 0.82f),
                   center.x + sx * (radius * 0.98f), center.y + cy * (radius * 0.98f),
                   1.1f);
    }

    // Signature Prophet VS chamfered machined-silver top perimeter ring
    const float ringR = radius * 0.78f;
    {
        juce::ColourGradient ringGrad(col::kChromeLight, center.x - ringR * 0.75f, center.y - ringR * 0.85f,
                                      col::kChromeDark,  center.x + ringR * 0.80f, center.y + ringR * 0.85f, false);
        ringGrad.addColour(0.42, col::kChromeMid);
        g.setGradientFill(ringGrad);
        g.fillEllipse(center.x - ringR, center.y - ringR, ringR * 2.0f, ringR * 2.0f);
    }

    // Dark recessed matte flat center cap
    const float capR = radius * 0.66f;
    {
        juce::ColourGradient capGrad(juce::Colour(0xFF2E3239), center.x - capR * 0.6f, center.y - capR * 0.6f,
                                     juce::Colour(0xFF14161A), center.x + capR * 0.7f, center.y + capR * 0.7f, false);
        g.setGradientFill(capGrad);
        g.fillEllipse(center.x - capR, center.y - capR, capR * 2.0f, capR * 2.0f);
    }
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawEllipse(center.x - capR, center.y - capR, capR * 2.0f, capR * 2.0f, 0.8f);

    // Crisp radial white pointer notch
    const float px = std::sin(angle);
    const float py = -std::cos(angle);
    g.setColour(dragging ? col::kLcdLitCenter : col::kInkBright);
    g.drawLine(center.x + px * (capR * 0.20f), center.y + py * (capR * 0.20f),
               center.x + px * (ringR * 0.96f), center.y + py * (ringR * 0.96f),
               (radius >= 16.0f) ? 2.1f : 1.7f);

    if (hovered || dragging) {
        g.setColour((dragging ? col::kLcdLitCenter : col::kSeqBlueLit).withAlpha(dragging ? 0.72f : 0.45f));
        g.drawEllipse(center.x - radius - 1.2f, center.y - radius - 1.2f,
                      (radius + 1.2f) * 2.0f, (radius + 1.2f) * 2.0f, 1.2f);
    }
}

// Explicit LookAndFeel attached to every PopupMenu so context menus match Prophet VS hardware.
class ProphetVsPopupLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    ProphetVsPopupLookAndFeel() {
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF1A1D21));
        setColour(juce::PopupMenu::textColourId, col::kInkMain);
        setColour(juce::PopupMenu::headerTextColourId, col::kSeqBlueLit);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, col::kSeqBlue);
        setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    }

    juce::Font getPopupMenuFont() override {
        return FontStore::get(FontRole::SemiCondBold, 13.0f);
    }

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override {
        const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
        g.setColour(juce::Colour(0xFF1A1D21));
        g.fillRoundedRectangle(bounds, 3.0f);
        g.setColour(col::kSeqBlue.withAlpha(0.75f));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);
    }
};

} // namespace pvsui
