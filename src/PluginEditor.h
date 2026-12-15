#pragma once

#include "PluginProcessor.h"
#include "ui/PSS480Panel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

class OpenPSS480AudioProcessorEditor
    : public juce::AudioProcessorEditor,
      public juce::FileDragAndDropTarget,
      private juce::Timer {
public:
    explicit OpenPSS480AudioProcessorEditor(OpenPSS480AudioProcessor& p);
    ~OpenPSS480AudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    // FileDragAndDropTarget (ROM .zip/.bin/.rom and MIDI .syx)
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    // Computer QWERTY keyboard note playing
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

    pss480ui::PSS480Panel& panel() { return panel_; }

private:
    void timerCallback() override;
    void releaseAllQwertyNotes();

    OpenPSS480AudioProcessor& processor_;
    pss480ui::PSS480Panel panel_;
    juce::TooltipWindow tooltipWindow_{ this, 500 };

    bool dragHover_ = false;
    int qwertyOctaveOffset_ = 0; // -1, 0, +1 octaves
    std::array<bool, 26> qwertyKeyHeld_{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenPSS480AudioProcessorEditor)
};
