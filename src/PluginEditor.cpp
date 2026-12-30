#include "PluginEditor.h"
#include "ui/ProphetVsLook.h"
#include <algorithm>
#include <cmath>

// Prophet VS-styled 5-stage Vector Mix Envelope & 4-Oscillator I-625 Wavetable Editor overlay.
class OpenAmProphetVsEditor::VectorWaveEditorOverlay final : public juce::Component, private juce::Timer {
public:
    VectorWaveEditorOverlay(OpenAmProphetVsProcessor& proc, pvsui::ProphetVsPanel& panel, std::function<void()> onClose)
        : proc_(proc), panel_(panel), onClose_(std::move(onClose)) {
        closeBtn_.setTitle("Close Vector Editor");
        closeBtn_.setColour(juce::TextButton::buttonColourId, pvsui::col::kSeqBlueDark);
        closeBtn_.setColour(juce::TextButton::textColourOffId, pvsui::col::kInkBright);
        closeBtn_.onClick = [this]() {
            setVisible(false);
            if (onClose_)
                onClose_();
        };
        addAndMakeVisible(closeBtn_);

        static constexpr const char* kOscNames[4] = { "OSC A Wave", "OSC B Wave", "OSC C Wave", "OSC D Wave" };
        for (int o = 0; o < 4; ++o) {
            auto& sl = waveSliders_[static_cast<size_t>(o)];
            sl.setSliderStyle(juce::Slider::LinearHorizontal);
            sl.setRange(0.0, 127.0, 1.0);
            sl.setTextBoxStyle(juce::Slider::TextBoxRight, false, 46, 22);
            sl.setColour(juce::Slider::thumbColourId, pvsui::col::kLcdLitCenter);
            sl.setColour(juce::Slider::trackColourId, pvsui::col::kSeqBlue);
            sl.setColour(juce::Slider::backgroundColourId, juce::Colour(0xFF0E1217));
            sl.setColour(juce::Slider::textBoxTextColourId, pvsui::col::kLcdLitCenter);
            sl.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xFF0C1015));
            sl.setColour(juce::Slider::textBoxOutlineColourId, pvsui::col::kSeqBlue.withAlpha(0.55f));
            sl.setTitle(kOscNames[o]);
            sl.onDragStart = [this, o]() {
                draggingSlider_[static_cast<size_t>(o)] = true;
                proc_.uiBeginParamGesture(pvsparams::spec(static_cast<pvsparams::ParamId>(o)).apvtsId);
            };
            sl.onDragEnd = [this, o]() {
                if (draggingSlider_[static_cast<size_t>(o)]) {
                    draggingSlider_[static_cast<size_t>(o)] = false;
                    proc_.uiEndParamGesture(pvsparams::spec(static_cast<pvsparams::ParamId>(o)).apvtsId);
                }
            };
            sl.onValueChange = [this, o]() {
                if (syncing_)
                    return;
                const auto pid = pvsparams::spec(static_cast<pvsparams::ParamId>(o)).apvtsId;
                const bool discrete = !draggingSlider_[static_cast<size_t>(o)];
                if (discrete) proc_.uiBeginParamGesture(pid);
                proc_.uiSetOscWave(o, static_cast<int>(waveSliders_[static_cast<size_t>(o)].getValue()));
                if (discrete) proc_.uiEndParamGesture(pid);
            };
            sl.onMenu = [this, o]() {
                const auto area = waveSliders_[static_cast<size_t>(o)].getBounds().toFloat();
                panel_.openUnifiedParamMenu({ pvsparams::spec(static_cast<pvsparams::ParamId>(o)).apvtsId },
                                            { panel_.toLogical(panel_.getLocalPoint(this, area.getTopLeft())),
                                              panel_.toLogical(panel_.getLocalPoint(this, area.getBottomRight())) });
            };
            addAndMakeVisible(sl);
        }
        snap_ = proc_.getUiSnapshot();
        startTimerHz(15);
    }

    ~VectorWaveEditorOverlay() override {
        endDiamondGesture();
        for (int o = 0; o < 4; ++o) {
            if (draggingSlider_[static_cast<size_t>(o)]) {
                draggingSlider_[static_cast<size_t>(o)] = false;
                proc_.uiEndParamGesture(pvsparams::spec(static_cast<pvsparams::ParamId>(o)).apvtsId);
            }
        }
        stopTimer();
    }

    void setScrollWheelEnabled(bool enabled) {
        for (auto& sl : waveSliders_)
            sl.setScrollWheelEnabled(enabled);
    }

    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat();
        g.fillAll(juce::Colour(0xF6181B1F));
        g.setColour(pvsui::col::kSeqBlue);
        g.drawRoundedRectangle(bounds.reduced(1.0f), 4.0f, 1.5f);

        // Electric-blue italic header bar
        g.fillRect(2.0f, 2.0f, bounds.getWidth() - 4.0f, 34.0f);
        g.setColour(pvsui::col::kInkBright);
        g.setFont(pvsui::FontStore::get(pvsui::FontRole::BoldItalic, 15.0f));
        g.drawText("PROPHET VS  //  5-STAGE VECTOR MIX ENVELOPE & I-625 WAVETABLE STAGE",
                   16, 4, getWidth() - 120, 30, juce::Justification::centredLeft);

        // 2D Vector Envelope Diamond Stage
        g.setColour(juce::Colour(0xFF0C1116));
        g.fillRoundedRectangle(diamondArea_, 4.0f);
        g.setColour(pvsui::col::kSeqBlue.withAlpha(0.55f));
        g.drawRoundedRectangle(diamondArea_, 4.0f, 1.1f);

        const auto c = diamondArea_.getCentre();
        const float r = std::min(diamondArea_.getWidth(), diamondArea_.getHeight()) * 0.40f;
        for (int ring = 1; ring <= 4; ++ring) {
            const float rr = r * (static_cast<float>(ring) * 0.25f);
            juce::Path d;
            d.startNewSubPath(c.x, c.y - rr);
            d.lineTo(c.x + rr, c.y);
            d.lineTo(c.x, c.y + rr);
            d.lineTo(c.x - rr, c.y);
            d.closeSubPath();
            g.setColour(pvsui::col::kSeqBlue.withAlpha(ring == 4 ? 0.50f : 0.20f));
            g.strokePath(d, juce::PathStrokeType(1.0f));
        }

        g.setColour(pvsui::col::kSeqBlueLit);
        g.setFont(pvsui::FontStore::get(pvsui::FontRole::BoldItalic, 13.0f));
        g.drawText("A", static_cast<int>(c.x - r - 22), static_cast<int>(c.y - 8), 18, 16, juce::Justification::centred);
        g.drawText("C", static_cast<int>(c.x + r + 4), static_cast<int>(c.y - 8), 18, 16, juce::Justification::centred);
        g.drawText("B", static_cast<int>(c.x - 9), static_cast<int>(c.y - r - 18), 18, 16, juce::Justification::centred);
        g.drawText("D", static_cast<int>(c.x - 9), static_cast<int>(c.y + r + 2), 18, 16, juce::Justification::centred);

        juce::Path envPath;
        for (int pt = 0; pt < 5; ++pt) {
            const auto pos = pointToScreen(snap_.mixEnvX[static_cast<size_t>(pt)],
                                           snap_.mixEnvY[static_cast<size_t>(pt)]);
            if (pt == 0) {
                envPath.startNewSubPath(pos);
                continue;
            }
            envPath.lineTo(pos);
        }
        g.setColour(pvsui::col::kLcdLitCenter.withAlpha(0.28f));
        g.strokePath(envPath, juce::PathStrokeType(4.0f));
        g.setColour(pvsui::col::kLcdLitCenter.withAlpha(0.92f));
        g.strokePath(envPath, juce::PathStrokeType(1.8f));

        for (int pt = 0; pt < 5; ++pt) {
            const auto pos = pointToScreen(snap_.mixEnvX[static_cast<size_t>(pt)],
                                           snap_.mixEnvY[static_cast<size_t>(pt)]);
            const bool active = (dragPoint_ == pt);
            g.setColour(active ? pvsui::col::kRubyMid : pvsui::col::kLcdLitCenter);
            g.fillEllipse(pos.x - 7.5f, pos.y - 7.5f, 15.0f, 15.0f);
            g.setColour(juce::Colour(0xFF0A1014));
            g.setFont(pvsui::FontStore::get(pvsui::FontRole::Mono, 10.0f));
            g.drawText(juce::String(pt), static_cast<int>(pos.x - 7), static_cast<int>(pos.y - 7), 14, 14,
                       juce::Justification::centred);
        }

        static constexpr const char* kLabels[4] = { "OSC A (Left)", "OSC B (Top)", "OSC C (Right)", "OSC D (Bottom)" };
        for (int o = 0; o < 4; ++o) {
            const auto wr = waveRects_[static_cast<size_t>(o)];
            g.setColour(juce::Colour(0xFF0C1217));
            g.fillRoundedRectangle(wr, 3.0f);
            g.setColour(pvsui::col::kSeqBlue.withAlpha(0.42f));
            g.drawRoundedRectangle(wr, 3.0f, 1.0f);
            g.setColour(pvsui::col::kInkMain);
            g.setFont(pvsui::FontStore::get(pvsui::FontRole::SemiBoldItalic, 11.0f));
            g.drawText(juce::String(kLabels[o]) + "  Wave #" + juce::String(snap_.oscWave[static_cast<size_t>(o)]),
                       wr.reduced(8.0f, 3.0f).removeFromTop(16.0f), juce::Justification::centredLeft);

            const auto plot = wr.reduced(8.0f, 4.0f).withTrimmedTop(16.0f);
            juce::Path wp;
            for (int k = 0; k < 128; ++k) {
                const float x = plot.getX() + (static_cast<float>(k) / 127.0f) * plot.getWidth();
                const float y = plot.getCentreY() - snap_.cornerWaves[static_cast<size_t>(o)][static_cast<size_t>(k)] * (plot.getHeight() * 0.44f);
                if (k == 0) {
                    wp.startNewSubPath(x, y);
                    continue;
                }
                wp.lineTo(x, y);
            }
            g.setColour(pvsui::col::kLcdLitCenter.withAlpha(0.25f));
            g.strokePath(wp, juce::PathStrokeType(3.0f));
            g.setColour(pvsui::col::kLcdLitCenter);
            g.strokePath(wp, juce::PathStrokeType(1.4f));
        }
    }

    void resized() override {
        closeBtn_.setBounds(getWidth() - 92, 6, 78, 26);
        auto body = getLocalBounds().withTrimmedTop(44).reduced(16, 12);
        diamondArea_ = body.removeFromLeft(std::min(440, body.getWidth() / 2)).toFloat();
        body.removeFromLeft(16);
        const int rowH = std::max(58, body.getHeight() / 4);
        for (int o = 0; o < 4; ++o) {
            auto row = body.removeFromTop(rowH).reduced(0, 4);
            waveSliders_[static_cast<size_t>(o)].setBounds(row.removeFromBottom(24));
            waveRects_[static_cast<size_t>(o)] = row.toFloat();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        dragPoint_ = -1;
        float bestDist = 20.0f;
        for (int pt = 0; pt < 5; ++pt) {
            const auto pos = pointToScreen(snap_.mixEnvX[static_cast<size_t>(pt)],
                                           snap_.mixEnvY[static_cast<size_t>(pt)]);
            const float d = pos.getDistanceFrom(e.position);
            if (d < bestDist) {
                bestDist = d;
                dragPoint_ = pt;
            }
        }
        if (dragPoint_ >= 0) {
            const auto xId = static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + dragPoint_);
            const auto yId = static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + dragPoint_);
            if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
                const auto area = juce::Rectangle<float>(15.0f, 15.0f).withCentre(
                    pointToScreen(snap_.mixEnvX[static_cast<size_t>(dragPoint_)], snap_.mixEnvY[static_cast<size_t>(dragPoint_)]));
                panel_.openUnifiedParamMenu({ pvsparams::spec(xId).apvtsId, pvsparams::spec(yId).apvtsId },
                                            { panel_.toLogical(panel_.getLocalPoint(this, area.getTopLeft())),
                                              panel_.toLogical(panel_.getLocalPoint(this, area.getBottomRight())) });
                dragPoint_ = -1;
                return;
            }
            proc_.uiBeginParamGesture(pvsparams::spec(xId).apvtsId);
            proc_.uiBeginParamGesture(pvsparams::spec(yId).apvtsId);
            diamondGesturePoint_ = dragPoint_;
            mouseDrag(e);
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragPoint_ < 0)
            return;
        const auto c = diamondArea_.getCentre();
        const float r = std::max(10.0f, std::min(diamondArea_.getWidth(), diamondArea_.getHeight()) * 0.40f);
        float nx = (e.position.x - c.x) / r;
        float ny = (c.y - e.position.y) / r;
        const float l1 = std::abs(nx) + std::abs(ny);
        if (l1 > 1.0f) {
            nx /= l1;
            ny /= l1;
        }
        snap_.mixEnvX[static_cast<size_t>(dragPoint_)] = nx;
        snap_.mixEnvY[static_cast<size_t>(dragPoint_)] = ny;
        proc_.uiSetMixEnvPoint(dragPoint_, nx, ny);
        repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
            return;
        endDiamondGesture();
        dragPoint_ = -1;
    }

private:
    void endDiamondGesture() {
        if (diamondGesturePoint_ < 0)
            return;
        const auto xId = static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + diamondGesturePoint_);
        const auto yId = static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + diamondGesturePoint_);
        proc_.uiEndParamGesture(pvsparams::spec(xId).apvtsId);
        proc_.uiEndParamGesture(pvsparams::spec(yId).apvtsId);
        diamondGesturePoint_ = -1;
    }

    juce::Point<float> pointToScreen(float nx, float ny) const noexcept {
        const auto c = diamondArea_.getCentre();
        const float r = std::min(diamondArea_.getWidth(), diamondArea_.getHeight()) * 0.40f;
        return { c.x + nx * r, c.y - ny * r };
    }

    void timerCallback() override {
        if (!isVisible())
            return;
        snap_ = proc_.getUiSnapshot();
        syncing_ = true;
        for (int o = 0; o < 4; ++o)
            waveSliders_[static_cast<size_t>(o)].setValue(snap_.oscWave[static_cast<size_t>(o)], juce::dontSendNotification);
        syncing_ = false;
        repaint();
    }

    // Right-click or Alt-click opens the parameter menu and leaves the value unchanged.
    struct MenuSlider final : juce::Slider {
        std::function<void()> onMenu;
        void mouseDown(const juce::MouseEvent& e) override {
            if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
                onMenu();
                return;
            }
            juce::Slider::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (!e.mods.isPopupMenu() && !e.mods.isAltDown())
                juce::Slider::mouseDrag(e);
        }
    };

    // Right-click and Alt-click leave the editor open.
    struct LeftClickButton final : juce::TextButton {
        using juce::TextButton::TextButton;
        // Decide at mouseDown so a mid-drag modifier change cannot close the editor.
        void mouseDown(const juce::MouseEvent& e) override {
            menuGesture_ = e.mods.isPopupMenu() || e.mods.isAltDown();
            if (!menuGesture_)
                juce::TextButton::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (!menuGesture_)
                juce::TextButton::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override {
            if (!menuGesture_)
                juce::TextButton::mouseUp(e);
        }
        bool menuGesture_ = false;
    };

    OpenAmProphetVsProcessor& proc_;
    pvsui::ProphetVsPanel& panel_;
    std::function<void()> onClose_;
    OpenAmProphetVsProcessor::UiSnapshot snap_;
    LeftClickButton closeBtn_{ "Close" };
    std::array<MenuSlider, 4> waveSliders_;
    std::array<juce::Rectangle<float>, 4> waveRects_{};
    juce::Rectangle<float> diamondArea_;
    int dragPoint_ = -1;
    int diamondGesturePoint_ = -1;
    std::array<bool, 4> draggingSlider_{};
    bool syncing_ = false;
};

OpenAmProphetVsEditor::OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc)
    : AudioProcessorEditor(&proc), proc_(proc), panel_(proc) {
    setTitle("OpenAM-ProphetVS Vector Synthesizer");
    setDescription("Hardware-level 1986 Prophet VS emulator with MC68000 CPU and 4x I-625 digital oscillators");

    const auto initExt = proc_.getExtendedSettings();
    qwertyEnabled_ = (proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone) || initExt.qwertyCaptureEnabled;
    setWantsKeyboardFocus(true);
    panel_.setQwertyEnabled(qwertyEnabled_);
    panel_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    if (initExt.tooltipsEnabled)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 450);

    pvsui::ProphetVsPanel::Callbacks cb;
    cb.onEditorExpandedChanged = [this](bool expanded) {
        updateAspectAndSize(expanded, getWidth());
    };
    cb.onOpenPatchBrowser = [this]() { openPatchBrowserOverlay(); };
    cb.onOpenSettings = [this]() { openExtendedSettingsOverlay(); };
    cb.onToggleVectorOverlay = [this]() { toggleVectorEditorOverlay(); };
    cb.onPatchOrBankChanged = [this]() {
        if (patchBrowser_ != nullptr && patchBrowser_->isVisible()) {
            proc_.rebuildPatchManagerBanks();
            patchBrowser_->reload();
        }
    };
    panel_.setCallbacks(std::move(cb));
    addAndMakeVisible(panel_);

    setResizable(true, true);
    const bool expanded = panel_.isEditorExpanded();
    const int preferredW = (proc_.savedEditorWidth() >= 720) ? proc_.savedEditorWidth() : pvsui::ProphetVsPanel::kLogicalW;
    updateAspectAndSize(expanded, preferredW);
    persistSize_ = true;
}

OpenAmProphetVsEditor::~OpenAmProphetVsEditor() {
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
    stopBrowserAudition();
    panel_.releaseAllPerformanceInputs();
}

void OpenAmProphetVsEditor::stopBrowserAudition() {
    ++auditionGen_;
    if (auditionActive_) {
        auditionActive_ = false;
        proc_.uiNoteOff(60);
    }
}

void OpenAmProphetVsEditor::updateOverlayQwertyBlock() {
    const bool overlayOpen = (patchBrowser_ != nullptr && patchBrowser_->isVisible())
        || (settingsDialog_ != nullptr && settingsDialog_->isVisible())
        || (vectorEditor_ != nullptr && vectorEditor_->isVisible());
    panel_.setOverlayBlockingQwerty(overlayOpen);
}

int OpenAmProphetVsEditor::computeFittedWidth(int targetLogicalH) const noexcept {
    const int baseW = pvsui::ProphetVsPanel::kLogicalW;
    const double ratio = static_cast<double>(baseW) / static_cast<double>(std::max(1, targetLogicalH));
    int maxW = static_cast<int>(std::lround(baseW * 1.5));
    int maxH = static_cast<int>(std::lround(targetLogicalH * 1.5));

    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = displays.getDisplayForPoint(getScreenBounds().getCentre());
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();
    if (disp != nullptr) {
        const auto area = disp->userArea;
        if (area.getWidth() > 400 && area.getHeight() > 300) {
            maxW = std::min(maxW, std::max(720, area.getWidth() - 48));
            maxH = std::min(maxH, std::max(344, area.getHeight() - 88));
        }
    }
    const int widthByH = static_cast<int>(std::floor(static_cast<double>(maxH) * ratio));
    return std::clamp(std::min(maxW, widthByH), 720, baseW * 2);
}

void OpenAmProphetVsEditor::updateAspectAndSize(bool expanded, int preferredWidth) {
    const int logicalW = pvsui::ProphetVsPanel::kLogicalW;
    const int logicalH = (expanded ? pvsui::ProphetVsPanel::kExpandedH : pvsui::ProphetVsPanel::kCompactH) + kFooterH;
    const double aspect = static_cast<double>(logicalW) / static_cast<double>(logicalH);
    getConstrainer()->setFixedAspectRatio(aspect);

    const int minW = 720;
    const int minH = static_cast<int>(std::lround(static_cast<double>(minW) / aspect));
    const int maxW = logicalW * 2;
    const int maxH = logicalH * 2;
    setResizeLimits(minW, minH, maxW, maxH);

    const int fittedMaxW = computeFittedWidth(logicalH);
    const int targetW = std::clamp(preferredWidth > 0 ? preferredWidth : logicalW, minW, fittedMaxW);
    const int targetH = static_cast<int>(std::lround(static_cast<double>(targetW) / aspect));
    setSize(targetW, targetH);
}

void OpenAmProphetVsEditor::setEditorExpanded(bool expanded) {
    panel_.setEditorExpanded(expanded);
}

void OpenAmProphetVsEditor::applyUiPreferences(const suite::ExtendedSettings& s) {
    qwertyEnabled_ = (proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone) || s.qwertyCaptureEnabled;
    panel_.setQwertyEnabled(qwertyEnabled_);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    if (vectorEditor_ != nullptr)
        vectorEditor_->setScrollWheelEnabled(s.scrollWheelEnabled);
    if (s.tooltipsEnabled && tooltipWindow_ == nullptr)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 450);
    if (!s.tooltipsEnabled)
        tooltipWindow_.reset();
    const auto th = buildProphetOverlayTheme();
    if (patchBrowser_ != nullptr) patchBrowser_->setTheme(th);
    if (settingsDialog_ != nullptr) settingsDialog_->setTheme(th);
    repaint();
}

suite::ToolbarTheme OpenAmProphetVsEditor::buildProphetOverlayTheme() const {
    return suite::ToolbarTheme::forTheme(suite::UiTheme::Original, pvsui::col::kSeqBlue);
}

void OpenAmProphetVsEditor::paint(juce::Graphics& g) {
    g.fillAll(pvsui::col::kChassisDeep);
    const auto footer = getLocalBounds().removeFromBottom(kFooterH);
    g.setColour(pvsui::col::kUtilityBarBot);
    g.fillRect(footer);
    g.setColour(pvsui::col::kChassisLit);
    g.fillRect(footer.getX(), footer.getY(), footer.getWidth(), 1);
    if (proc_.midiCc().isLearning()) {
        auto display = proc_.midiCc().learningDisplayName();
        if (display.isEmpty())
            display = "Parameter";
        g.setColour(juce::Colour(0xFFFFB347u));
        g.setFont(pvsui::FontStore::get(pvsui::FontRole::Mono, 11.0f));
        g.drawText("MIDI LEARN: " + display + " - move any MIDI CC (Esc or click banner to cancel)",
                   footer.reduced(10, 1).withTrimmedRight(90),
                   juce::Justification::centredLeft, true);
    }
    g.setColour(pvsui::col::kInkMuted);
    g.setFont(pvsui::FontStore::get(pvsui::FontRole::Mono, 11.0f));
    g.drawText("v" JucePlugin_VersionString,
               footer.reduced(8, 1).withTrimmedRight(18),
               juce::Justification::centredRight, false);
}

void OpenAmProphetVsEditor::paintOverChildren(juce::Graphics& g) {
    if (!fileDragActive_)
        return;
    const auto b = getLocalBounds().toFloat().reduced(8.0f);
    g.setColour(pvsui::col::kChassisDeep.withAlpha(0.76f));
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(pvsui::col::kSeqBlueLit);
    g.drawRoundedRectangle(b, 6.0f, 2.5f);

    g.setColour(pvsui::col::kLcdLitCenter);
    g.setFont(pvsui::FontStore::get(pvsui::FontRole::BoldItalic, 22.0f));
    g.drawText("DROP PROPHET VS ROM (.BIN/.ROM/.ZIP) OR SYSEX BANK (.SYX/.MID)",
               b, juce::Justification::centred, false);
}

void OpenAmProphetVsEditor::resized() {
    const auto content = getLocalBounds().withTrimmedBottom(kFooterH);
    panel_.setBounds(content);
    const int topOffset = static_cast<int>(std::lround(
        static_cast<float>(pvsui::ProphetVsPanel::kUtilityH)
        * (static_cast<float>(content.getHeight()) / static_cast<float>(std::max(1, panel_.currentLogicalH())))));
    const auto overlay = content.withTrimmedTop(topOffset).reduced(14, 10);
    if (patchBrowser_ != nullptr) patchBrowser_->setBounds(overlay);
    if (settingsDialog_ != nullptr) settingsDialog_->setBounds(overlay);
    if (vectorEditor_ != nullptr) vectorEditor_->setBounds(overlay.reduced(20, 14));

    if (persistSize_)
        proc_.setSavedEditorSize(getWidth(), getHeight());
}

void OpenAmProphetVsEditor::focusLost(FocusChangeType) {
    panel_.releaseAllPerformanceInputs();
}

bool OpenAmProphetVsEditor::keyPressed(const juce::KeyPress& key) {
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        if (proc_.midiCc().isLearning()) {
            proc_.midiCc().cancelLearn();
            repaint();
            return true;
        }
        if (patchBrowser_ != nullptr && patchBrowser_->isVisible()) {
            stopBrowserAudition();
            patchBrowser_->setVisible(false);
            updateOverlayQwertyBlock();
            return true;
        }
        if (settingsDialog_ != nullptr && settingsDialog_->isVisible()) {
            settingsDialog_->setVisible(false);
            updateOverlayQwertyBlock();
            return true;
        }
        if (vectorEditor_ != nullptr && vectorEditor_->isVisible()) {
            vectorEditor_->setVisible(false);
            updateOverlayQwertyBlock();
            return true;
        }
        stopBrowserAudition();
        panel_.releaseAllPerformanceInputs();
        proc_.uiPanicAllNotesOff();
        return true;
    }
    if (dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr
        || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0
        || (patchBrowser_ != nullptr && patchBrowser_->isVisible())
        || (settingsDialog_ != nullptr && settingsDialog_->isVisible())) {
        return false;
    }
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) {
            proc_.performRedo();
            panel_.refreshSnapshot();
            return true;
        }
        proc_.performUndo();
        panel_.refreshSnapshot();
        return true;
    }
    return false;
}

bool OpenAmProphetVsEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    return pvsui::classifyDroppedFiles(files).hasSupported();
}

void OpenAmProphetVsEditor::fileDragEnter(const juce::StringArray& files, int, int) {
    fileDragActive_ = pvsui::classifyDroppedFiles(files).hasSupported();
    repaint();
}

void OpenAmProphetVsEditor::fileDragExit(const juce::StringArray&) {
    if (!fileDragActive_)
        return;
    fileDragActive_ = false;
    repaint();
}

void OpenAmProphetVsEditor::filesDropped(const juce::StringArray& files, int, int) {
    fileDragActive_ = false;
    const auto plan = pvsui::classifyDroppedFiles(files);
    juce::String msg;

    // ROMs prioritized before SysEx/MIDI banks.
    for (const auto& f : plan.romFiles)
        proc_.loadRomFile(f, msg);
    for (const auto& f : plan.zipFiles) {
        if (!proc_.loadRomFile(f, msg)) {
            if (!proc_.loadSysexFile(f, msg))
                proc_.importPatchFile(f);
        }
    }
    for (const auto& f : plan.sysexFiles)
        proc_.loadSysexFile(f, msg);
    for (const auto& f : plan.patchFiles)
        proc_.importPatchFile(f);

    panel_.refreshSnapshot();
    if (patchBrowser_ != nullptr) {
        proc_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    repaint();
}

void OpenAmProphetVsEditor::toggleVectorEditorOverlay() {
    stopBrowserAudition();
    if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
    if (settingsDialog_ != nullptr) settingsDialog_->setVisible(false);
    if (vectorEditor_ == nullptr) {
        vectorEditor_ = std::make_unique<VectorWaveEditorOverlay>(proc_, panel_, [this]() {
            updateOverlayQwertyBlock();
            resized();
        });
        vectorEditor_->setScrollWheelEnabled(proc_.getExtendedSettings().scrollWheelEnabled);
        addChildComponent(*vectorEditor_);
    }
    const bool show = !vectorEditor_->isVisible();
    vectorEditor_->setVisible(show);
    if (show)
        vectorEditor_->toFront(true);
    updateOverlayQwertyBlock();
    resized();
}

void OpenAmProphetVsEditor::setBrowserOverlayVisible(bool visible) {
    if (visible) {
        if (patchBrowser_ == nullptr || !patchBrowser_->isVisible())
            openPatchBrowserOverlay();
        return;
    }
    stopBrowserAudition();
    if (patchBrowser_ != nullptr)
        patchBrowser_->setVisible(false);
    updateOverlayQwertyBlock();
}

void OpenAmProphetVsEditor::setSettingsOverlayVisible(bool visible) {
    if (visible) {
        if (settingsDialog_ == nullptr || !settingsDialog_->isVisible())
            openExtendedSettingsOverlay();
        return;
    }
    if (settingsDialog_ != nullptr)
        settingsDialog_->setVisible(false);
    updateOverlayQwertyBlock();
}

void OpenAmProphetVsEditor::openPatchBrowserOverlay() {
    if (settingsDialog_ != nullptr) settingsDialog_->setVisible(false);
    if (vectorEditor_ != nullptr) vectorEditor_->setVisible(false);
    if (patchBrowser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& rec) {
            proc_.loadPatchRecord(rec);
            panel_.refreshSnapshot();
        };
        cb.onAutoAudition = [this]() {
            const uint64_t gen = ++auditionGen_;
            if (auditionActive_)
                proc_.uiNoteOff(60);
            proc_.uiNoteOn(60, 100);
            auditionActive_ = true;
            juce::Timer::callAfterDelay(260, [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this), gen]() {
                if (safe == nullptr || safe->auditionGen_ != gen)
                    return;
                safe->auditionActive_ = false;
                safe->proc_.uiNoteOff(60);
            });
        };
        cb.onStopAudition = [this]() { stopBrowserAudition(); };
        cb.onSavePatch = [this](const juce::String& name, const juce::String& bankId) {
            proc_.saveCurrentPatchToUserBank(name, bankId);
            if (patchBrowser_ != nullptr) patchBrowser_->reload();
        };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { proc_.revertToSavedPatch(); panel_.refreshSnapshot(); };
        cb.onInitPatch = [this]() { proc_.initPatch(); panel_.refreshSnapshot(); };
        cb.onMutatePatch = [this](float amt) { proc_.mutateCurrentPatch(amt); panel_.refreshSnapshot(); };
        cb.onCopyPatch = [this]() { proc_.copyPatchToClipboard(); };
        cb.onPastePatch = [this]() { proc_.pastePatchFromClipboard(); panel_.refreshSnapshot(); };
        cb.onImportFiles = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Import Prophet VS SysEx / MIDI / Presets", juce::File(), "*.syx;*.mid;*.xml;*.fxp;*.zip");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                    | juce::FileBrowserComponent::canSelectMultipleItems,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    for (const auto& f : fc.getResults())
                        safe->proc_.importPatchFile(f);
                    safe->panel_.refreshSnapshot();
                    if (safe->patchBrowser_ != nullptr) safe->patchBrowser_->reload();
                });
        };
        cb.onExportSyx = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Export Prophet VS Patch (.syx)", juce::File(), "*.syx");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    const auto dest = fc.getResult();
                    juce::String msg;
                    if (dest != juce::File())
                        safe->proc_.exportCurrentProgramSysex(dest, msg);
                });
        };
        cb.onExportZip = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Export Prophet VS Patch Pack (.zip)", juce::File(), "*.zip");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    const auto dest = fc.getResult();
                    if (dest != juce::File())
                        safe->proc_.exportPatchPackZip(dest);
                });
        };
        cb.onCreateUserBank = [this](const juce::String& n) { proc_.createUserPatchBank(n); if (patchBrowser_ != nullptr) patchBrowser_->reload(); };
        cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { proc_.renameUserPatchBank(id, n); if (patchBrowser_ != nullptr) patchBrowser_->reload(); };
        cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserPatchBank(id); if (patchBrowser_ != nullptr) patchBrowser_->reload(); };
        cb.onDeleteUserBank = [this](const juce::String& id) { proc_.deleteUserPatchBank(id); if (patchBrowser_ != nullptr) patchBrowser_->reload(); };
        cb.onRescan = [this]() { proc_.rebuildPatchManagerBanks(); };
        cb.onClose = [this]() { stopBrowserAudition(); updateOverlayQwertyBlock(); resized(); };
        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
        patchBrowser_->setTheme(buildProphetOverlayTheme());
        addChildComponent(*patchBrowser_);
    }
    const bool show = !patchBrowser_->isVisible();
    if (!show)
        stopBrowserAudition();
    if (show) {
        proc_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    patchBrowser_->setVisible(show);
    if (show)
        patchBrowser_->toFront(true);
    updateOverlayQwertyBlock();
    resized();
}

void OpenAmProphetVsEditor::openExtendedSettingsOverlay() {
    stopBrowserAudition();
    if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
    if (vectorEditor_ != nullptr) vectorEditor_->setVisible(false);
    if (settingsDialog_ == nullptr) {
        suite::ExtendedSettingsDialog::Callbacks cb;
        cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
            proc_.applyExtendedSettings(s);
            applyUiPreferences(s);
        };
        cb.onSaveCcProfile = [this](const juce::File& f) { proc_.midiCc().saveProfile(f); };
        cb.onLoadCcProfile = [this](const juce::File& f) { proc_.midiCc().loadProfile(f); };
        cb.onSaveDefaults = [this]() { proc_.getExtendedSettings().saveDefaults("OpenAM-ProphetVS"); };
        cb.onClose = [this]() { updateOverlayQwertyBlock(); resized(); };
        auto hwInfo = proc_.buildHardwareRomInfo();
        hwInfo.onBrowseRom = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Select Prophet VS ROM (.zip or .bin)", juce::File(), "*.zip;*.bin;*.BIN;*.rom");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    const auto f = fc.getResult();
                    juce::String msg;
                    if (f.existsAsFile()) {
                        safe->proc_.loadRomFile(f, msg);
                        safe->panel_.refreshSnapshot();
                    }
                });
        };
        hwInfo.onBackupNvram = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Backup Prophet VS NVRAM (.bin)", juce::File(), "*.bin");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    const auto f = fc.getResult();
                    if (f != juce::File())
                        safe->proc_.exportNvramBackup(f);
                });
        };
        hwInfo.onRestoreNvram = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>(
                "Restore Prophet VS NVRAM (.bin)", juce::File(), "*.bin");
            fileChooser_->launchAsync(
                juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)](const juce::FileChooser& fc) {
                    if (safe == nullptr)
                        return;
                    const auto f = fc.getResult();
                    if (f.existsAsFile()) {
                        safe->proc_.importNvramBackup(f);
                        safe->panel_.refreshSnapshot();
                    }
                });
        };
        suite::ExtendedSettingsCapabilities caps;
        caps.showQuality = false;
        caps.showSafetyBuffer = false;
        caps.showMulticore = false;
        caps.showOpenGl = false;
        caps.showPitchBendOverride = false;
        caps.showMpe = false;
        caps.showMacros = false;
        caps.showTuningControls = false;
        caps.showVoiceControls = false;
        caps.showVintageDrift = false;
        caps.showVoiceSpread = false;
        caps.showHoverBar = false;
        caps.showKeyboardToggle = false;
        caps.showPostFxTab = false;
        settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
            proc_.getExtendedSettings(), &proc_.midiCc(), &proc_.mtsClient(),
            hwInfo, std::move(cb), "OpenAM-ProphetVS", std::move(caps));
        settingsDialog_->setTheme(buildProphetOverlayTheme());
        addChildComponent(*settingsDialog_);
    }
    const bool show = !settingsDialog_->isVisible();
    settingsDialog_->setVisible(show);
    if (show)
        settingsDialog_->toFront(true);
    updateOverlayQwertyBlock();
    resized();
}
