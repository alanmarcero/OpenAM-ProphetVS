#include "PluginEditor.h"

OpenAmProphetVsEditor::OpenAmProphetVsEditor(OpenAmProphetVsProcessor& proc)
    : AudioProcessorEditor(&proc), proc_(proc), panel_(proc) {
    addAndMakeVisible(panel_);
    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(
        static_cast<double>(pvsui::ProphetVsPanel::kLogicalW) /
        static_cast<double>(pvsui::ProphetVsPanel::kLogicalH));
    setResizeLimits(920, 487, 2040, 1080);
    setSize(pvsui::ProphetVsPanel::kLogicalW, pvsui::ProphetVsPanel::kLogicalH);
}

void OpenAmProphetVsEditor::resized() {
    panel_.setBounds(getLocalBounds());
}
