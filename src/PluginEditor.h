#pragma once

#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "ui/ProphetVsPanel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

class OpenAmProphetVsEditor : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget {
public:
    static constexpr int kFooterH = 20;

    explicit OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc);
    ~OpenAmProphetVsEditor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const juce::KeyPress& key) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    pvsui::ProphetVsPanel& panel() noexcept { return panel_; }
    void setEditorExpanded(bool expanded);
    void toggleVectorEditorOverlay();
    void setBrowserOverlayVisible(bool visible);
    void setSettingsOverlayVisible(bool visible);
    int computeFittedWidth(int targetLogicalH) const noexcept;

private:
    class VectorWaveEditorOverlay;

    void openPatchBrowserOverlay();
    void openExtendedSettingsOverlay();
    void stopBrowserAudition();
    void updateOverlayQwertyBlock();
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void updateAspectAndSize(bool expanded, int preferredWidth);
    suite::ToolbarTheme buildProphetOverlayTheme() const;

    OpenAmProphetVsProcessor& proc_;
    pvsui::ProphetVsPanel panel_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<VectorWaveEditorOverlay> vectorEditor_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    bool fileDragActive_ = false;
    bool qwertyEnabled_ = true;
    bool persistSize_ = false;
    bool auditionActive_ = false;
    uint64_t auditionGen_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmProphetVsEditor)
};
