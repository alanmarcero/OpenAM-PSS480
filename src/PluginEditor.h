#pragma once

#include "PluginProcessor.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "ui/PSS480Panel.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>

class Pss480FmEditorOverlay : public juce::Component {
public:
    explicit Pss480FmEditorOverlay(OpenPSS480AudioProcessor& proc, std::function<void()> onClose);
    void refreshFromTelemetry(const OpenPSS480AudioProcessor::Telemetry& t);
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    OpenPSS480AudioProcessor& proc_;
    std::function<void()> onClose_;
    OpenPSS480AudioProcessor::Telemetry lastTel_{};
    suite::MenuGuard<juce::TextButton> closeBtn_{ "Close" };
    std::array<suite::MenuGuard<juce::TextButton>, 6> paramBtns_{};
    suite::MenuGuard<juce::TextButton> valDownBtn_{ "- VALUE" };
    suite::MenuGuard<juce::TextButton> valUpBtn_{ "+ VALUE" };
    suite::MenuGuard<juce::TextButton> valResetBtn_{ "RESET" };
    suite::MenuGuard<juce::TextButton> auditionBtn_{ "AUDITION CHORD" };
    std::array<suite::MenuGuard<juce::TextButton>, 5> storeBtns_{};
};

class OpenPSS480AudioProcessorEditor
    : public juce::AudioProcessorEditor,
      public juce::FileDragAndDropTarget,
      private juce::Timer {
public:
    static constexpr int kToolbarH = 28;
    static constexpr int kHoverH   = 20;
    static constexpr int kWidth    = pss480ui::PSS480Panel::kLogicalW;
    static constexpr int kHeight   = pss480ui::PSS480Panel::kLogicalH + kToolbarH + kHoverH;

    explicit OpenPSS480AudioProcessorEditor(OpenPSS480AudioProcessor& p);
    ~OpenPSS480AudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    // FileDragAndDropTarget (ROM .zip/.bin/.rom and MIDI .syx / patches)
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    // Computer QWERTY keyboard note playing (gated by Extended Settings toggle)
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

    pss480ui::PSS480Panel& panel() { return panel_; }
    void refreshUiNow() { timerCallback(); }
    void setBrowserOverlayVisible(bool show);
    void setSettingsOverlayVisible(bool show);
    void setFmEditorOverlayVisible(bool show);

private:
    void timerCallback() override;
    void stopBrowserAudition();
    void releaseAllQwertyNotes();
    void applyUiPreferences(const suite::ExtendedSettings& s);
    void togglePatchBrowserOverlay();
    void toggleExtendedSettingsOverlay();
    void toggleFmEditorOverlay();

    OpenPSS480AudioProcessor& processor_;
    pss480ui::PSS480Panel panel_;
    std::unique_ptr<suite::SuiteToolbar> suiteToolbar_;
    suite::HoverInfoBar hoverBar_;
    std::unique_ptr<suite::PatchBrowserComponent> patchBrowser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsDialog_;
    std::unique_ptr<Pss480FmEditorOverlay> fmOverlay_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{ this, 500 };

    suite::UiTheme uiTheme_ = suite::UiTheme::Original;
    bool qwertyEnabled_ = false;
    bool showHoverBar_ = true;
    bool wasLearning_ = false;
    bool dragHover_ = false;
    bool auditionActive_ = false;
    int qwertyOctaveOffset_ = 0;
    std::array<int, 25> qwertyHeldNote_{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenPSS480AudioProcessorEditor)
};
