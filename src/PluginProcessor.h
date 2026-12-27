#pragma once
#include <cstddef>

#include "PssMidiOutput.h"
#include "hw/PSS480Board.h"
#include "suite/AbSlots.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"
#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class OpenPSS480AudioProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    static constexpr int kNumBoards = 2;
    static constexpr int kTotalFmVoices = pss480::YM3420Fm::kNumVoices * kNumBoards;

    OpenPSS480AudioProcessor();
    ~OpenPSS480AudioProcessor() override;

    // JUCE AudioProcessor interface
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-PSS480"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // Release rate 0 falls 60 dB in about 137 s, and the Symphonic chorus adds 10 ms.
    double getTailLengthSeconds() const override { return 138.0; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ROM / SysEx / NVRAM I/O
    bool autoDiscoverAndLoadRoms();
    bool loadRomFile(const juce::File& file, juce::String& outMessage);
    bool loadSysExFile(const juce::File& file, juce::String& outMessage);
    bool exportVoiceSysex(const juce::File& file);
    bool exportNvramBackup(const juce::File& file);
    bool importNvramBackup(const juce::File& file);
    bool hasProgramRom() const { return pgmLoaded_.load(std::memory_order_relaxed); }
    bool hasWaveRom() const { return waveLoaded_.load(std::memory_order_relaxed); }
    juce::String romStatusText() const;

    // Lock-free hardware input from UI
    void setPanelButton(int row, int col, bool down);
    void pressPanelButtonPulse(int row, int col, int holdMs = 55);
    void setKeyMatrixButton(int row, int col, bool down);
    void pressKeyMatrixPulse(int row, int col, int holdMs = 120);
    void setKeyboardNote(int midiNote, bool down);
    void setPitchWheel(float bipolarMinus1ToPlus1);
    void setModWheel(float unipolar0To1);
    void sendTestChord();
    void selectVoiceByNumber(int voice0to99);
    void selectRhythmByNumber(int rhythm0to99);
    void triggerStoreToBank(int bank0to4);
    void resetHardware(bool factoryClear);
    void allNotesOff();

    // Live UI telemetry snapshot (pure POD for lock-free TripleBuffer transport)
    struct Telemetry {
        bool pgmLoaded = false;
        bool waveLoaded = false;
        std::array<uint8_t, 12> latches{};
        int voiceNumber = 0;
        int rhythmNumber = 0;
        int tempoBpm = 120;
        int synthParam = 9;
        bool rhythmPlaying = false;
        bool stereoSymphonic = false;
        int activeFmVoices = 0;
        uint32_t activeDrumMask = 0;
        float meterL = 0.0f;
        float meterR = 0.0f;
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float cpuLoadPct = 0.0f;
        float pitchWheel = 0.0f;
        float modWheel = 0.0f;
        uint8_t pitchWheelAdc = 0x40;
        std::array<uint8_t, 32> activeVoiceBytes{};
        std::array<pss480::YM3420Fm::VoiceTelemetry, kTotalFmVoices> fmVoices{};
        std::array<float, 256> scope{};
        std::array<bool, 49> activeKeys{};
    };
    Telemetry getTelemetry() const;
    suite::HardwareRomInfo buildHardwareRomInfo() const;

    // Shared Suite Layer API
    MidiCcMapping& midiCc() { return midiCc_; }
    const suite::ExtendedSettings& getExtendedSettings() const noexcept { return extSettings_; }
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId);
    void revertToSavedPatch();
    void initPatch();
    void mutateCurrentPatch(float amount);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    bool importPatchFile(const juce::File& file);
    bool exportPatchPackZip(const juce::File& destZip);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);
    bool performUndo();
    bool performRedo();
    bool canUndo() const;
    bool canRedo() const;
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_relaxed); }
    juce::File renderPreviewWav();
    juce::File renderSeqMidiClip();

    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState apvts;

    // Test-only seam: hold the board lock so processBlock's try_to_lock misses.
    std::unique_lock<std::mutex> lockBoardForTest() { return std::unique_lock<std::mutex>(boardMutex_); }
    bool isPanelButtonDownForTest(int row, int col) const {
        std::lock_guard<std::mutex> lock(boardMutex_);
        return board_.isButtonDown(row, col);
    }
    bool isSecondaryBoardActiveForTest() const {
        std::lock_guard<std::mutex> lock(boardMutex_);
        return board2WasActive_;
    }
    std::array<int, kNumBoards> boardActiveVoiceCountsForTest() const {
        std::lock_guard<std::mutex> lock(boardMutex_);
        return { board_.fm().activeVoiceCount(), secondary_->board.fm().activeVoiceCount() };
    }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    struct PendingCmd {
        enum class Type : uint8_t {
            PanelButton,
            KeyMatrix,
            KeyNote,
            PitchWheel,
            MidiShort,
            Reset,
            Panic
        };
        Type type = Type::PanelButton;
        int a = 0;
        int b = 0;
        bool flag = false;
        int delaySamples = 0;
        uint8_t midiBytes[4]{};
        uint8_t midiLen = 0;
    };

    void timerCallback() override;
    void enqueueCmd(const PendingCmd& cmd) noexcept;
    void drainPendingCommandsLocked(int numSamples);
    void drainMidiTxLocked(juce::MidiBuffer& midiMessages, int samplePos);
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing);
    void warmBootLocked(bool preserveSram);
    void clearBoardRoutingLocked() noexcept;
    bool hasBoard2ActivityLocked() const noexcept;
    void sendControlToSecondaryLocked(const uint8_t* data, size_t len) noexcept;
    void publishTelemetryLocked();
    bool loadFromZipFile(const juce::File& zipFile, bool& gotPgm, bool& gotWave);
    juce::MemoryBlock capturePatchStateBlock(bool tryLock = false);
    void applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked = false);

    struct SecondaryBoard {
        static constexpr int kChunkSize = 256;
        pss480::PSS480Board board;
        std::array<float, kChunkSize> mainL{};
        std::array<float, kChunkSize> mainR{};
        std::array<float, kChunkSize> fmL{};
        std::array<float, kChunkSize> fmR{};
        std::array<float, kChunkSize> drL{};
        std::array<float, kChunkSize> drR{};
    };

    pss480::PSS480Board board_;
    std::unique_ptr<SecondaryBoard> secondary_;
    mutable std::mutex boardMutex_;

    // Lock-free UI -> Audio queues & audio-thread delayed queue (zero heap allocs)
    suite::SpscRing<PendingCmd, 256> uiCmdFifo_;
    suite::SpscRing<uint8_t, 32768> sysexTxFifo_;
    std::array<PendingCmd, 64> delayedCmds_{};
    int delayedCmdCount_ = 0;
    std::array<std::array<int, 8>, 10> panelBtnMinHold_{};
    std::array<int, 8> keyRow10MinHold_{};
    mutable suite::TripleBuffer<Telemetry> telemetryBuf_;

    MidiCcMapping midiCc_{ apvts };
    const MidiCcMapping::Entry* ccMasterGain_ = nullptr;
    const MidiCcMapping::Entry* ccFmMix_ = nullptr;
    const MidiCcMapping::Entry* ccDrumMix_ = nullptr;
    const MidiCcMapping::Entry* ccAnalogFilter_ = nullptr;
    const MidiCcMapping::Entry* ccPitchWheel_ = nullptr;
    const MidiCcMapping::Entry* ccModWheel_ = nullptr;
    float lastPitchWheelApvts_ = 0.0f;
    int lastModWheelCc_ = 0;
    int modWheelCcWait_ = 0;
    uint8_t hostModWheelMsg_[3] = {};
    uint64_t lastUndoHash_ = 0;
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    struct AuxDelayLine {
        std::array<float, suite::SafetyLimiter::kRingSize> ringL{};
        std::array<float, suite::SafetyLimiter::kRingSize> ringR{};
        int pos = 0;
        bool dirty = false;

        void reset() noexcept {
            ringL.fill(0.0f);
            ringR.fill(0.0f);
            pos = 0;
            dirty = false;
        }
        void clearIfDirty() noexcept {
            if (dirty) reset();
        }
        void process(float* left, float* right, int numSamples) noexcept {
            dirty = true;
            for (int i = 0; i < numSamples; ++i) {
                ringL[static_cast<size_t>(pos)] = left[i];
                ringR[static_cast<size_t>(pos)] = right[i];
                const int readPos = (pos - suite::SafetyLimiter::kLookaheadSamples) & suite::SafetyLimiter::kRingMask;
                left[i] = ringL[static_cast<size_t>(readPos)];
                right[i] = ringR[static_cast<size_t>(readPos)];
                pos = (pos + 1) & suite::SafetyLimiter::kRingMask;
            }
        }
    };

    void resetAuxDelaysLocked() noexcept;
    void alignAuxDelaysLocked(suite::SafetyLimiter::Mode mode,
                              float* fmL, float* fmR,
                              float* drL, float* drR,
                              int numSamples) noexcept;

    suite::SafetyLimiter safetyLimiter_;
    AuxDelayLine fmAuxDelay_;
    AuxDelayLine drAuxDelay_;
    bool auxDelayWasLookahead_ = false;
    PssMidiOutput<8192> midiOut_;
    juce::MidiBuffer deferredMidi_;
    bool notesReleasedForBypass_ = false;
    suite::PatchBankManager patchManager_{ "OpenAM-PSS480" };
    juce::File userBanksRoot_;
    juce::MemoryBlock lastSavedBlock_;
    juce::MemoryBlock clipboardBlock_;

    std::atomic<bool> pgmLoaded_{ false };
    std::atomic<bool> waveLoaded_{ false };
    std::atomic<float> peakMeterL_{ 0.0f };
    std::atomic<float> peakMeterR_{ 0.0f };
    std::atomic<float> pitchWheelNorm_{ 0.0f };
    std::atomic<float> modWheelNorm_{ 0.0f };
    std::atomic<int> currentVoiceAtomic_{ 0 };
    std::atomic<bool> patchDirty_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };

    juce::String pgmPath_;
    juce::String wavePath_;
    std::string pgmSha256_;
    uint32_t pgmCrc32_ = 0;
    double currentSampleRate_ = 48000.0;
    bool hostWasPlaying_ = false;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;

    std::array<std::atomic<bool>, 49> uiActiveKeys_{};
    std::array<uint64_t, 16> activeNotesChLo_{};
    std::array<uint64_t, 16> activeNotesChHi_{};
    std::array<std::array<int8_t, 128>, 16> noteBoardOwner_{};
    std::array<int, kNumBoards> boardHeldCount_{};
    std::array<uint8_t, 16> nextBoardForCh_{};
    std::array<bool, 16> sustainDown_{};
    int board2SyncSamples_ = 0;
    int board2TailSamples_ = 0;
    bool board2WasActive_ = false;
    bool board2PanelEditDirty_ = false;
    void releaseTrackedNotesLocked(int channelFilter);
    void releaseAllNotesLocked();
    suite::LastSessionState lastSession_{ *this, "OpenAM-PSS480" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenPSS480AudioProcessor)
};
