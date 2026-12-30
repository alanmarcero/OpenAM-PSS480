#include <cstddef>
#include "PluginEditor.h"
#include "hw/PSS480Catalog.h"
#include <algorithm>
#include <cmath>

namespace {

struct QwertyNoteMap {
    int keyCode;
    int baseMidiNote;
};

constexpr QwertyNoteMap kQwertyMap[25] = {
    { 'Z', 48 }, { 'S', 49 }, { 'X', 50 }, { 'D', 51 }, { 'C', 52 },
    { 'V', 53 }, { 'G', 54 }, { 'B', 55 }, { 'H', 56 }, { 'N', 57 },
    { 'J', 58 }, { 'M', 59 },
    { 'Q', 60 }, { '2', 61 }, { 'W', 62 }, { '3', 63 }, { 'E', 64 },
    { 'R', 65 }, { '5', 66 }, { 'T', 67 }, { '6', 68 }, { 'Y', 69 },
    { '7', 70 }, { 'U', 71 }, { 'I', 72 }
};

struct FmParamBtnDef {
    const char* label;
    int row;
    int col;
};

constexpr FmParamBtnDef kFmParamDefs[6] = {
    { "ATTACK",   5, 0 },
    { "DECAY",    5, 1 },
    { "FREQUENCY",  5, 2 },
    { "F.B. LEVEL", 5, 4 },
    { "MODUL",    5, 5 },
    { "LEVEL",    5, 3 }
};

} // namespace

// ============================================================================
// Phase 3: Interactive 2-Op YM3420 FM & Digital Synthesizer Editor Overlay
// ============================================================================
Pss480FmEditorOverlay::Pss480FmEditorOverlay(OpenPSS480AudioProcessor& proc, std::function<void()> onClose)
    : proc_(proc), onClose_(std::move(onClose)) {
    closeBtn_.setTooltip("Close YM3420 2-Op FM Editor (Esc)");
    closeBtn_.onClick = [this] { if (onClose_) onClose_(); };
    addAndMakeVisible(closeBtn_);

    for (size_t i = 0; i < paramBtns_.size(); ++i) {
        paramBtns_[i].setButtonText(kFmParamDefs[i].label);
        paramBtns_[i].setTooltip(juce::String("Select ") + kFmParamDefs[i].label + " FM parameter for editing");
        paramBtns_[i].onClick = [this, i] {
            proc_.pressPanelButtonPulse(kFmParamDefs[i].row, kFmParamDefs[i].col, 65);
        };
        addAndMakeVisible(paramBtns_[i]);
    }
    valDownBtn_.setTooltip("Decrement active FM parameter value");
    valUpBtn_.setTooltip("Increment active FM parameter value");
    valResetBtn_.setTooltip("Reset active FM parameter to voice default");
    auditionBtn_.setTooltip("Audition Cmaj9 test chord");
    valDownBtn_.onClick = [this] { proc_.pressKeyMatrixPulse(10, 7, 130); };
    valUpBtn_.onClick = [this] { proc_.pressKeyMatrixPulse(10, 6, 130); };
    valResetBtn_.onClick = [this] {
        proc_.pressKeyMatrixPulse(10, 6, 95);
        proc_.pressKeyMatrixPulse(10, 7, 95);
    };
    auditionBtn_.onClick = [this] { proc_.sendTestChord(); };
    addAndMakeVisible(valDownBtn_);
    addAndMakeVisible(valUpBtn_);
    addAndMakeVisible(valResetBtn_);
    addAndMakeVisible(auditionBtn_);

    for (size_t i = 0; i < storeBtns_.size(); ++i) {
        storeBtns_[i].setButtonText("STORE B" + juce::String(int(i + 1)));
        storeBtns_[i].setTooltip("Store current edited FM voice to User Bank " + juce::String(int(i + 1)));
        storeBtns_[i].onClick = [this, i] { proc_.triggerStoreToBank(int(i)); };
        addAndMakeVisible(storeBtns_[i]);
    }
}

void Pss480FmEditorOverlay::refreshFromTelemetry(const OpenPSS480AudioProcessor::Telemetry& t) {
    lastTel_ = t;
    repaint();
}

void Pss480FmEditorOverlay::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xE80C1015));
    auto card = getLocalBounds().reduced(24).toFloat();
    g.setColour(juce::Colour(0xFF171D26));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(juce::Colour(0xFF4ECBB8));
    g.drawRoundedRectangle(card, 10.0f, 1.5f);

    g.setColour(juce::Colours::white);
    g.setFont(juce::Font(juce::FontOptions(17.0f).withStyle("Bold")));
    g.drawText("YM3420 (OPU) 2-Operator FM & Digital Synthesizer Editor",
               static_cast<int>(card.getX() + 18), static_cast<int>(card.getY() + 12), 540, 24,
               juce::Justification::centredLeft);

    g.setColour(juce::Colour(0xFFA7B4C4));
    g.setFont(juce::Font(juce::FontOptions(11.5f)));
    const int vIdx = std::clamp(lastTel_.voiceNumber, 0, 99);
    const juce::String vName = (lastTel_.voiceNumber >= 100)
        ? ("User Bank " + juce::String(lastTel_.voiceNumber - 99))
        : (juce::String(vIdx).paddedLeft('0', 2) + " " + juce::String(pss480::kVoiceNames[vIdx]));
    g.drawText("Active Voice: " + vName + "   |   Active FM Voices: " + juce::String(lastTel_.activeFmVoices)
                   + "/24   |   Tempo: " + juce::String(lastTel_.tempoBpm) + " BPM   |   Multi-Out Buses: Main + FM Synth + RYP7 Drums",
               static_cast<int>(card.getX() + 18), static_cast<int>(card.getY() + 38),
               static_cast<int>(card.getWidth() - 120), 18, juce::Justification::centredLeft);

    // Live 24-voice (2x12) FM carrier/modulator telemetry bar deck
    auto deck = card.reduced(18.0f).withTop(card.getY() + 150.0f).withBottom(card.getBottom() - 78.0f);
    g.setColour(juce::Colour(0xFF0E1319));
    g.fillRoundedRectangle(deck, 6.0f);
    g.setColour(juce::Colour(0xFF2D3846));
    g.drawRoundedRectangle(deck, 6.0f, 1.0f);

    const float colW = deck.getWidth() / 12.0f;
    const float rowH = (deck.getHeight() - 16.0f) * 0.5f;
    int idx = 0;
    std::for_each(lastTel_.fmVoices.begin(), lastTel_.fmVoices.end(), [&](const auto& v) {
        const int row = idx / 12;
        const int col = idx % 12;
        auto cell = juce::Rectangle<float>(deck.getX() + col * colW + 4.0f,
                                           deck.getY() + 6.0f + row * (rowH + 4.0f),
                                           colW - 8.0f, rowH - 2.0f);
        g.setColour(v.keyOn ? juce::Colour(0xFF1A2A2D) : juce::Colour(0xFF131820));
        g.fillRoundedRectangle(cell, 4.0f);
        g.setColour(juce::Colour(0xFF8A98A8));
        g.setFont(juce::Font(juce::FontOptions(10.0f).withStyle("Bold")));
        g.drawText("V" + juce::String(idx + 1), cell.removeFromTop(14.0f).toNearestInt(), juce::Justification::centred);

        auto meterArea = cell.reduced(6.0f, 3.0f);
        auto modBar = meterArea.removeFromLeft(meterArea.getWidth() * 0.45f);
        meterArea.removeFromLeft(4.0f);
        auto carBar = meterArea;

        auto drawBar = [&](juce::Rectangle<float> r, float lvl, juce::Colour barCol) {
            g.setColour(juce::Colour(0xFF222A33));
            g.fillRoundedRectangle(r, 2.0f);
            const float h = r.getHeight() * std::clamp(lvl, 0.0f, 1.0f);
            g.setColour(barCol);
            g.fillRoundedRectangle(r.withTop(r.getBottom() - h), 2.0f);
        };
        drawBar(modBar, v.modEnvLevel, juce::Colour(0xFFE6BA3C));
        drawBar(carBar, v.carEnvLevel, juce::Colour(0xFF4ECBB8));
        ++idx;
    });

    g.setColour(juce::Colour(0xFF8A98A8));
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.drawText("Gold = Modulator EG | Mint = Carrier EG | Tip: Drag MID/WAV from top bar straight into your DAW timeline.",
               static_cast<int>(card.getX() + 18), static_cast<int>(card.getBottom() - 26),
               static_cast<int>(card.getWidth() - 36), 18, juce::Justification::centredLeft);
}

void Pss480FmEditorOverlay::resized() {
    auto card = getLocalBounds().reduced(24);
    closeBtn_.setBounds(card.getRight() - 84, card.getY() + 12, 68, 24);

    auto row1 = juce::Rectangle<int>(card.getX() + 18, card.getY() + 68, card.getWidth() - 36, 30);
    const int pw = (row1.getWidth() - 5 * 6) / 6;
    for (size_t i = 0; i < paramBtns_.size(); ++i)
        paramBtns_[i].setBounds(row1.getX() + int(i) * (pw + 6), row1.getY(), pw, 28);

    auto row2 = juce::Rectangle<int>(card.getX() + 18, card.getY() + 106, card.getWidth() - 36, 28);
    valDownBtn_.setBounds(row2.removeFromLeft(110)); row2.removeFromLeft(8);
    valUpBtn_.setBounds(row2.removeFromLeft(110)); row2.removeFromLeft(8);
    valResetBtn_.setBounds(row2.removeFromLeft(100)); row2.removeFromLeft(14);
    auditionBtn_.setBounds(row2.removeFromLeft(140));

    auto botRow = juce::Rectangle<int>(card.getX() + 18, card.getBottom() - 64, card.getWidth() - 36, 28);
    const int sw = 104;
    for (size_t i = 0; i < storeBtns_.size(); ++i)
        storeBtns_[i].setBounds(botRow.getX() + int(i) * (sw + 8), botRow.getY(), sw, 26);
}

// ============================================================================
// Main OpenPSS480AudioProcessorEditor
// ============================================================================
OpenPSS480AudioProcessorEditor::OpenPSS480AudioProcessorEditor(OpenPSS480AudioProcessor& p)
    : AudioProcessorEditor(&p), processor_(p), panel_(p) {
    qwertyHeldNote_.fill(-1);
    setWantsKeyboardFocus(false);
    addAndMakeVisible(panel_);
    addAndMakeVisible(hoverBar_);

    panel_.onHoverInfo = [this](const juce::String& n, const juce::String& v, int cc, bool lck, bool lrn, const juce::String& d) {
        if (processor_.midiCc().isLearning()) {
            hoverBar_.setInfo(processor_.midiCc().learningDisplayName(), "", -1, false, true,
                              "Listening for incoming MIDI CC (Esc or click banner to cancel)");
            return;
        }
        if (n.isEmpty()) {
            hoverBar_.clearInfo();
            return;
        }
        hoverBar_.setInfo(n, v, cc, lck, lrn, d);
    };

    suite::SuiteToolbar::Callbacks cb;
    cb.onPrevPatch = [this] {
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 99) % 100);
    };
    cb.onNextPatch = [this] {
        const int cur = processor_.getCurrentProgram();
        processor_.setCurrentProgram((cur + 1) % 100);
    };
    cb.onOpenBrowser = [this] { togglePatchBrowserOverlay(); };
    cb.onUndo = [this] { processor_.performUndo(); };
    cb.onRedo = [this] { processor_.performRedo(); };
    cb.onSelectAb = [this](int slot) { processor_.selectAbSlot(slot); };
    cb.onCopyAb = [this] { processor_.copyActiveAbSlot(); };
    cb.onPanic = [this] {
        auditionActive_ = false;
        panel_.releasePerformanceInputs();
        releaseAllQwertyNotes();
        processor_.setPitchWheel(0.0f);
        processor_.allNotesOff();
    };
    cb.onMasterVolumeChanged = [this](float db) {
        auto s = processor_.getExtendedSettings();
        s.rt.masterVolumeDb = db;
        processor_.applyExtendedSettings(s);
    };
    cb.onLimiterModeChanged = [this](int mode) {
        auto s = processor_.getExtendedSettings();
        s.rt.limiterMode = mode;
        processor_.applyExtendedSettings(s);
    };
    cb.onMasterLockToggled = [this](bool locked) {
        auto s = processor_.getExtendedSettings();
        s.rt.lockMasterSection = locked;
        processor_.applyExtendedSettings(s);
    };
    cb.onRenderWav = [this]() -> juce::File { return processor_.renderPreviewWav(); };
    cb.onRenderMidi = [this]() -> juce::File { return processor_.renderSeqMidiClip(); };
    cb.onTogglePostFx = [this] { toggleFmEditorOverlay(); };
    cb.onZoomSelected = [this](float factor) {
        if (factor <= 0.0f) {
            if (auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
                const auto area = disp->userArea;
                factor = std::min(static_cast<float>(area.getWidth() - 40) / static_cast<float>(kWidth),
                                  static_cast<float>(area.getHeight() - 60) / static_cast<float>(kHeight));
            } else {
                factor = 1.0f;
            }
        }
        factor = std::clamp(factor, 0.5f, 2.0f);
        setSize(juce::roundToInt(kWidth * factor), juce::roundToInt(kHeight * factor));
    };
    cb.onOpenSettings = [this] { toggleExtendedSettingsOverlay(); };

    suiteToolbar_ = std::make_unique<suite::SuiteToolbar>(std::move(cb), true, true, false);
    suiteToolbar_->setPostFxTooltip("Toggle YM3420 2-Op FM & Digital Synthesizer Editor");
    suiteToolbar_->setTheme(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF4ECBB8)));
    addAndMakeVisible(*suiteToolbar_);

    applyUiPreferences(processor_.getExtendedSettings());

    setResizable(true, true);
    if (auto* c = getConstrainer()) {
        c->setFixedAspectRatio(static_cast<double>(kWidth) / static_cast<double>(kHeight));
        c->setMinimumSize(660, 384);
        c->setMaximumSize(2640, 1536);
    }

    const int sw = processor_.savedEditorWidth();
    const int sh = processor_.savedEditorHeight();
    if (sw >= 660 && sh >= 384) setSize(sw, sh);
    else                        setSize(kWidth, kHeight);

    // Show the current patch before the first timer tick.
    timerCallback();
    startTimerHz(30);
}

OpenPSS480AudioProcessorEditor::~OpenPSS480AudioProcessorEditor() {
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    stopBrowserAudition();
    panel_.releasePerformanceInputs();
    releaseAllQwertyNotes();
    fileChooser_.reset();
    fmOverlay_.reset();
    patchBrowser_.reset();
    settingsDialog_.reset();
    suiteToolbar_.reset();
}

void OpenPSS480AudioProcessorEditor::stopBrowserAudition() {
    if (!auditionActive_)
        return;
    auditionActive_ = false;
    processor_.allNotesOff();
}

void OpenPSS480AudioProcessorEditor::applyUiPreferences(const suite::ExtendedSettings& s) {
    uiTheme_ = s.theme;
    qwertyEnabled_ = s.qwertyCaptureEnabled;
    showHoverBar_ = s.hoverBarEnabled;
    setWantsKeyboardFocus(qwertyEnabled_);
    panel_.setScrollWheelEnabled(s.scrollWheelEnabled);
    tooltipWindow_.setMillisecondsBeforeTipAppears(s.tooltipsEnabled ? 500 : 1000000);
    hoverBar_.setVisible(showHoverBar_);
    const auto th = suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF4ECBB8));
    if (suiteToolbar_) suiteToolbar_->setTheme(th);
    hoverBar_.setTheme(th);
    resized();
    repaint();
}

void OpenPSS480AudioProcessorEditor::setBrowserOverlayVisible(bool show) {
    if (show && !patchBrowser_) {
        togglePatchBrowserOverlay();
        return;
    }
    if (!show && patchBrowser_) {
        stopBrowserAudition();
        patchBrowser_.reset();
        repaint();
    }
}

void OpenPSS480AudioProcessorEditor::setSettingsOverlayVisible(bool show) {
    if (show && !settingsDialog_) {
        toggleExtendedSettingsOverlay();
        return;
    }
    if (!show && settingsDialog_) {
        settingsDialog_.reset();
        repaint();
    }
}

void OpenPSS480AudioProcessorEditor::setFmEditorOverlayVisible(bool show) {
    if (show && !fmOverlay_) {
        toggleFmEditorOverlay();
        return;
    }
    if (!show && fmOverlay_) {
        fmOverlay_.reset();
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
        repaint();
    }
}

void OpenPSS480AudioProcessorEditor::togglePatchBrowserOverlay() {
    if (patchBrowser_) {
        stopBrowserAudition();
        patchBrowser_.reset();
        repaint();
        return;
    }
    panel_.releasePerformanceInputs();
    releaseAllQwertyNotes();
    settingsDialog_.reset();
    fmOverlay_.reset();
    if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
    processor_.rebuildPatchManagerBanks();

    suite::PatchBrowserComponent::Callbacks cb;
    cb.onLoadPatch = [this](const suite::PatchRecord& r) { processor_.loadPatchRecord(r); };
    cb.onAutoAudition = [this] {
        auditionActive_ = true;
        processor_.sendTestChord();
    };
    cb.onStopAudition = [this] { stopBrowserAudition(); };
    cb.onSavePatch = [this](const juce::String& n, const juce::String&) {
        const auto bankId = patchBrowser_ ? patchBrowser_->selectedBankId() : juce::String();
        processor_.saveCurrentPatchToUserBank(n, bankId.startsWith("user_") ? bankId : "user_default");
        if (patchBrowser_) patchBrowser_->reload();
    };
    cb.onSavePatchAs = cb.onSavePatch;
    cb.onRevertPatch = [this] { processor_.revertToSavedPatch(); };
    cb.onInitPatch = [this] { processor_.initPatch(); };
    cb.onMutatePatch = [this](float amt) { processor_.mutateCurrentPatch(amt); };
    cb.onCopyPatch = [this] { processor_.copyPatchToClipboard(); };
    cb.onPastePatch = [this] { processor_.pastePatchFromClipboard(); };
    cb.onImportFiles = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Import PSS-480 Patches / SysEx / ZIP",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory),
            "*.syx;*.pss480patch;*.zip;*.bin;*.rom");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectMultipleItems,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      for (const auto& f : fc.getResults()) safe->processor_.importPatchFile(f);
                                      safe->processor_.rebuildPatchManagerBanks();
                                      if (safe->patchBrowser_) safe->patchBrowser_->reload();
                                  });
    };
    cb.onExportSyx = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-480 Voice SysEx (.syx)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss480_voice.syx"),
            "*.syx");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) safe->processor_.exportVoiceSysex(f);
                                  });
    };
    cb.onExportZip = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Export PSS-480 Patch Pack (.zip)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OpenAM-PSS480-Pack.zip"),
            "*.zip");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) safe->processor_.exportPatchPackZip(f);
                                  });
    };
    cb.onCreateUserBank = [this](const juce::String& n) {
        processor_.createUserPatchBank(n);
        if (patchBrowser_) patchBrowser_->reload();
    };
    cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) {
        processor_.renameUserPatchBank(id, n);
        if (patchBrowser_) patchBrowser_->reload();
    };
    cb.onDuplicateUserBank = [this](const juce::String& id) {
        processor_.duplicateUserPatchBank(id);
        if (patchBrowser_) patchBrowser_->reload();
    };
    cb.onDeleteUserBank = [this](const juce::String& id) {
        processor_.deleteUserPatchBank(id);
        if (patchBrowser_) patchBrowser_->reload();
    };
    cb.onRescan = [this] { processor_.rebuildPatchManagerBanks(); };
    cb.onClose = [this] { stopBrowserAudition(); patchBrowser_.reset(); repaint(); };

    patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(processor_.patchManager(), std::move(cb));
    addAndMakeVisible(*patchBrowser_);
    resized();
}

void OpenPSS480AudioProcessorEditor::toggleExtendedSettingsOverlay() {
    if (settingsDialog_) {
        settingsDialog_.reset();
        repaint();
        return;
    }
    stopBrowserAudition();
    panel_.releasePerformanceInputs();
    releaseAllQwertyNotes();
    patchBrowser_.reset();
    fmOverlay_.reset();
    if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);

    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& next) {
        processor_.applyExtendedSettings(next);
        applyUiPreferences(next);
    };
    cb.onSaveDefaults = [this]() {
        processor_.getExtendedSettings().saveDefaults("OpenAM-PSS480");
    };
    cb.onClose = [this] { settingsDialog_.reset(); repaint(); };

    auto romInfo = processor_.buildHardwareRomInfo();
    romInfo.onBrowseRom = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Select PSS-480 / PSS-580 ROM (.zip, .bin, .rom) or SysEx (.syx)",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory),
            "*.zip;*.bin;*.rom;*.syx");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile()) {
                                          juce::String msg;
                                          const bool ok = safe->processor_.loadRomFile(f, msg);
                                          safe->panel_.showStatusToast(msg, !ok);
                                      }
                                  });
    };
    romInfo.onBackupNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Save PSS-480 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("pss480_sram.bin"),
            "*.bin");
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f != juce::File()) safe->processor_.exportNvramBackup(f);
                                  });
    };
    romInfo.onRestoreNvram = [this] {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Restore PSS-480 8KB SRAM Backup",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.bin");
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<OpenPSS480AudioProcessorEditor>(this)](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile()) safe->processor_.importNvramBackup(f);
                                  });
    };

    suite::ExtendedSettingsCapabilities caps;
    caps.showQuality = false;
    caps.showSafetyBuffer = false;
    caps.showMulticore = false;
    caps.showOpenGl = false;
    caps.showAftertouchCurve = false;
    caps.showPitchBendOverride = false;
    caps.showMpe = false;
    caps.showMacros = false;
    caps.showTuningControls = false;
    caps.showVoiceControls = false;
    caps.showVintageDrift = false;
    caps.showVoiceSpread = false;
    caps.showAuthenticDac = false;
    caps.showKeyboardToggle = false;
    caps.showPostFxTab = false;

    settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
        processor_.getExtendedSettings(), &processor_.midiCc(),
        &processor_.mtsClient(), romInfo, std::move(cb), "OpenAM-PSS480", std::move(caps));
    addAndMakeVisible(*settingsDialog_);
    resized();
}

void OpenPSS480AudioProcessorEditor::toggleFmEditorOverlay() {
    if (fmOverlay_) {
        fmOverlay_.reset();
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
        repaint();
        return;
    }
    stopBrowserAudition();
    panel_.releasePerformanceInputs();
    releaseAllQwertyNotes();
    patchBrowser_.reset();
    settingsDialog_.reset();
    fmOverlay_ = std::make_unique<Pss480FmEditorOverlay>(processor_, [this] {
        fmOverlay_.reset();
        if (suiteToolbar_) suiteToolbar_->setPostFxActive(false);
        repaint();
    });
    fmOverlay_->refreshFromTelemetry(processor_.getTelemetry());
    addAndMakeVisible(*fmOverlay_);
    if (suiteToolbar_) suiteToolbar_->setPostFxActive(true);
    resized();
}

void OpenPSS480AudioProcessorEditor::timerCallback() {
    panel_.refreshTelemetry();
    if (processor_.midiCc().isLearning()) {
        hoverBar_.setInfo(processor_.midiCc().learningDisplayName(), "", -1, false, true,
                          "Listening for incoming MIDI CC (Esc or click banner to cancel)");
        wasLearning_ = true;
    }
    if (!processor_.midiCc().isLearning() && wasLearning_) {
        wasLearning_ = false;
        hoverBar_.clearInfo();
    }
    const auto t = panel_.isPreviewTelemetryActive() ? panel_.activeTelemetry() : processor_.getTelemetry();
    if (fmOverlay_) fmOverlay_->refreshFromTelemetry(t);

    if (suiteToolbar_) {
        const juce::String vName = (t.voiceNumber >= 100 && t.voiceNumber <= 104)
            ? ("User Bank " + juce::String(t.voiceNumber - 99))
            : processor_.getProgramName(std::clamp(t.voiceNumber, 0, 99));
        suiteToolbar_->setPatchDisplay(vName.isNotEmpty() ? vName : "00 Synth Brass", processor_.isPatchDirty());
        suiteToolbar_->setUndoState(processor_.canUndo(), processor_.canRedo());
        suiteToolbar_->setAbState(processor_.abActiveSlot());
        const auto& s = processor_.getExtendedSettings();
        suiteToolbar_->setMasterState(s.rt.masterVolumeDb, s.rt.limiterMode, s.rt.lockMasterSection);
        suiteToolbar_->updateTelemetry(t.meterL, t.meterR, t.limiterGrDb, t.clipped, t.activeFmVoices, t.cpuLoadPct);
    }
}

void OpenPSS480AudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(suite::ToolbarTheme::forTheme(uiTheme_, juce::Colour(0xFF4ECBB8)).bg);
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
    g.drawText("DROP PSS-480 / PSS-580 ROM (.ZIP / .BIN) OR SYSEX (.SYX)",
               b.toNearestInt(), juce::Justification::centred);
}

void OpenPSS480AudioProcessorEditor::resized() {
    processor_.setSavedEditorSize(getWidth(), getHeight());
    auto area = getLocalBounds();
    if (suiteToolbar_) suiteToolbar_->setBounds(area.removeFromTop(kToolbarH));
    if (showHoverBar_) hoverBar_.setBounds(area.removeFromBottom(kHoverH));
    else               hoverBar_.setBounds(0, 0, 0, 0);

    const float sx = static_cast<float>(area.getWidth()) / static_cast<float>(pss480ui::PSS480Panel::kLogicalW);
    const float sy = static_cast<float>(area.getHeight()) / static_cast<float>(pss480ui::PSS480Panel::kLogicalH);
    const float scale = std::max(0.1f, std::min(sx, sy));

    panel_.setBounds(0, 0, pss480ui::PSS480Panel::kLogicalW, pss480ui::PSS480Panel::kLogicalH);
    const float tx = static_cast<float>(area.getX()) + (static_cast<float>(area.getWidth()) - pss480ui::PSS480Panel::kLogicalW * scale) * 0.5f;
    const float ty = static_cast<float>(area.getY()) + (static_cast<float>(area.getHeight()) - pss480ui::PSS480Panel::kLogicalH * scale) * 0.5f;
    panel_.setTransform(juce::AffineTransform::scale(scale).translated(tx, ty));

    auto overlayArea = getLocalBounds().withTrimmedTop(kToolbarH);
    auto fitOverlay = [&](juce::Component* ov, int minW, int minH) {
        if (ov == nullptr) return;
        const float osx = overlayArea.getWidth() < minW
            ? static_cast<float>(overlayArea.getWidth()) / static_cast<float>(minW) : 1.0f;
        const float osy = overlayArea.getHeight() < minH
            ? static_cast<float>(overlayArea.getHeight()) / static_cast<float>(minH) : 1.0f;
        const float os = std::min(osx, osy);
        if (os < 0.999f) {
            const int ow = static_cast<int>(std::floor(static_cast<float>(overlayArea.getWidth()) / os));
            const int oh = static_cast<int>(std::floor(static_cast<float>(overlayArea.getHeight()) / os));
            ov->setTransform({});
            ov->setBounds(0, 0, ow, oh);
            ov->setTransform(juce::AffineTransform::scale(os).translated(
                static_cast<float>(overlayArea.getX()), static_cast<float>(overlayArea.getY())));
            return;
        }
        ov->setTransform({});
        ov->setBounds(overlayArea);
    };
    fitOverlay(patchBrowser_.get(), 760, 440);
    fitOverlay(settingsDialog_.get(), 760, 440);
    fitOverlay(fmOverlay_.get(), 760, 440);
}

bool OpenPSS480AudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".zip" || ext == ".bin" || ext == ".rom" || ext == ".syx" || ext == ".pss480patch") return true;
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
            lastMsg = msg;
        } else if (processor_.importPatchFile(juce::File(f))) {
            anyOk = true;
            lastMsg = "Imported patch: " + juce::File(f).getFileName();
        } else {
            lastMsg = msg;
        }
    }
    panel_.showStatusToast(lastMsg.isNotEmpty() ? lastMsg : "No valid PSS-480 ROM or patch found", !anyOk);
    panel_.refreshTelemetry();
    repaint();
}

void OpenPSS480AudioProcessorEditor::releaseAllQwertyNotes() {
    for (size_t i = 0; i < qwertyHeldNote_.size(); ++i) {
        const int note = qwertyHeldNote_[i];
        if (note < 0)
            continue;
        qwertyHeldNote_[i] = -1;
        processor_.setKeyboardNote(note, false);
    }
}

bool OpenPSS480AudioProcessorEditor::keyPressed(const juce::KeyPress& key) {
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return false;
    const bool overlayOpen = patchBrowser_ != nullptr || settingsDialog_ != nullptr || fmOverlay_ != nullptr;
    const bool textInputActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    if (key == juce::KeyPress::escapeKey) {
        if (processor_.midiCc().isLearning()) { processor_.midiCc().cancelLearn(); return true; }
        if (patchBrowser_) { setBrowserOverlayVisible(false); return true; }
        if (settingsDialog_) { setSettingsOverlayVisible(false); return true; }
        if (fmOverlay_) { setFmEditorOverlayVisible(false); return true; }
        stopBrowserAudition();
        panel_.releasePerformanceInputs();
        releaseAllQwertyNotes();
        processor_.setPitchWheel(0.0f);
        processor_.allNotesOff();
        return true;
    }
    if (overlayOpen || textInputActive)
        return false;
    if (key.getModifiers().isCommandDown()) {
        if (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z') {
            if (key.getModifiers().isShiftDown()) processor_.performRedo();
            if (!key.getModifiers().isShiftDown()) processor_.performUndo();
            return true;
        }
    }
    if (!qwertyEnabled_) return false;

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
    for (size_t i = 0; i < qwertyHeldNote_.size(); ++i) {
        const int held = qwertyHeldNote_[i];
        if (held >= 0 && !juce::KeyPress::isKeyCurrentlyDown(kQwertyMap[i].keyCode)) {
            qwertyHeldNote_[i] = -1;
            processor_.setKeyboardNote(held, false);
            handled = true;
        }
    }
    const auto mods = juce::ModifierKeys::getCurrentModifiersRealtime();
    const bool overlayOpen = patchBrowser_ != nullptr || settingsDialog_ != nullptr || fmOverlay_ != nullptr;
    const bool textOrModalActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr
        || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
    if (!qwertyEnabled_ || overlayOpen || textOrModalActive
        || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) {
        releaseAllQwertyNotes();
        return handled;
    }
    for (size_t i = 0; i < qwertyHeldNote_.size(); ++i) {
        if (qwertyHeldNote_[i] >= 0 || !juce::KeyPress::isKeyCurrentlyDown(kQwertyMap[i].keyCode))
            continue;
        const int note = kQwertyMap[i].baseMidiNote + qwertyOctaveOffset_ * 12;
        if (note >= 36 && note <= 84) {
            qwertyHeldNote_[i] = note;
            processor_.setKeyboardNote(note, true);
            handled = true;
        }
    }
    return handled;
}

void OpenPSS480AudioProcessorEditor::focusLost(FocusChangeType) {
    releaseAllQwertyNotes();
}
