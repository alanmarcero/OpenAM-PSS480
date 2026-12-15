#include "PluginEditor.h"
#include <algorithm>

namespace {

struct QwertyNoteMap {
    int keyCode;
    int baseMidiNote;
};

// Standard 2-octave synth QWERTY layout (lower row C3..C4, upper row C4..C5)
constexpr QwertyNoteMap kQwertyMap[26] = {
    { 'Z', 48 }, { 'S', 49 }, { 'X', 50 }, { 'D', 51 }, { 'C', 52 },
    { 'V', 53 }, { 'G', 54 }, { 'B', 55 }, { 'H', 56 }, { 'N', 57 },
    { 'J', 58 }, { 'M', 59 }, { ',', 60 },
    { 'Q', 60 }, { '2', 61 }, { 'W', 62 }, { '3', 63 }, { 'E', 64 },
    { 'R', 65 }, { '5', 66 }, { 'T', 67 }, { '6', 68 }, { 'Y', 69 },
    { '7', 70 }, { 'U', 71 }, { 'I', 72 }
};

} // namespace

OpenPSS480AudioProcessorEditor::OpenPSS480AudioProcessorEditor(OpenPSS480AudioProcessor& p)
    : AudioProcessorEditor(&p), processor_(p), panel_(p) {
    setWantsKeyboardFocus(true);
    addAndMakeVisible(panel_);

    setResizable(true, true);
    if (auto* c = getConstrainer()) {
        c->setFixedAspectRatio(static_cast<double>(pss480ui::PSS480Panel::kLogicalW) /
                               static_cast<double>(pss480ui::PSS480Panel::kLogicalH));
        c->setMinimumSize(990, 540);
        c->setMaximumSize(2640, 1440);
    }

    setSize(pss480ui::PSS480Panel::kLogicalW, pss480ui::PSS480Panel::kLogicalH);
    startTimerHz(30);
}

OpenPSS480AudioProcessorEditor::~OpenPSS480AudioProcessorEditor() {
    stopTimer();
    releaseAllQwertyNotes();
}

void OpenPSS480AudioProcessorEditor::timerCallback() {
    panel_.refreshTelemetry();
}

void OpenPSS480AudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xFF17191C));
}

void OpenPSS480AudioProcessorEditor::paintOverChildren(juce::Graphics& g) {
    if (!dragHover_) return;
    const auto b = getLocalBounds().toFloat().reduced(8.0f);
    g.setColour(juce::Colour(0xCC0D1012));
    g.fillRoundedRectangle(b, 10.0f);
    g.setColour(juce::Colour(0xFF4ECBB8));
    g.drawRoundedRectangle(b, 10.0f, 2.5f);

    g.setFont(juce::Font(juce::FontOptions(22.0f).withStyle("Bold")));
    g.setColour(juce::Colours::white);
    g.drawText("DROP YAMAHA PSS-480 / PSS-580 ROM (.ZIP / .BIN) OR SYSEX (.SYX)",
               b.toNearestInt(), juce::Justification::centred);
}

void OpenPSS480AudioProcessorEditor::resized() {
    const float sx = static_cast<float>(getWidth()) / static_cast<float>(pss480ui::PSS480Panel::kLogicalW);
    const float sy = static_cast<float>(getHeight()) / static_cast<float>(pss480ui::PSS480Panel::kLogicalH);
    const float scale = std::min(sx, sy);

    panel_.setBounds(0, 0, pss480ui::PSS480Panel::kLogicalW, pss480ui::PSS480Panel::kLogicalH);
    const float tx = (static_cast<float>(getWidth()) - pss480ui::PSS480Panel::kLogicalW * scale) * 0.5f;
    const float ty = (static_cast<float>(getHeight()) - pss480ui::PSS480Panel::kLogicalH * scale) * 0.5f;
    panel_.setTransform(juce::AffineTransform::scale(scale).translated(tx, ty));
}

bool OpenPSS480AudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".zip" || ext == ".bin" || ext == ".rom" || ext == ".syx") return true;
    }
    return false;
}

void OpenPSS480AudioProcessorEditor::fileDragEnter(const juce::StringArray&, int, int) {
    dragHover_ = true;
    repaint();
}

void OpenPSS480AudioProcessorEditor::fileDragExit(const juce::StringArray&) {
    dragHover_ = false;
    repaint();
}

void OpenPSS480AudioProcessorEditor::filesDropped(const juce::StringArray& files, int, int) {
    dragHover_ = false;
    juce::String lastMsg;
    bool anyOk = false;
    for (const auto& f : files) {
        juce::String msg;
        if (processor_.loadRomFile(juce::File(f), msg)) {
            anyOk = true;
        }
        lastMsg = msg;
    }
    panel_.showStatusToast(lastMsg.isNotEmpty() ? lastMsg : "No valid PSS-480 ROM found", !anyOk);
    panel_.refreshTelemetry();
    repaint();
}

void OpenPSS480AudioProcessorEditor::releaseAllQwertyNotes() {
    for (int i = 0; i < 26; ++i) {
        if (qwertyKeyHeld_[i]) {
            const int note = kQwertyMap[i].baseMidiNote + qwertyOctaveOffset_ * 12;
            processor_.setKeyboardNote(note, false);
            qwertyKeyHeld_[i] = false;
        }
    }
}

bool OpenPSS480AudioProcessorEditor::keyPressed(const juce::KeyPress& key) {
    const int ch = key.getTextCharacter();
    if (ch == '[') {
        releaseAllQwertyNotes();
        qwertyOctaveOffset_ = std::max(-1, qwertyOctaveOffset_ - 1);
        panel_.showStatusToast("QWERTY Octave: " + juce::String(qwertyOctaveOffset_ >= 0 ? "+" : "") + juce::String(qwertyOctaveOffset_));
        return true;
    }
    if (ch == ']') {
        releaseAllQwertyNotes();
        qwertyOctaveOffset_ = std::min(1, qwertyOctaveOffset_ + 1);
        panel_.showStatusToast("QWERTY Octave: " + juce::String(qwertyOctaveOffset_ >= 0 ? "+" : "") + juce::String(qwertyOctaveOffset_));
        return true;
    }
    return false;
}

bool OpenPSS480AudioProcessorEditor::keyStateChanged(bool /*isKeyDown*/) {
    bool handled = false;
    for (int i = 0; i < 26; ++i) {
        const bool downNow = juce::KeyPress::isKeyCurrentlyDown(kQwertyMap[i].keyCode);
        if (downNow != qwertyKeyHeld_[i]) {
            qwertyKeyHeld_[i] = downNow;
            const int note = kQwertyMap[i].baseMidiNote + qwertyOctaveOffset_ * 12;
            if (note >= 36 && note <= 84) {
                processor_.setKeyboardNote(note, downNow);
            }
            handled = true;
        }
    }
    return handled;
}

void OpenPSS480AudioProcessorEditor::focusLost(FocusChangeType) {
    releaseAllQwertyNotes();
}
