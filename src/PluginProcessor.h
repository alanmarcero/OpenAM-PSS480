#pragma once

#include "hw/PSS480Board.h"
#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

class OpenPSS480AudioProcessor : public juce::AudioProcessor {
public:
    OpenPSS480AudioProcessor();
    ~OpenPSS480AudioProcessor() override = default;

    // JUCE AudioProcessor interface
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-PSS480"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.5; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ROM loading & auto-discovery (.zip archive or raw .bin files)
    bool autoDiscoverAndLoadRoms();
    bool loadRomFile(const juce::File& file, juce::String& outMessage);
    bool loadSysExFile(const juce::File& file, juce::String& outMessage);
    bool hasProgramRom() const { return pgmLoaded_.load(); }
    bool hasWaveRom() const { return waveLoaded_.load(); }
    juce::String romStatusText() const;

    // Thread-safe hardware input from UI
    void setPanelButton(int row, int col, bool down);
    void pressPanelButtonPulse(int row, int col, int holdMs = 55);
    void setKeyMatrixButton(int row, int col, bool down); // e.g. UP=(10,6), DOWN=(10,7)
    void pressKeyMatrixPulse(int row, int col, int holdMs = 120);
    void setKeyboardNote(int midiNote, bool down);
    void setPitchWheel(float bipolarMinus1ToPlus1);
    void setModWheel(float unipolar0To1);
    void sendTestChord();
    void selectVoiceByNumber(int voice0to99);
    void selectRhythmByNumber(int rhythm0to99);
    void triggerStoreToBank(int bank0to4);
    void resetHardware(bool factoryClear);

    // Live UI telemetry snapshot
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
        float pitchWheel = 0.0f;      // -1.0 .. +1.0 (center = 0.0)
        float modWheel = 0.0f;        //  0.0 ..  1.0 (CC 1)
        uint8_t pitchWheelAdc = 0x40; // Gate Array $1810 (0..127, center = 64)
        std::array<pss480::YM3420Fm::VoiceTelemetry, 12> fmVoices{};
        std::array<float, 256> scope{};
        std::array<bool, 49> activeKeys{}; // C2 (36) .. C6 (84)
    };
    Telemetry getTelemetry() const;

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    struct PendingCmd {
        enum class Type {
            PanelButton,
            KeyMatrix,
            KeyNote,
            PitchWheel,
            ModWheel,
            MidiBytes,
            Reset
        };
        Type type = Type::PanelButton;
        int a = 0;
        int b = 0;
        bool flag = false;
        int delaySamples = 0;
        std::vector<uint8_t> midi;
    };

    pss480::PSS480Board board_;
    mutable std::mutex boardMutex_;
    std::vector<PendingCmd> cmdQueue_;
    std::mutex cmdMutex_;

    std::atomic<bool> pgmLoaded_{false};
    std::atomic<bool> waveLoaded_{false};
    std::atomic<float> peakMeterL_{0.0f};
    std::atomic<float> peakMeterR_{0.0f};
    std::atomic<float> pitchWheelNorm_{0.0f};
    std::atomic<float> modWheelNorm_{0.0f};
    juce::String pgmPath_;
    juce::String wavePath_;
    double currentSampleRate_ = 48000.0;

    // Track MIDI & keyboard held notes for keyboard visual highlight
    std::array<std::atomic<bool>, 49> uiActiveKeys_{};

    // MIDI TX stream assembler (YM3420 UART -> JUCE MidiBuffer)
    uint8_t txRunningStatus_ = 0;
    uint8_t txMsgBuf_[4] = {};
    int txMsgExpected_ = 0;
    int txMsgPos_ = 0;
    bool txInSysEx_ = false;
    std::vector<uint8_t> txSysExBuf_;

    void enqueueCmd(PendingCmd cmd);
    void processPendingCommands(int numSamples);
    void drainMidiTx(juce::MidiBuffer& midiMessages, int samplePos);
    void warmBootLocked(bool preserveSram);
    bool loadFromZipFile(const juce::File& zipFile, bool& gotPgm, bool& gotWave);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenPSS480AudioProcessor)
};
