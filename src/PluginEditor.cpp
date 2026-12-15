#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

// Phase 3 Interactive 5-Stage Vector Mix Envelope + 4-Oscillator I-625 Wavetable Editor overlay.
class OpenAmProphetVsEditor::VectorWaveEditorOverlay final : public juce::Component, private juce::Timer {
public:
    VectorWaveEditorOverlay(OpenAmProphetVsProcessor& proc, std::function<void()> onClose)
        : proc_(proc), onClose_(std::move(onClose)) {
        closeBtn_.setTitle("Close Vector Editor");
        closeBtn_.onClick = [this]() {
            setVisible(false);
            if (onClose_) onClose_();
        };
        addAndMakeVisible(closeBtn_);

        static constexpr const char* kOscNames[4] = { "OSC A Wave", "OSC B Wave", "OSC C Wave", "OSC D Wave" };
        for (int o = 0; o < 4; ++o) {
            waveSliders_[static_cast<size_t>(o)].setSliderStyle(juce::Slider::LinearHorizontal);
            waveSliders_[static_cast<size_t>(o)].setRange(0.0, 127.0, 1.0);
            waveSliders_[static_cast<size_t>(o)].setTextBoxStyle(juce::Slider::TextBoxRight, false, 44, 22);
            waveSliders_[static_cast<size_t>(o)].setTitle(kOscNames[o]);
            waveSliders_[static_cast<size_t>(o)].onValueChange = [this, o]() {
                if (syncing_) return;
                proc_.uiSetOscWave(o, static_cast<int>(waveSliders_[static_cast<size_t>(o)].getValue()));
            };
            addAndMakeVisible(waveSliders_[static_cast<size_t>(o)]);
        }
        startTimerHz(15);
    }

    ~VectorWaveEditorOverlay() override { stopTimer(); }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xF210141B));
        g.setColour(juce::Colour(0xFF36DCED));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 8.0f, 1.5f);

        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
        g.drawText("PROPHET VS — INTERACTIVE 5-STAGE VECTOR ENVELOPE & I-625 WAVETABLE EDITOR",
                   16, 10, getWidth() - 120, 26, juce::Justification::centredLeft);

        // Draw Vector Envelope Diamond Stage
        g.setColour(juce::Colour(0xFF0A0E14));
        g.fillRoundedRectangle(diamondArea_, 8.0f);
        g.setColour(juce::Colour(0xFF283446));
        g.drawRoundedRectangle(diamondArea_, 8.0f, 1.2f);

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
            g.setColour(juce::Colour(0xFF203040));
            g.strokePath(d, juce::PathStrokeType(1.0f));
        }
        g.setColour(juce::Colour(0xFF36DCED));
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        g.drawText("A", static_cast<int>(c.x - r - 22), static_cast<int>(c.y - 8), 18, 16, juce::Justification::centred);
        g.drawText("C", static_cast<int>(c.x + r + 4), static_cast<int>(c.y - 8), 18, 16, juce::Justification::centred);
        g.drawText("B", static_cast<int>(c.x - 9), static_cast<int>(c.y - r - 18), 18, 16, juce::Justification::centred);
        g.drawText("D", static_cast<int>(c.x - 9), static_cast<int>(c.y + r + 2), 18, 16, juce::Justification::centred);

        // Draw 5-point vector envelope path
        juce::Path envPath;
        for (int pt = 0; pt < 5; ++pt) {
            const auto pos = pointToScreen(snap_.mixEnvX[static_cast<size_t>(pt)],
                                           snap_.mixEnvY[static_cast<size_t>(pt)]);
            if (pt == 0) envPath.startNewSubPath(pos);
            else envPath.lineTo(pos);
        }
        g.setColour(juce::Colour(0xFF5DFFD3).withAlpha(0.85f));
        g.strokePath(envPath, juce::PathStrokeType(2.0f));

        for (int pt = 0; pt < 5; ++pt) {
            const auto pos = pointToScreen(snap_.mixEnvX[static_cast<size_t>(pt)],
                                           snap_.mixEnvY[static_cast<size_t>(pt)]);
            const bool active = (dragPoint_ == pt);
            g.setColour(active ? juce::Colour(0xFFF3B54A) : juce::Colour(0xFF36DCED));
            g.fillEllipse(pos.x - 7.0f, pos.y - 7.0f, 14.0f, 14.0f);
            g.setColour(juce::Colour(0xFF0A0E14));
            g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
            g.drawText(juce::String(pt), static_cast<int>(pos.x - 6), static_cast<int>(pos.y - 6), 12, 12,
                       juce::Justification::centred);
        }

        // Draw 4x I-625 12-bit waveform previews
        static constexpr const char* kLabels[4] = { "OSC A (Left)", "OSC B (Top)", "OSC C (Right)", "OSC D (Bottom)" };
        for (int o = 0; o < 4; ++o) {
            const auto wr = waveRects_[static_cast<size_t>(o)];
            g.setColour(juce::Colour(0xFF0B1018));
            g.fillRoundedRectangle(wr, 5.0f);
            g.setColour(juce::Colour(0xFF283446));
            g.drawRoundedRectangle(wr, 5.0f, 1.0f);
            g.setColour(juce::Colour(0xFF8B96A8));
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText(juce::String(kLabels[o]) + "  Wave #" + juce::String(snap_.oscWave[static_cast<size_t>(o)]),
                       wr.reduced(8.0f, 3.0f).removeFromTop(16.0f), juce::Justification::centredLeft);

            auto plot = wr.reduced(8.0f, 4.0f).withTrimmedTop(16.0f);
            juce::Path wp;
            for (int k = 0; k < 128; ++k) {
                const float x = plot.getX() + (static_cast<float>(k) / 127.0f) * plot.getWidth();
                const float y = plot.getCentreY() - snap_.cornerWaves[static_cast<size_t>(o)][static_cast<size_t>(k)] * (plot.getHeight() * 0.44f);
                if (k == 0) wp.startNewSubPath(x, y);
                else wp.lineTo(x, y);
            }
            g.setColour(juce::Colour(0xFF36DCED));
            g.strokePath(wp, juce::PathStrokeType(1.6f));
        }
    }

    void resized() override {
        closeBtn_.setBounds(getWidth() - 92, 10, 78, 26);
        auto body = getLocalBounds().withTrimmedTop(46).reduced(16, 12);
        diamondArea_ = body.removeFromLeft(std::min(440, body.getWidth() / 2)).toFloat();
        body.removeFromLeft(16);
        const int rowH = std::max(60, body.getHeight() / 4);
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
        if (dragPoint_ >= 0) mouseDrag(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragPoint_ < 0) return;
        const auto c = diamondArea_.getCentre();
        const float r = std::max(10.0f, std::min(diamondArea_.getWidth(), diamondArea_.getHeight()) * 0.40f);
        float nx = (e.position.x - c.x) / r;
        float ny = (c.y - e.position.y) / r;
        const float l1 = std::abs(nx) + std::abs(ny);
        if (l1 > 1.0f) { nx /= l1; ny /= l1; }
        snap_.mixEnvX[static_cast<size_t>(dragPoint_)] = nx;
        snap_.mixEnvY[static_cast<size_t>(dragPoint_)] = ny;
        proc_.uiSetMixEnvPoint(dragPoint_, nx, ny);
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override { dragPoint_ = -1; }

private:
    juce::Point<float> pointToScreen(float nx, float ny) const noexcept {
        const auto c = diamondArea_.getCentre();
        const float r = std::min(diamondArea_.getWidth(), diamondArea_.getHeight()) * 0.40f;
        return { c.x + nx * r, c.y - ny * r };
    }

    void timerCallback() override {
        if (!isVisible()) return;
        snap_ = proc_.getUiSnapshot();
        syncing_ = true;
        for (int o = 0; o < 4; ++o)
            waveSliders_[static_cast<size_t>(o)].setValue(snap_.oscWave[static_cast<size_t>(o)], juce::dontSendNotification);
        syncing_ = false;
        repaint();
    }

    OpenAmProphetVsProcessor& proc_;
    std::function<void()> onClose_;
    OpenAmProphetVsProcessor::UiSnapshot snap_;
    juce::TextButton closeBtn_{ "Close" };
    std::array<juce::Slider, 4> waveSliders_;
    std::array<juce::Rectangle<float>, 4> waveRects_{};
    juce::Rectangle<float> diamondArea_;
    int dragPoint_ = -1;
    bool syncing_ = false;
};

OpenAmProphetVsEditor::OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc)
    : AudioProcessorEditor(&proc), proc_(proc), panel_(proc) {
    setTitle("OpenAM-ProphetVS Vector Synthesizer");
    setDescription("Hardware-level Sequential Circuits Prophet VS emulator with MC68000 CPU and 4x I-625 digital oscillators");

    const auto initExt = proc_.getExtendedSettings();
    hoverBarEnabled_ = initExt.hoverBarEnabled;
    qwertyEnabled_ = (proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone) || initExt.qwertyCaptureEnabled;
    uiTheme_ = initExt.theme;
    setWantsKeyboardFocus(qwertyEnabled_);
    panel_.setQwertyEnabled(qwertyEnabled_);
    panel_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    if (initExt.tooltipsEnabled)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 450);

    addAndMakeVisible(panel_);
    panel_.onHoverInfo = [this](const juce::String& name, const juce::String& val,
                                int cc, bool locked, bool learning, const juce::String& desc) {
        if (name.isEmpty() && desc.isEmpty())
            hoverInfoBar_.clearInfo();
        else
            hoverInfoBar_.setInfo(name, val, cc, locked, learning, desc);
    };

    suite::SuiteToolbar::Callbacks tbCb;
    tbCb.onOpenBrowser = [this]() { openPatchBrowserOverlay(); };
    tbCb.onPrevPatch = [this]() {
        const int cur = proc_.getCurrentProgram();
        proc_.uiSelectProgram((cur + 99) % 100);
    };
    tbCb.onNextPatch = [this]() {
        const int cur = proc_.getCurrentProgram();
        proc_.uiSelectProgram((cur + 1) % 100);
    };
    tbCb.onUndo = [this]() { proc_.performUndo(); panel_.refreshSnapshot(); };
    tbCb.onRedo = [this]() { proc_.performRedo(); panel_.refreshSnapshot(); };
    tbCb.onSelectAb = [this](int slot) { proc_.selectAbSlot(slot); panel_.refreshSnapshot(); };
    tbCb.onCopyAb = [this]() { proc_.copyActiveAbSlot(); };
    tbCb.onPanic = [this]() { proc_.uiPanicAllNotesOff(); panel_.refreshSnapshot(); };
    tbCb.onMasterVolumeChanged = [this](float db) {
        auto s = proc_.getExtendedSettings();
        s.rt.masterVolumeDb = db;
        proc_.applyExtendedSettings(s);
    };
    tbCb.onLimiterModeChanged = [this](int mode) {
        auto s = proc_.getExtendedSettings();
        s.rt.limiterMode = mode;
        proc_.applyExtendedSettings(s);
    };
    tbCb.onMasterLockToggled = [this](bool locked) {
        auto s = proc_.getExtendedSettings();
        s.rt.lockMasterSection = locked;
        proc_.applyExtendedSettings(s);
    };
    tbCb.onTogglePostFx = [this]() { toggleVectorEditorOverlay(); };
    tbCb.onZoomSelected = [this](float sc) { applyScalePreset(sc); };
    tbCb.onOpenSettings = [this]() { openExtendedSettingsOverlay(); };
    tbCb.onRenderWav = [this]() { return proc_.renderPreviewWav(); };

    // Use the optional extra toolbar button for the interactive Vector Envelope / Wave Editor overlay
    suiteToolbar_ = std::make_unique<suite::SuiteToolbar>(std::move(tbCb), false, true, false);
    addAndMakeVisible(*suiteToolbar_);
    addAndMakeVisible(hoverInfoBar_);
    hoverInfoBar_.setVisible(hoverBarEnabled_);

    const auto th = suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF36DCED));
    suiteToolbar_->setTheme(th);
    hoverInfoBar_.setTheme(th);
    suiteToolbar_->setMasterState(initExt.rt.masterVolumeDb, initExt.rt.limiterMode, initExt.rt.lockMasterSection);
    suiteToolbar_->setPatchDisplay(proc_.getProgramName(proc_.getCurrentProgram()), proc_.isPatchDirty());

    const int initW = pvsui::ProphetVsPanel::kLogicalW;
    const int initH = totalHeightForScale(1.0f);
    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(static_cast<double>(initW) / static_cast<double>(std::max(1, initH)));
    setResizeLimits(static_cast<int>(initW * 0.50), totalHeightForScale(0.50f),
                    static_cast<int>(initW * 2.00), totalHeightForScale(2.00f));

    const int savedW = proc_.savedEditorWidth();
    const int savedH = proc_.savedEditorHeight();
    if (savedW >= 680 && savedH >= 400)
        setSize(savedW, savedH);
    else
        setSize(initW, initH);
    persistSize_ = true;
    startTimerHz(20);
}

OpenAmProphetVsEditor::~OpenAmProphetVsEditor() {
    stopTimer();
}

int OpenAmProphetVsEditor::totalHeightForScale(float scale) const noexcept {
    const int topH = suite::SuiteToolbar::kBarHeight;
    const int botH = hoverBarEnabled_ ? suite::HoverInfoBar::kBarHeight : 0;
    return topH + botH + static_cast<int>(std::lround(static_cast<float>(pvsui::ProphetVsPanel::kLogicalH) * scale));
}

void OpenAmProphetVsEditor::applyScalePreset(float scaleOrFit) {
    float sc = scaleOrFit;
    if (sc <= 0.0f) {
        if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
            const auto area = disp->userArea;
            const float maxW = static_cast<float>(area.getWidth() - 60) / static_cast<float>(pvsui::ProphetVsPanel::kLogicalW);
            const float maxH = static_cast<float>(area.getHeight() - 120) / static_cast<float>(pvsui::ProphetVsPanel::kLogicalH);
            sc = std::clamp(std::min(maxW, maxH), 0.50f, 1.50f);
        } else {
            sc = 1.0f;
        }
    } else {
        sc = std::clamp(sc, 0.50f, 2.00f);
    }
    const int w = static_cast<int>(std::lround(static_cast<float>(pvsui::ProphetVsPanel::kLogicalW) * sc));
    const int h = totalHeightForScale(sc);
    getConstrainer()->setFixedAspectRatio(static_cast<double>(w) / static_cast<double>(std::max(1, h)));
    setSize(w, h);
}

void OpenAmProphetVsEditor::applyUiPreferences(const suite::ExtendedSettings& s) {
    const bool hoverChanged = (hoverBarEnabled_ != s.hoverBarEnabled);
    hoverBarEnabled_ = s.hoverBarEnabled;
    qwertyEnabled_ = (proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone) || s.qwertyCaptureEnabled;
    uiTheme_ = s.theme;

    setWantsKeyboardFocus(qwertyEnabled_);
    panel_.setQwertyEnabled(qwertyEnabled_);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    if (s.tooltipsEnabled && tooltipWindow_ == nullptr)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 450);
    if (!s.tooltipsEnabled)
        tooltipWindow_.reset();

    const auto th = suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF36DCED));
    if (suiteToolbar_ != nullptr) {
        suiteToolbar_->setTheme(th);
        suiteToolbar_->setMasterState(s.rt.masterVolumeDb, s.rt.limiterMode, s.rt.lockMasterSection);
    }
    hoverInfoBar_.setTheme(th);
    hoverInfoBar_.setVisible(hoverBarEnabled_);
    if (patchBrowser_ != nullptr) patchBrowser_->setTheme(th);
    if (settingsDialog_ != nullptr) settingsDialog_->setTheme(th);

    if (hoverChanged)
        applyScalePreset(static_cast<float>(getWidth()) / static_cast<float>(pvsui::ProphetVsPanel::kLogicalW));
    repaint();
}

void OpenAmProphetVsEditor::timerCallback() {
    if (suiteToolbar_ == nullptr) return;
    const auto snap = proc_.getUiSnapshot();
    suiteToolbar_->setPatchDisplay(proc_.getProgramName(proc_.getCurrentProgram()), proc_.isPatchDirty());
    suiteToolbar_->setUndoState(proc_.canUndo(), proc_.canRedo());
    suiteToolbar_->setAbState(proc_.abActiveSlot());
    suiteToolbar_->updateTelemetry(snap.peakL, snap.peakR, snap.limiterGrDb, snap.clipped,
                                   snap.activeVoiceCount, snap.cpuLoadPct);
}

void OpenAmProphetVsEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xFF0E1015));
}

void OpenAmProphetVsEditor::resized() {
    const int topH = suite::SuiteToolbar::kBarHeight;
    const int botH = hoverBarEnabled_ ? suite::HoverInfoBar::kBarHeight : 0;
    const int panelAreaH = std::max(1, getHeight() - topH - botH);

    if (suiteToolbar_ != nullptr)
        suiteToolbar_->setBounds(0, 0, getWidth(), topH);
    hoverInfoBar_.setBounds(0, getHeight() - botH, getWidth(), botH);
    hoverInfoBar_.setVisible(hoverBarEnabled_);

    panel_.setBounds(0, topH, getWidth(), panelAreaH);
    const float sc = static_cast<float>(getWidth()) / static_cast<float>(pvsui::ProphetVsPanel::kLogicalW);
    if (suiteToolbar_ != nullptr)
        suiteToolbar_->setZoomPercent(static_cast<int>(std::lround(sc * 100.0f)));

    const auto overlay = juce::Rectangle<int>(0, topH, getWidth(), panelAreaH).reduced(14, 10);
    if (patchBrowser_ != nullptr) patchBrowser_->setBounds(overlay);
    if (settingsDialog_ != nullptr) settingsDialog_->setBounds(overlay);
    if (vectorEditor_ != nullptr) vectorEditor_->setBounds(overlay.reduced(24, 18));

    if (persistSize_)
        proc_.setSavedEditorSize(getWidth(), getHeight());
}

bool OpenAmProphetVsEditor::keyPressed(const juce::KeyPress& key) {
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        if (patchBrowser_ != nullptr && patchBrowser_->isVisible()) { patchBrowser_->setVisible(false); return true; }
        if (settingsDialog_ != nullptr && settingsDialog_->isVisible()) { settingsDialog_->setVisible(false); return true; }
        if (vectorEditor_ != nullptr && vectorEditor_->isVisible()) {
            vectorEditor_->setVisible(false);
            if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
            return true;
        }
        proc_.uiPanicAllNotesOff();
        return true;
    }
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) proc_.performRedo();
        else proc_.performUndo();
        panel_.refreshSnapshot();
        return true;
    }
    return false;
}

bool OpenAmProphetVsEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".bin" || ext == ".rom" || ext == ".zip" || ext == ".syx" || ext == ".xml" || ext == ".fxp")
            return true;
    }
    return false;
}

void OpenAmProphetVsEditor::filesDropped(const juce::StringArray& files, int, int) {
    for (const auto& f : files) {
        juce::File file(f);
        const auto ext = file.getFileExtension().toLowerCase();
        juce::String msg;
        if (ext == ".syx") proc_.loadSysexFile(file, msg);
        else if (ext == ".bin" || ext == ".rom") proc_.loadRomFile(file, msg);
        else if (ext == ".zip") {
            if (!proc_.loadRomFile(file, msg))
                proc_.importPatchFile(file);
        } else {
            proc_.importPatchFile(file);
        }
    }
    panel_.refreshSnapshot();
    if (patchBrowser_ != nullptr) patchBrowser_->reload();
}

void OpenAmProphetVsEditor::toggleVectorEditorOverlay() {
    if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
    if (settingsDialog_ != nullptr) settingsDialog_->setVisible(false);
    if (vectorEditor_ == nullptr) {
        vectorEditor_ = std::make_unique<VectorWaveEditorOverlay>(proc_, [this]() {
            if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
        });
        addChildComponent(*vectorEditor_);
    }
    const bool show = !vectorEditor_->isVisible();
    vectorEditor_->setVisible(show);
    if (suiteToolbar_) suiteToolbar_->setPostFxActive(show);
    if (show) vectorEditor_->toFront(true);
    resized();
}

void OpenAmProphetVsEditor::setBrowserOverlayVisible(bool visible) {
    if (visible) openPatchBrowserOverlay();
    else if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
}

void OpenAmProphetVsEditor::setSettingsOverlayVisible(bool visible) {
    if (visible) openExtendedSettingsOverlay();
    else if (settingsDialog_ != nullptr) settingsDialog_->setVisible(false);
}

void OpenAmProphetVsEditor::openPatchBrowserOverlay() {
    if (settingsDialog_ != nullptr) settingsDialog_->setVisible(false);
    if (vectorEditor_ != nullptr) {
        vectorEditor_->setVisible(false);
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
    }
    if (patchBrowser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& rec) {
            proc_.loadPatchRecord(rec);
            panel_.refreshSnapshot();
        };
        cb.onAutoAudition = [this]() {
            proc_.uiNoteOn(60, 100);
            juce::Timer::callAfterDelay(260, [safe = juce::Component::SafePointer<OpenAmProphetVsEditor>(this)]() {
                if (safe != nullptr) safe->proc_.uiNoteOff(60);
            });
        };
        cb.onSavePatch = [this](const juce::String& name, const juce::String& bankId) {
            proc_.saveCurrentPatchToUserBank(name, bankId);
            if (patchBrowser_) patchBrowser_->reload();
        };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { proc_.revertToSavedPatch(); panel_.refreshSnapshot(); };
        cb.onInitPatch = [this]() { proc_.initPatch(); panel_.refreshSnapshot(); };
        cb.onMutatePatch = [this](float amt) { proc_.mutateCurrentPatch(amt); panel_.refreshSnapshot(); };
        cb.onCopyPatch = [this]() { proc_.copyPatchToClipboard(); };
        cb.onPastePatch = [this]() { proc_.pastePatchFromClipboard(); panel_.refreshSnapshot(); };
        cb.onImportFiles = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Import Prophet VS SysEx / Presets / Pack", juce::File(), "*.syx;*.xml;*.fxp;*.zip");
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectMultipleItems,
                [this](const juce::FileChooser& fc) {
                    for (const auto& f : fc.getResults()) proc_.importPatchFile(f);
                    if (patchBrowser_) patchBrowser_->reload();
                });
        };
        cb.onExportSyx = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Export Prophet VS Patch (.syx)", juce::File(), "*.syx");
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this](const juce::FileChooser& fc) {
                    const auto dest = fc.getResult();
                    juce::String msg;
                    if (dest != juce::File()) proc_.exportCurrentProgramSysex(dest, msg);
                });
        };
        cb.onExportZip = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Export Prophet VS Patch Pack (.zip)", juce::File(), "*.zip");
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this](const juce::FileChooser& fc) {
                    const auto dest = fc.getResult();
                    if (dest != juce::File()) proc_.exportPatchPackZip(dest);
                });
        };
        cb.onCreateUserBank = [this](const juce::String& n) { proc_.createUserPatchBank(n); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { proc_.renameUserPatchBank(id, n); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onDeleteUserBank = [this](const juce::String& id) { proc_.deleteUserPatchBank(id); if (patchBrowser_) patchBrowser_->reload(); };
        cb.onClose = [this]() { resized(); };
        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
        patchBrowser_->setTheme(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF36DCED)));
        addChildComponent(*patchBrowser_);
    }
    const bool show = !patchBrowser_->isVisible();
    if (show) {
        proc_.rebuildPatchManagerBanks();
        patchBrowser_->reload();
    }
    patchBrowser_->setVisible(show);
    if (show) patchBrowser_->toFront(true);
    resized();
}

void OpenAmProphetVsEditor::openExtendedSettingsOverlay() {
    if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
    if (vectorEditor_ != nullptr) {
        vectorEditor_->setVisible(false);
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
    }
    if (settingsDialog_ == nullptr) {
        suite::ExtendedSettingsDialog::Callbacks cb;
        cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
            proc_.applyExtendedSettings(s);
            applyUiPreferences(s);
        };
        cb.onSaveCcProfile = [this](const juce::File& f) { proc_.midiCc().saveProfile(f); };
        cb.onLoadCcProfile = [this](const juce::File& f) { proc_.midiCc().loadProfile(f); };
        cb.onSaveDefaults = [this]() { proc_.getExtendedSettings().saveDefaults("OpenAM-ProphetVS"); };
        cb.onClose = [this]() { resized(); };
        auto hwInfo = proc_.buildHardwareRomInfo();
        hwInfo.onBrowseRom = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Select Prophet VS ROM (.zip or .bin)", juce::File(), "*.zip;*.bin;*.BIN;*.rom");
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    juce::String msg;
                    if (f.existsAsFile()) proc_.loadRomFile(f, msg);
                });
        };
        hwInfo.onBackupNvram = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Backup Prophet VS NVRAM (.bin)", juce::File(), "*.bin");
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    if (f != juce::File()) proc_.exportNvramBackup(f);
                });
        };
        hwInfo.onRestoreNvram = [this]() {
            fileChooser_ = std::make_unique<juce::FileChooser>("Restore Prophet VS NVRAM (.bin)", juce::File(), "*.bin");
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    if (f.existsAsFile()) proc_.importNvramBackup(f);
                });
        };
        settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
            proc_.getExtendedSettings(), &proc_.midiCc(), &proc_.mtsClient(),
            hwInfo, std::move(cb), "OpenAM-ProphetVS");
        settingsDialog_->setTheme(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF36DCED)));
        addChildComponent(*settingsDialog_);
    }
    const bool show = !settingsDialog_->isVisible();
    settingsDialog_->setVisible(show);
    if (show) settingsDialog_->toFront(true);
    resized();
}
