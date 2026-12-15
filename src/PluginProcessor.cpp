#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "hw/PSS480Catalog.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr uint32_t kStateMagic   = 0x50343830u; // "P480"
constexpr uint32_t kStateVersion = 1u;

int expectedMidiDataBytes(uint8_t status) {
    switch (status & 0xF0) {
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    case 0xC0: case 0xD0: return 1;
    default: return 0;
    }
}

uint8_t normToPitchAdc7(float bipolarMinus1ToPlus1) {
    const float clamped = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    const float span = (clamped < 0.0f) ? 64.0f : 63.0f;
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(64.0f + clamped * span)), 0, 127));
}

int normToPitchBend14(float bipolarMinus1ToPlus1) {
    const float clamped = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    const float span = (clamped < 0.0f) ? 8192.0f : 8191.0f;
    return std::clamp(static_cast<int>(std::lround(8192.0f + clamped * span)), 0, 16383);
}

} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout OpenPSS480AudioProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"masterGain", 1}, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 0.95f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"fmMix", 1}, "FM Synth Level",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"drumMix", 1}, "RYP7 Drum Level",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"analogFilter", 1}, "Analog Output LPF", true));
    return { params.begin(), params.end() };
}

OpenPSS480AudioProcessor::OpenPSS480AudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "OpenPSS480Params", createParameterLayout()) {
    for (auto& k : uiActiveKeys_) k.store(false);
    autoDiscoverAndLoadRoms();
}

void OpenPSS480AudioProcessor::warmBootLocked(bool preserveSram) {
    board_.reset(preserveSram);
    if (!board_.hasProgramRom()) return;
    // Execute ~750 ms of native YM3420 boot-up (~15 ms real time) so 7-seg displays,
    // default voice 00, tempo 120, and FM registers are immediately live on launch.
    const int bootSamples = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.75);
    for (int i = 0; i < bootSamples; ++i) {
        float l = 0.0f, r = 0.0f;
        board_.stepNativeSample(l, r);
    }
}

bool OpenPSS480AudioProcessor::loadFromZipFile(const juce::File& zipFile, bool& gotPgm, bool& gotWave) {
    juce::ZipFile zip(zipFile);
    if (zip.getNumEntries() <= 0) return false;

    std::vector<uint8_t> pgmBytes, waveBytes;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        const auto* entry = zip.getEntry(i);
        if (!entry || entry->filename.endsWithChar('/') || entry->filename.endsWithChar('\\')) continue;
        const juce::String lower = entry->filename.toLowerCase();
        if (!lower.endsWith(".bin") && !lower.endsWith(".rom")) continue;

        if (entry->uncompressedSize == static_cast<int64_t>(pss480::PSS480Board::kPgmRomSize) && pgmBytes.empty()) {
            std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
            if (is) {
                pgmBytes.resize(pss480::PSS480Board::kPgmRomSize);
                if (is->read(pgmBytes.data(), static_cast<int>(pgmBytes.size())) != static_cast<int>(pgmBytes.size())) {
                    pgmBytes.clear();
                }
            }
        } else if (entry->uncompressedSize == static_cast<int64_t>(pss480::PSS480Board::kWaveRomSize) && waveBytes.empty()) {
            std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
            if (is) {
                waveBytes.resize(pss480::PSS480Board::kWaveRomSize);
                if (is->read(waveBytes.data(), static_cast<int>(waveBytes.size())) != static_cast<int>(waveBytes.size())) {
                    waveBytes.clear();
                }
            }
        }
    }

    if (pgmBytes.empty() && waveBytes.empty()) return false;

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!pgmBytes.empty() && board_.loadProgramRom(pgmBytes.data(), pgmBytes.size())) {
        pgmLoaded_.store(true);
        pgmPath_ = zipFile.getFullPathName();
        gotPgm = true;
    }
    if (!waveBytes.empty() && board_.loadWaveRom(waveBytes.data(), waveBytes.size())) {
        waveLoaded_.store(true);
        wavePath_ = zipFile.getFullPathName();
        gotWave = true;
    }
    if (gotPgm) {
        warmBootLocked(false);
    }
    return gotPgm || gotWave;
}

bool OpenPSS480AudioProcessor::loadRomFile(const juce::File& file, juce::String& outMessage) {
    if (!file.existsAsFile()) {
        outMessage = "File not found.";
        return false;
    }
    const juce::String ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx") {
        return loadSysExFile(file, outMessage);
    }
    if (ext == ".zip") {
        bool gotPgm = false, gotWave = false;
        if (loadFromZipFile(file, gotPgm, gotWave)) {
            if (gotPgm && gotWave)      outMessage = "Loaded Program ROM (256 KB) + RYP7 Wave ROM (128 KB)";
            else if (gotPgm)            outMessage = "Loaded Program ROM (256 KB)";
            else                        outMessage = "Loaded RYP7 Wave ROM (128 KB)";
            return true;
        }
        outMessage = "ZIP does not contain valid PSS-480 256 KB / 128 KB ROM binaries.";
        return false;
    }

    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb)) {
        outMessage = "Failed to read ROM file.";
        return false;
    }

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (mb.getSize() == pss480::PSS480Board::kPgmRomSize) {
        if (board_.loadProgramRom(static_cast<const uint8_t*>(mb.getData()), mb.getSize())) {
            pgmLoaded_.store(true);
            pgmPath_ = file.getFullPathName();
            warmBootLocked(false);
            outMessage = "Loaded 256 KB PSS-480 Program ROM (" + file.getFileName() + ")";
            return true;
        }
    } else if (mb.getSize() == pss480::PSS480Board::kWaveRomSize) {
        if (board_.loadWaveRom(static_cast<const uint8_t*>(mb.getData()), mb.getSize())) {
            waveLoaded_.store(true);
            wavePath_ = file.getFullPathName();
            outMessage = "Loaded 128 KB RYP7 Wave ROM (" + file.getFileName() + ")";
            return true;
        }
    }

    outMessage = "Unrecognized ROM size (" + juce::String(mb.getSize()) + " bytes; expected 262144 or 131072).";
    return false;
}

bool OpenPSS480AudioProcessor::loadSysExFile(const juce::File& file, juce::String& outMessage) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 4) {
        outMessage = "Failed to read SysEx file.";
        return false;
    }
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::MidiBytes;
    const auto* ptr = static_cast<const uint8_t*>(mb.getData());
    cmd.midi.assign(ptr, ptr + mb.getSize());
    enqueueCmd(std::move(cmd));
    outMessage = "Sent " + juce::String(mb.getSize()) + " bytes SysEx to YM3420 UART";
    return true;
}

bool OpenPSS480AudioProcessor::autoDiscoverAndLoadRoms() {
    std::vector<juce::File> searchDirs;
    searchDirs.push_back(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                             .getChildFile("OpenAM-PSS480").getChildFile("ROMs"));
    searchDirs.push_back(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                             .getChildFile("OpenPSS480").getChildFile("ROMs"));
    searchDirs.push_back(juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"));
    searchDirs.push_back(juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory());
    searchDirs.push_back(juce::File::getCurrentWorkingDirectory());

    // Pass 1: Look for combined PSS-480/580 ZIP archive first
    for (const auto& dir : searchDirs) {
        if (!dir.isDirectory()) continue;
        juce::Array<juce::File> zips;
        dir.findChildFiles(zips, juce::File::findFiles, false, "*pss480*.zip;*pss580*.zip");
        for (const auto& z : zips) {
            bool gotPgm = false, gotWave = false;
            if (loadFromZipFile(z, gotPgm, gotWave) && gotPgm) {
                return true;
            }
        }
    }

    // Pass 2: Look for loose .bin/.rom files (256 KB Program + 128 KB Wave)
    for (const auto& dir : searchDirs) {
        if (!dir.isDirectory()) continue;
        juce::Array<juce::File> bins;
        dir.findChildFiles(bins, juce::File::findFiles, true, "*pss480*.bin;*xe418*.bin;*xe402*.bin");
        for (const auto& b : bins) {
            juce::String msg;
            if (!pgmLoaded_.load() && b.getSize() == static_cast<int64_t>(pss480::PSS480Board::kPgmRomSize)) {
                loadRomFile(b, msg);
            } else if (!waveLoaded_.load() && b.getSize() == static_cast<int64_t>(pss480::PSS480Board::kWaveRomSize)) {
                loadRomFile(b, msg);
            }
        }
        if (pgmLoaded_.load() && waveLoaded_.load()) return true;
    }

    return pgmLoaded_.load();
}

juce::String OpenPSS480AudioProcessor::romStatusText() const {
    if (pgmLoaded_.load() && waveLoaded_.load()) return "XE418C00 + XE402A0 ONLINE";
    if (pgmLoaded_.load())                       return "XE418C00 ONLINE (NO WAVE ROM)";
    return "NO ROM — DROP PSS-480 ZIP/BIN";
}

void OpenPSS480AudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    currentSampleRate_ = (sampleRate > 1000.0) ? sampleRate : 48000.0;
}

void OpenPSS480AudioProcessor::releaseResources() {}

bool OpenPSS480AudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenPSS480AudioProcessor::enqueueCmd(PendingCmd cmd) {
    std::lock_guard<std::mutex> lock(cmdMutex_);
    // Coalesce continuous zero-delay wheel drags so rapid UI motion never floods the 31,250-baud MIDI UART.
    if (cmd.delaySamples <= 0 &&
        (cmd.type == PendingCmd::Type::PitchWheel || cmd.type == PendingCmd::Type::ModWheel)) {
        for (auto it = cmdQueue_.rbegin(); it != cmdQueue_.rend(); ++it) {
            if (it->type == cmd.type && it->delaySamples <= 0) {
                *it = std::move(cmd);
                return;
            }
        }
    }
    cmdQueue_.push_back(std::move(cmd));
}

void OpenPSS480AudioProcessor::setPanelButton(int row, int col, bool down) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::PanelButton;
    cmd.a = row;
    cmd.b = col;
    cmd.flag = down;
    enqueueCmd(std::move(cmd));
}

void OpenPSS480AudioProcessor::pressPanelButtonPulse(int row, int col, int holdMs) {
    PendingCmd down;
    down.type = PendingCmd::Type::PanelButton;
    down.a = row;
    down.b = col;
    down.flag = true;
    enqueueCmd(std::move(down));

    PendingCmd up;
    up.type = PendingCmd::Type::PanelButton;
    up.a = row;
    up.b = col;
    up.flag = false;
    up.delaySamples = static_cast<int>(currentSampleRate_ * holdMs / 1000.0);
    enqueueCmd(std::move(up));
}

void OpenPSS480AudioProcessor::setKeyMatrixButton(int row, int col, bool down) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::KeyMatrix;
    cmd.a = row;
    cmd.b = col;
    cmd.flag = down;
    enqueueCmd(std::move(cmd));
}

void OpenPSS480AudioProcessor::pressKeyMatrixPulse(int row, int col, int holdMs) {
    PendingCmd down;
    down.type = PendingCmd::Type::KeyMatrix;
    down.a = row;
    down.b = col;
    down.flag = true;
    enqueueCmd(std::move(down));

    PendingCmd up;
    up.type = PendingCmd::Type::KeyMatrix;
    up.a = row;
    up.b = col;
    up.flag = false;
    up.delaySamples = static_cast<int>(currentSampleRate_ * holdMs / 1000.0);
    enqueueCmd(std::move(up));
}

void OpenPSS480AudioProcessor::setKeyboardNote(int midiNote, bool down) {
    if (midiNote >= 36 && midiNote <= 84) {
        uiActiveKeys_[midiNote - 36].store(down);
    }
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::KeyNote;
    cmd.a = midiNote;
    cmd.flag = down;
    enqueueCmd(std::move(cmd));
}

void OpenPSS480AudioProcessor::setPitchWheel(float bipolarMinus1ToPlus1) {
    const float clamped = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    pitchWheelNorm_.store(clamped);

    // Drive both Gate Array ADC ($1810, 0..127 centered at 64) and YM3420 MIDI Pitch Bend (0xE0)
    // so pitch bend works in both local keyboard mode and MIDI sound-source mode.
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::PitchWheel;
    cmd.a = static_cast<int>(normToPitchAdc7(clamped));
    cmd.b = normToPitchBend14(clamped);
    enqueueCmd(std::move(cmd));
}

void OpenPSS480AudioProcessor::setModWheel(float unipolar0To1) {
    const float clamped = std::clamp(unipolar0To1, 0.0f, 1.0f);
    modWheelNorm_.store(clamped);

    const int cc1Val = std::clamp(static_cast<int>(std::lround(clamped * 127.0f)), 0, 127);
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::ModWheel;
    cmd.a = cc1Val;
    enqueueCmd(std::move(cmd));
}

void OpenPSS480AudioProcessor::sendTestChord() {
    // Audition a lush Cmaj9 chord straight through the YM3420 MIDI UART
    const int notes[4] = { 48, 60, 64, 67 };
    for (int i = 0; i < 4; ++i) {
        PendingCmd on;
        on.type = PendingCmd::Type::KeyNote;
        on.a = notes[i];
        on.flag = true;
        on.delaySamples = static_cast<int>(currentSampleRate_ * (i * 0.025));
        enqueueCmd(std::move(on));

        PendingCmd off;
        off.type = PendingCmd::Type::KeyNote;
        off.a = notes[i];
        off.flag = false;
        off.delaySamples = static_cast<int>(currentSampleRate_ * 0.75);
        enqueueCmd(std::move(off));
    }
}

void OpenPSS480AudioProcessor::selectVoiceByNumber(int voice0to99) {
    const int v = std::clamp(voice0to99, 0, 99);
    // Use real MIDI Program Change + press VOICE mode button (4,7) so display & engine stay 100% synced!
    PendingCmd pc;
    pc.type = PendingCmd::Type::MidiBytes;
    pc.midi = { 0xC0, static_cast<uint8_t>(v) };
    enqueueCmd(std::move(pc));
}

void OpenPSS480AudioProcessor::selectRhythmByNumber(int rhythm0to99) {
    const int r = std::clamp(rhythm0to99, 0, 99);
    const int tens = r / 10;
    const int ones = r % 10;
    auto digitRowCol = [](int d, int& row, int& col) {
        if (d < 5) { row = 0; col = d; }
        else       { row = 1; col = d - 5; }
    };
    // Press RHYTHM select (4,6), then tens digit, then ones digit!
    auto queuePulse = [&](int row, int col, int startMs) {
        PendingCmd d;
        d.type = PendingCmd::Type::PanelButton;
        d.a = row; d.b = col; d.flag = true;
        d.delaySamples = static_cast<int>(currentSampleRate_ * startMs / 1000.0);
        enqueueCmd(std::move(d));

        PendingCmd u;
        u.type = PendingCmd::Type::PanelButton;
        u.a = row; u.b = col; u.flag = false;
        u.delaySamples = static_cast<int>(currentSampleRate_ * (startMs + 45) / 1000.0);
        enqueueCmd(std::move(u));
    };
    int tr = 0, tc = 0, orow = 0, ocol = 0;
    digitRowCol(tens, tr, tc);
    digitRowCol(ones, orow, ocol);
    queuePulse(4, 6, 0);
    queuePulse(tr, tc, 75);
    queuePulse(orow, ocol, 150);
}

void OpenPSS480AudioProcessor::triggerStoreToBank(int bank0to4) {
    const int b = std::clamp(bank0to4, 0, 4);
    // Hold STORE (4,5) while pulsing Bank (4, b)
    PendingCmd sDown;
    sDown.type = PendingCmd::Type::PanelButton;
    sDown.a = 4; sDown.b = 5; sDown.flag = true; sDown.delaySamples = 0;
    enqueueCmd(std::move(sDown));

    PendingCmd bDown;
    bDown.type = PendingCmd::Type::PanelButton;
    bDown.a = 4; bDown.b = b; bDown.flag = true;
    bDown.delaySamples = static_cast<int>(currentSampleRate_ * 0.03);
    enqueueCmd(std::move(bDown));

    PendingCmd bUp;
    bUp.type = PendingCmd::Type::PanelButton;
    bUp.a = 4; bUp.b = b; bUp.flag = false;
    bUp.delaySamples = static_cast<int>(currentSampleRate_ * 0.09);
    enqueueCmd(std::move(bUp));

    PendingCmd sUp;
    sUp.type = PendingCmd::Type::PanelButton;
    sUp.a = 4; sUp.b = 5; sUp.flag = false;
    sUp.delaySamples = static_cast<int>(currentSampleRate_ * 0.12);
    enqueueCmd(std::move(sUp));
}

void OpenPSS480AudioProcessor::resetHardware(bool factoryClear) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::Reset;
    cmd.flag = factoryClear;
    std::lock_guard<std::mutex> lock(cmdMutex_);
    cmdQueue_.clear();
    cmdQueue_.push_back(std::move(cmd));
}

void OpenPSS480AudioProcessor::processPendingCommands(int numSamples) {
    std::vector<PendingCmd> ready;
    {
        std::lock_guard<std::mutex> lock(cmdMutex_);
        auto it = cmdQueue_.begin();
        while (it != cmdQueue_.end()) {
            if (it->delaySamples <= 0) {
                ready.push_back(std::move(*it));
                it = cmdQueue_.erase(it);
            } else {
                it->delaySamples -= numSamples;
                ++it;
            }
        }
    }

    for (const auto& c : ready) {
        switch (c.type) {
        case PendingCmd::Type::PanelButton:
            board_.setButtonRaw(c.a, c.b, c.flag);
            break;
        case PendingCmd::Type::KeyMatrix:
            board_.setKeyMatrixRaw(c.a, c.b, c.flag);
            break;
        case PendingCmd::Type::KeyNote:
            board_.setKeyDown(c.a, c.flag);
            if (c.a >= 36 && c.a <= 84) uiActiveKeys_[c.a - 36].store(c.flag);
            break;
        case PendingCmd::Type::PitchWheel: {
            board_.setPitchWheel(static_cast<uint8_t>(c.a & 0x7F));
            const uint8_t pbMsg[3] = {
                0xE0,
                static_cast<uint8_t>(c.b & 0x7F),
                static_cast<uint8_t>((c.b >> 7) & 0x7F)
            };
            board_.sendMidiBytes(pbMsg, 3);
            break;
        }
        case PendingCmd::Type::ModWheel: {
            const uint8_t modMsg[3] = { 0xB0, 0x01, static_cast<uint8_t>(c.a & 0x7F) };
            board_.sendMidiBytes(modMsg, 3);
            break;
        }
        case PendingCmd::Type::MidiBytes:
            board_.sendMidiBytes(c.midi.data(), c.midi.size());
            break;
        case PendingCmd::Type::Reset:
            warmBootLocked(!c.flag);
            for (auto& k : uiActiveKeys_) k.store(false);
            pitchWheelNorm_.store(0.0f);
            modWheelNorm_.store(0.0f);
            break;
        }
    }
}

void OpenPSS480AudioProcessor::drainMidiTx(juce::MidiBuffer& midiMessages, int samplePos) {
    uint8_t b = 0;
    while (board_.popMidiTxByte(b)) {
        if (b >= 0xF8) {
            // System Real-Time (skip Active Sensing 0xFE spam to keep DAW MIDI clean; pass clock/transport)
            if (b != 0xFE) {
                midiMessages.addEvent(juce::MidiMessage(&b, 1), samplePos);
            }
            continue;
        }
        if (b == 0xF0) {
            txInSysEx_ = true;
            txSysExBuf_.clear();
            txSysExBuf_.push_back(b);
            continue;
        }
        if (txInSysEx_) {
            txSysExBuf_.push_back(b);
            if (b == 0xF7) {
                midiMessages.addEvent(juce::MidiMessage(txSysExBuf_.data(), static_cast<int>(txSysExBuf_.size())), samplePos);
                txInSysEx_ = false;
                txSysExBuf_.clear();
            } else if (txSysExBuf_.size() > 2048) {
                txInSysEx_ = false;
                txSysExBuf_.clear();
            }
            continue;
        }
        if (b & 0x80) {
            txRunningStatus_ = b;
            txMsgBuf_[0] = b;
            txMsgPos_ = 1;
            txMsgExpected_ = 1 + expectedMidiDataBytes(b);
        } else if (txRunningStatus_ != 0 && txMsgExpected_ > 1) {
            if (txMsgPos_ == 0) {
                txMsgBuf_[0] = txRunningStatus_;
                txMsgPos_ = 1;
            }
            txMsgBuf_[txMsgPos_++] = b;
            if (txMsgPos_ >= txMsgExpected_) {
                midiMessages.addEvent(juce::MidiMessage(txMsgBuf_, txMsgExpected_), samplePos);
                txMsgPos_ = 0;
            }
        }
    }
}

void OpenPSS480AudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    buffer.clear();

    std::lock_guard<std::mutex> lock(boardMutex_);

    // Apply live mixer parameters
    board_.setMasterGain(apvts.getRawParameterValue("masterGain")->load());
    board_.setFmMix(apvts.getRawParameterValue("fmMix")->load());
    board_.setDrumMix(apvts.getRawParameterValue("drumMix")->load());
    board_.setAnalogFilterEnabled(apvts.getRawParameterValue("analogFilter")->load() >= 0.5f);

    // Feed incoming DAW MIDI directly into the YM3420 hardware MIDI UART
    for (const auto metadata : midiMessages) {
        const auto msg = metadata.getMessage();
        const int sz = msg.getRawDataSize();
        if (sz > 0) {
            board_.sendMidiBytes(msg.getRawData(), static_cast<size_t>(sz));
            if (msg.isNoteOn()) {
                const int n = msg.getNoteNumber();
                if (n >= 36 && n <= 84) uiActiveKeys_[n - 36].store(true);
            } else if (msg.isNoteOff(true)) {
                const int n = msg.getNoteNumber();
                if (n >= 36 && n <= 84) uiActiveKeys_[n - 36].store(false);
            } else if (msg.isPitchWheel()) {
                const int pb14 = msg.getPitchWheelValue();
                const float norm = (pb14 < 8192)
                                       ? (static_cast<float>(pb14 - 8192) / 8192.0f)
                                       : (static_cast<float>(pb14 - 8192) / 8191.0f);
                const float clamped = std::clamp(norm, -1.0f, 1.0f);
                pitchWheelNorm_.store(clamped);
                board_.setPitchWheel(normToPitchAdc7(clamped));
            } else if (msg.isController() && msg.getControllerNumber() == 1) {
                modWheelNorm_.store(std::clamp(static_cast<float>(msg.getControllerValue()) / 127.0f, 0.0f, 1.0f));
            } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
                for (auto& k : uiActiveKeys_) k.store(false);
            }
        }
    }
    midiMessages.clear();

    processPendingCommands(numSamples);

    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;
    board_.renderAudio(outL, outR, numSamples, currentSampleRate_);

    // Update stereo VU peak meters with smooth decay
    float pkL = 0.0f, pkR = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        pkL = std::max(pkL, std::fabs(outL[i]));
        if (outR) pkR = std::max(pkR, std::fabs(outR[i]));
    }
    if (!outR) pkR = pkL;
    const float prevL = peakMeterL_.load();
    const float prevR = peakMeterR_.load();
    peakMeterL_.store(std::max(pkL, prevL * 0.88f));
    peakMeterR_.store(std::max(pkR, prevR * 0.88f));

    drainMidiTx(midiMessages, numSamples > 0 ? numSamples - 1 : 0);
}

int OpenPSS480AudioProcessor::getCurrentProgram() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    return std::clamp(board_.currentVoiceNumber(), 0, 99);
}

void OpenPSS480AudioProcessor::setCurrentProgram(int index) {
    selectVoiceByNumber(index);
}

const juce::String OpenPSS480AudioProcessor::getProgramName(int index) {
    if (index >= 0 && index < 100) {
        return juce::String(index).paddedLeft('0', 2) + " " + juce::String(pss480::kVoiceNames[index]);
    }
    return {};
}

void OpenPSS480AudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    juce::MemoryOutputStream mos(destData, false);
    mos.writeInt(static_cast<int>(kStateMagic));
    mos.writeInt(static_cast<int>(kStateVersion));

    auto stateXml = apvts.copyState().createXml();
    const juce::String xmlStr = stateXml ? stateXml->toString() : juce::String();
    mos.writeString(xmlStr);
    mos.writeString(pgmPath_);
    mos.writeString(wavePath_);

    const auto sram = board_.saveSramState();
    mos.writeInt(static_cast<int>(sram.size()));
    mos.write(sram.data(), sram.size());
}

void OpenPSS480AudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (!data || sizeInBytes < 16) return;
    juce::MemoryInputStream mis(data, static_cast<size_t>(sizeInBytes), false);
    const uint32_t magic = static_cast<uint32_t>(mis.readInt());
    const uint32_t version = static_cast<uint32_t>(mis.readInt());
    if (magic != kStateMagic || version != kStateVersion) return;

    const juce::String xmlStr = mis.readString();
    if (xmlStr.isNotEmpty()) {
        if (auto xml = juce::parseXML(xmlStr)) {
            apvts.replaceState(juce::ValueTree::fromXml(*xml));
        }
    }
    const juce::String savedPgm = mis.readString();
    const juce::String savedWave = mis.readString();
    if (!pgmLoaded_.load() && savedPgm.isNotEmpty()) {
        juce::String msg;
        loadRomFile(juce::File(savedPgm), msg);
    }
    if (!waveLoaded_.load() && savedWave.isNotEmpty()) {
        juce::String msg;
        loadRomFile(juce::File(savedWave), msg);
    }

    const int sramLen = mis.readInt();
    if (sramLen == static_cast<int>(pss480::PSS480Board::kSramSize) && mis.getNumBytesRemaining() >= sramLen) {
        std::vector<uint8_t> sram(static_cast<size_t>(sramLen));
        mis.read(sram.data(), sramLen);
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.loadSramState(sram.data(), sram.size());
        if (board_.hasProgramRom()) {
            warmBootLocked(true); // Preserve restored user synth banks & song memory!
        }
    }
}

OpenPSS480AudioProcessor::Telemetry OpenPSS480AudioProcessor::getTelemetry() const {
    Telemetry t;
    t.pgmLoaded = pgmLoaded_.load();
    t.waveLoaded = waveLoaded_.load();
    t.meterL = peakMeterL_.load();
    t.meterR = peakMeterR_.load();
    t.pitchWheel = pitchWheelNorm_.load();
    t.modWheel = modWheelNorm_.load();
    for (int i = 0; i < 49; ++i) t.activeKeys[i] = uiActiveKeys_[i].load();

    std::lock_guard<std::mutex> lock(boardMutex_);
    t.latches = board_.displayLatches();
    t.pitchWheelAdc = board_.pitchWheel();
    t.voiceNumber = board_.currentVoiceNumber();
    t.rhythmNumber = board_.currentRhythmNumber();
    t.tempoBpm = board_.currentTempoBpm();
    t.synthParam = board_.currentSynthParam();
    t.rhythmPlaying = board_.isRhythmPlaying();
    t.stereoSymphonic = board_.stereoSymphonicEnabled();
    t.activeFmVoices = board_.fm().activeVoiceCount();
    t.activeDrumMask = board_.ryp7().activeWaveMask();
    for (int v = 0; v < 12; ++v) {
        t.fmVoices[v] = board_.fm().getVoiceTelemetry(v);
    }
    board_.copyScopeBuffer(t.scope.data(), static_cast<int>(t.scope.size()));
    return t;
}

juce::AudioProcessorEditor* OpenPSS480AudioProcessor::createEditor() {
    return new OpenPSS480AudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenPSS480AudioProcessor();
}
