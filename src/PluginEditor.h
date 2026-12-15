#pragma once
#include "PluginProcessor.h"
#include "ui/ProphetVsPanel.h"
#include <juce_audio_processors/juce_audio_processors.h>

class OpenAmProphetVsEditor : public juce::AudioProcessorEditor {
public:
    explicit OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc);
    ~OpenAmProphetVsEditor() override = default;

    void resized() override;
    pvsui::ProphetVsPanel& panel() { return panel_; }

private:
    OpenAmProphetVsProcessor& proc_;
    pvsui::ProphetVsPanel panel_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmProphetVsEditor)
};
