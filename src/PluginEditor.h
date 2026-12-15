#pragma once
#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "ui/ProphetVsPanel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

class OpenAmProphetVsEditor : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget,
                              private juce::Timer {
public:
    explicit OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc);
    ~OpenAmProphetVsEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    pvsui::ProphetVsPanel& panel() { return panel_; }
    void toggleVectorEditorOverlay();
    void setBrowserOverlayVisible(bool visible);
    void setSettingsOverlayVisible(bool visible);
    int totalHeightForScale(float scale) const noexcept;

private:
    class VectorWaveEditorOverlay;

    void timerCallback() override;
    void openPatchBrowserOverlay();
    void openExtendedSettingsOverlay();
    void applyScalePreset(float scaleOrFit);
    void applyUiPreferences(const suite::ExtendedSettings& s);

    OpenAmProphetVsProcessor& proc_;
    pvsui::ProphetVsPanel panel_;
    std::unique_ptr<suite::SuiteToolbar> suiteToolbar_;
    suite::HoverInfoBar hoverInfoBar_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<VectorWaveEditorOverlay> vectorEditor_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    bool hoverBarEnabled_ = true;
    bool qwertyEnabled_ = false;
    bool persistSize_ = false;
    suite::UiTheme uiTheme_ = suite::UiTheme::Original;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmProphetVsEditor)
};
