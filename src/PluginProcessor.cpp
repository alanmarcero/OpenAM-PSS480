#include <cstddef>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include "hw/PSS480Catalog.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <numeric>
#include <sstream>
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace {

constexpr uint32_t kStateMagic   = 0x50343830u; // "P480" (legacy v1 binary header)
constexpr uint32_t kStateVersion = 1u;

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

void setParamSynced(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float plainVal) {
    if (auto* p = apvts.getParameter(id))
        p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

constexpr size_t kFormat00VoiceBytes = 72u;

uint8_t computeFormat00Checksum(const uint8_t* nibbles66) noexcept {
    uint32_t sum = 0;
    for (size_t i = 0; i < 66u; ++i)
        sum += nibbles66[i] & 0x7Fu;
    return static_cast<uint8_t>((-static_cast<int>(sum)) & 0x7Fu);
}

bool loadBundledAlanMVoice72(int slotIndex, std::array<uint8_t, kFormat00VoiceBytes>& outPkt, uint8_t targetUserSlot = 0) noexcept {
    if (slotIndex < 0)
        return false;
    const auto* raw = reinterpret_cast<const uint8_t*>(BinaryData::Alan_M_PSS480_Bank_A_syx);
    const size_t rawLen = static_cast<size_t>(std::max(0, BinaryData::Alan_M_PSS480_Bank_A_syxSize));
    const size_t off = static_cast<size_t>(slotIndex) * kFormat00VoiceBytes;
    if (!raw || off + kFormat00VoiceBytes > rawLen)
        return false;
    std::memcpy(outPkt.data(), raw + off, kFormat00VoiceBytes);
    const uint8_t s = static_cast<uint8_t>(std::min<uint8_t>(targetUserSlot, 4u));
    outPkt[4] = (s >> 4) & 0x0Fu;
    outPkt[5] = s & 0x0Fu;
    outPkt[70] = computeFormat00Checksum(outPkt.data() + 4);
    return true;
}

const std::vector<std::string>& bundledAlanMVoiceNames() {
    static const std::vector<std::string> names = []() {
        std::vector<std::string> out;
        const char* txt = BinaryData::Alan_M_PSS480_Bank_A_names_txt;
        const int sz = BinaryData::Alan_M_PSS480_Bank_A_names_txtSize;
        if (!txt || sz <= 0)
            return out;
        std::istringstream iss(std::string(txt, static_cast<size_t>(sz)));
        std::string line;
        while (std::getline(iss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                line.pop_back();
            if (!line.empty())
                out.push_back(line);
        }
        return out;
    }();
    return names;
}

} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout OpenPSS480AudioProcessor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto pctParse150 = [](const juce::String& s) {
        const auto t = s.trim();
        const float v = t.trimCharactersAtEnd("% \t").getFloatValue();
        return std::clamp((t.containsChar('%') || std::fabs(v) > 1.5001f) ? (v * 0.01f) : v, 0.0f, 1.5f);
    };
    auto pctParse100 = [](const juce::String& s) {
        const auto t = s.trim();
        const float v = t.trimCharactersAtEnd("% \t").getFloatValue();
        return std::clamp((t.containsChar('%') || std::fabs(v) > 1.0001f) ? (v * 0.01f) : v, 0.0f, 1.0f);
    };

    auto mixGrp = std::make_unique<juce::AudioProcessorParameterGroup>("mixer", "Output & Mixer", "|");
    mixGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "masterGain", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 0.95f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse150)));
    mixGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "fmMix", 1 }, "FM Synth Level",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse150)));
    mixGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "drumMix", 1 }, "RYP7 Drum Level",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse150)));
    mixGrp->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "analogFilter", 1 }, "Analog Output LPF", true));
    layout.add(std::move(mixGrp));

    auto perfGrp = std::make_unique<juce::AudioProcessorParameterGroup>("perf", "Performance", "|");
    perfGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "pitchWheel", 1 }, "Pitch Bend Wheel",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.005f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float v, int) {
                const int pct = juce::roundToInt(v * 100.0f);
                return (pct > 0 ? "+" : "") + juce::String(pct) + "%";
            })
            .withValueFromStringFunction([](const juce::String& s) {
                const auto t = s.trim();
                const float v = t.trimCharactersAtEnd("% \t").getFloatValue();
                return std::clamp((t.containsChar('%') || std::fabs(v) > 1.0001f) ? (v * 0.01f) : v, -1.0f, 1.0f);
            })));
    perfGrp->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "modWheel", 1 }, "Modulation Wheel",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.005f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse100)));
    layout.add(std::move(perfGrp));

    return layout;
}

OpenPSS480AudioProcessor::OpenPSS480AudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withOutput("FM Synth Out", juce::AudioChannelSet::stereo(), false)
                         .withOutput("RYP7 Drums Out", juce::AudioChannelSet::stereo(), false)),
      apvts(*this, nullptr, "OpenPSS480Params", createParameterLayout()),
      secondary_(std::make_unique<SecondaryBoard>()) {
    (void)suite::StandaloneAudioBridge::instance();
    clearBoardRoutingLocked();
    for (auto& k : uiActiveKeys_) k.store(false, std::memory_order_relaxed);
    ccMasterGain_ = midiCc_.findEntry("masterGain");
    ccFmMix_ = midiCc_.findEntry("fmMix");
    ccDrumMix_ = midiCc_.findEntry("drumMix");
    ccAnalogFilter_ = midiCc_.findEntry("analogFilter");
    ccPitchWheel_ = midiCc_.findEntry("pitchWheel");
    ccModWheel_ = midiCc_.findEntry("modWheel");

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-PSS480")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-PSS480");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    autoDiscoverAndLoadRoms();
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        publishTelemetryLocked();
    }

    lastSavedBlock_ = capturePatchStateBlock();
    abSlots_.captureCurrentIntoActive(lastSavedBlock_);
    undo_.reset(lastSavedBlock_);
    rebuildPatchManagerBanks();
    lastSession_.initialize();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz(5);
}

OpenPSS480AudioProcessor::~OpenPSS480AudioProcessor() {
    stopTimer();
    lastSession_.shutdown();
}

void OpenPSS480AudioProcessor::timerCallback() {
    uint64_t h = 14695981039346656037ULL;
    auto mix = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    auto mixF = [&](float f) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        mix(bits);
    };
    mixF(MidiCcMapping::valueForEntry(ccMasterGain_));
    mixF(MidiCcMapping::valueForEntry(ccFmMix_));
    mixF(MidiCcMapping::valueForEntry(ccDrumMix_));
    mixF(MidiCcMapping::valueForEntry(ccAnalogFilter_));
    const auto t = telemetryBuf_.read();
    mix(static_cast<uint32_t>(t.voiceNumber));
    mix(static_cast<uint32_t>(t.rhythmNumber));
    mix(static_cast<uint32_t>(t.tempoBpm));
    mix(static_cast<uint32_t>(t.synthParam));
    mix(t.stereoSymphonic ? 1u : 0u);
    mix(static_cast<uint32_t>(t.latches[10] & 0x3Fu));
    size_t vbIdx = 0;
    while (vbIdx < t.activeVoiceBytes.size()) {
        mix(t.activeVoiceBytes[vbIdx]);
        ++vbIdx;
    }
    if (lastUndoHash_ == 0) {
        lastUndoHash_ = h;
        return;
    }
    if (h == lastUndoHash_)
        return;
    const auto blk = capturePatchStateBlock(true);
    if (blk.getSize() > 0) {
        lastUndoHash_ = h;
        undo_.pushSnapshot(blk, "panel");
    }
}

void OpenPSS480AudioProcessor::clearBoardRoutingLocked() noexcept {
    std::for_each(noteBoardOwner_.begin(), noteBoardOwner_.end(),
                  [](auto& notes) { notes.fill(-1); });
    boardHeldCount_.fill(0);
    nextBoardForCh_.fill(0);
    sustainDown_.fill(false);
    activeNotesChLo_.fill(0);
    activeNotesChHi_.fill(0);
    board2SyncSamples_ = 0;
    board2TailSamples_ = 0;
    board2WasActive_ = false;
    board2PanelEditDirty_ = false;
}

bool OpenPSS480AudioProcessor::hasBoard2ActivityLocked() const noexcept {
    if (!secondary_->board.hasProgramRom())
        return false;
    return boardHeldCount_[1] > 0
        || secondary_->board.fm().activeVoiceCount() > 0
        || secondary_->board.hasPendingMidiRx()
        || secondary_->board.hasAnySwitchDown()
        || board2SyncSamples_ > 0
        || board2TailSamples_ > 0;
}

void OpenPSS480AudioProcessor::sendControlToSecondaryLocked(const uint8_t* data, size_t len) noexcept {
    if (!secondary_->board.hasProgramRom() || data == nullptr || len == 0)
        return;
    secondary_->board.sendMidiBytes(data, len);
    const int syncWindow = std::max(1, static_cast<int>(currentSampleRate_ * 0.06));
    board2SyncSamples_ = std::max(board2SyncSamples_, syncWindow);
}

void OpenPSS480AudioProcessor::warmBootLocked(bool preserveSram) {
    board_.reset(preserveSram);
    midiOut_.reset();
    if (!board_.hasProgramRom()) {
        secondary_->board.reset(preserveSram);
        clearBoardRoutingLocked();
        return;
    }
    const int bootSamples = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.75);
    for (int i = 0; i < bootSamples; ++i) {
        float l = 0.0f, r = 0.0f;
        board_.stepNativeSample(l, r);
    }
    if (!preserveSram) {
        const bool prevTurbo = board_.turboMidi();
        board_.setTurboMidi(true);
        std::array<uint8_t, kFormat00VoiceBytes> pkt{};
        for (int s = 0; s < 5; ++s) {
            if (!loadBundledAlanMVoice72(s, pkt, static_cast<uint8_t>(s)))
                continue;
            board_.sendMidiBytes(pkt.data(), pkt.size());
            const int settle = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.02);
            for (int i = 0; i < settle; ++i) {
                float l = 0.0f, r = 0.0f;
                board_.stepNativeSample(l, r);
            }
        }
        board_.setButtonRaw(4, 0, true);
        const int holdN = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.05);
        for (int i = 0; i < holdN; ++i) {
            float l = 0.0f, r = 0.0f;
            board_.stepNativeSample(l, r);
        }
        board_.setButtonRaw(4, 0, false);
        const int relN = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.03);
        for (int i = 0; i < relN; ++i) {
            float l = 0.0f, r = 0.0f;
            board_.stepNativeSample(l, r);
        }
        board_.setTurboMidi(prevTurbo);
    }
    // Clone post-boot board 0 into board 1 so startup cost stays 1x and initial state matches exactly.
    secondary_->board = board_;
    secondary_->board.syncFastMemory();
    clearBoardRoutingLocked();
    currentVoiceAtomic_.store(std::clamp(board_.currentVoiceNumber(), 0, 99), std::memory_order_relaxed);
}

void OpenPSS480AudioProcessor::publishTelemetryLocked() {
    Telemetry t;
    t.pgmLoaded = pgmLoaded_.load(std::memory_order_relaxed);
    t.waveLoaded = waveLoaded_.load(std::memory_order_relaxed);
    t.meterL = peakMeterL_.load(std::memory_order_relaxed);
    t.meterR = peakMeterR_.load(std::memory_order_relaxed);
    t.limiterGrDb = safetyLimiter_.gainReductionDb();
    t.clipped = safetyLimiter_.clipped();
    t.cpuLoadPct = lastCpuPct_;
    t.pitchWheel = pitchWheelNorm_.load(std::memory_order_relaxed);
    t.modWheel = modWheelNorm_.load(std::memory_order_relaxed);
    for (int i = 0; i < 49; ++i) t.activeKeys[i] = uiActiveKeys_[i].load(std::memory_order_relaxed);

    t.latches = board_.displayLatches();
    t.pitchWheelAdc = board_.pitchWheel();
    std::memcpy(t.activeVoiceBytes.data(), board_.sram().data() + 0x0620, t.activeVoiceBytes.size());
    t.voiceNumber = board_.currentVoiceNumber();
    t.rhythmNumber = board_.currentRhythmNumber();
    t.tempoBpm = board_.currentTempoBpm();
    t.synthParam = board_.currentSynthParam();
    t.rhythmPlaying = board_.isRhythmPlaying();
    t.stereoSymphonic = board_.stereoSymphonicEnabled();
    t.activeFmVoices = board_.fm().activeVoiceCount() + secondary_->board.fm().activeVoiceCount();
    t.activeDrumMask = board_.ryp7().activeWaveMask();
    int voiceIdx = 0;
    std::generate(t.fmVoices.begin(), t.fmVoices.begin() + pss480::YM3420Fm::kNumVoices, [&]() {
        return board_.fm().getVoiceTelemetry(voiceIdx++);
    });
    voiceIdx = 0;
    std::generate(t.fmVoices.begin() + pss480::YM3420Fm::kNumVoices, t.fmVoices.end(), [&]() {
        return secondary_->board.fm().getVoiceTelemetry(voiceIdx++);
    });
    board_.copyScopeBuffer(t.scope.data(), static_cast<int>(t.scope.size()));
    if (board2WasActive_) {
        std::array<float, 256> scope2{};
        secondary_->board.copyScopeBuffer(scope2.data(), static_cast<int>(scope2.size()));
        std::transform(t.scope.begin(), t.scope.end(), scope2.begin(), t.scope.begin(),
                       [](float a, float b) { return std::clamp(a + b, -1.0f, 1.0f); });
    }
    currentVoiceAtomic_.store(std::clamp(t.voiceNumber, 0, 99), std::memory_order_relaxed);
    telemetryBuf_.publish(t);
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
                if (is->read(pgmBytes.data(), static_cast<int>(pgmBytes.size())) != static_cast<int>(pgmBytes.size()))
                    pgmBytes.clear();
            }
        } else if (entry->uncompressedSize == static_cast<int64_t>(pss480::PSS480Board::kWaveRomSize) && waveBytes.empty()) {
            std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
            if (is) {
                waveBytes.resize(pss480::PSS480Board::kWaveRomSize);
                if (is->read(waveBytes.data(), static_cast<int>(waveBytes.size())) != static_cast<int>(waveBytes.size()))
                    waveBytes.clear();
            }
        }
    }

    if (pgmBytes.empty() && waveBytes.empty()) return false;

    std::lock_guard<std::mutex> lock(boardMutex_);
    if (!pgmBytes.empty() && board_.loadProgramRom(pgmBytes.data(), pgmBytes.size())) {
        pgmLoaded_.store(true, std::memory_order_relaxed);
        pgmPath_ = zipFile.getFullPathName();
        pgmSha256_ = suite::sha256Hex(pgmBytes.data(), pgmBytes.size());
        pgmCrc32_ = suite::crc32(pgmBytes.data(), pgmBytes.size());
        gotPgm = true;
    }
    if (!waveBytes.empty() && board_.loadWaveRom(waveBytes.data(), waveBytes.size())) {
        secondary_->board.loadWaveRom(waveBytes.data(), waveBytes.size());
        waveLoaded_.store(true, std::memory_order_relaxed);
        wavePath_ = zipFile.getFullPathName();
        gotWave = true;
    }
    if (gotPgm) warmBootLocked(false);
    publishTelemetryLocked();
    return gotPgm || gotWave;
}

bool OpenPSS480AudioProcessor::loadRomFile(const juce::File& file, juce::String& outMessage) {
    if (!file.existsAsFile()) {
        outMessage = "File not found.";
        return false;
    }
    const juce::String ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx") return loadSysExFile(file, outMessage);
    if (ext == ".zip") {
        bool gotPgm = false, gotWave = false;
        if (loadFromZipFile(file, gotPgm, gotWave)) {
            if (gotPgm && gotWave)      outMessage = "Loaded Program ROM (256 KB) + RYP7 Wave ROM (128 KB)";
            else if (gotPgm)            outMessage = "Loaded Program ROM (256 KB)";
            else                        outMessage = "Loaded RYP7 Wave ROM (128 KB)";
            lastSession_.markDirty();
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
    const auto* ptr = static_cast<const uint8_t*>(mb.getData());
    if (mb.getSize() == pss480::PSS480Board::kPgmRomSize) {
        if (board_.loadProgramRom(ptr, mb.getSize())) {
            pgmLoaded_.store(true, std::memory_order_relaxed);
            pgmPath_ = file.getFullPathName();
            pgmSha256_ = suite::sha256Hex(ptr, mb.getSize());
            pgmCrc32_ = suite::crc32(ptr, mb.getSize());
            warmBootLocked(false);
            publishTelemetryLocked();
            outMessage = "Loaded 256 KB PSS-480 Program ROM (" + file.getFileName() + ")";
            lastSession_.markDirty();
            return true;
        }
    } else if (mb.getSize() == pss480::PSS480Board::kWaveRomSize) {
        if (board_.loadWaveRom(ptr, mb.getSize())) {
            secondary_->board.loadWaveRom(ptr, mb.getSize());
            waveLoaded_.store(true, std::memory_order_relaxed);
            wavePath_ = file.getFullPathName();
            publishTelemetryLocked();
            outMessage = "Loaded 128 KB RYP7 Wave ROM (" + file.getFileName() + ")";
            lastSession_.markDirty();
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
    if (mb.getSize() > decltype(sysexTxFifo_)::kMask - sysexTxFifo_.sizeApprox()) {
        outMessage = "SysEx file does not fit in the UART queue (" + juce::String(mb.getSize()) + " bytes).";
        return false;
    }
    const auto* ptr = static_cast<const uint8_t*>(mb.getData());
    for (size_t i = 0; i < mb.getSize(); ++i)
        (void)sysexTxFifo_.push(ptr[i]);
    outMessage = "Sent " + juce::String(mb.getSize()) + " bytes SysEx to YM3420 UART";
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    return true;
}

bool OpenPSS480AudioProcessor::exportVoiceSysex(const juce::File& file) {
    // The firmware keeps the current voice in a 32-byte edit buffer at $2620.
    // The slot nibbles stay 0, as in the bundled bank.
    std::lock_guard<std::mutex> lock(boardMutex_);
    std::array<uint8_t, kFormat00VoiceBytes> syx{};
    syx[0] = 0xF0; syx[1] = 0x43; syx[2] = 0x76; syx[3] = 0x00;
    const auto& ram = board_.sram();
    for (size_t i = 0; i < 32; ++i) {
        syx[6 + 2 * i] = ram[0x0620 + i] >> 4;
        syx[7 + 2 * i] = ram[0x0620 + i] & 0x0Fu;
    }
    syx[70] = computeFormat00Checksum(syx.data() + 4);
    syx[71] = 0xF7;
    return file.replaceWithData(syx.data(), syx.size());
}

bool OpenPSS480AudioProcessor::exportNvramBackup(const juce::File& file) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    const auto sram = board_.saveSramState();
    return file.replaceWithData(sram.data(), sram.size());
}

bool OpenPSS480AudioProcessor::importNvramBackup(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() != pss480::PSS480Board::kSramSize) return false;
    std::lock_guard<std::mutex> lock(boardMutex_);
    board_.loadSramState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (board_.hasProgramRom()) warmBootLocked(true);
    if (!board_.hasProgramRom())
        secondary_->board.loadSramState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    publishTelemetryLocked();
    lastSession_.markDirty();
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

    for (const auto& dir : searchDirs) {
        if (!dir.isDirectory()) continue;
        juce::Array<juce::File> zips;
        dir.findChildFiles(zips, juce::File::findFiles, false, "*pss480*.zip;*pss580*.zip");
        for (const auto& z : zips) {
            bool gotPgm = false, gotWave = false;
            if (loadFromZipFile(z, gotPgm, gotWave) && gotPgm) return true;
        }
    }

    for (const auto& dir : searchDirs) {
        if (!dir.isDirectory()) continue;
        juce::Array<juce::File> bins;
        // Search only the top level: the working directory of a host started from Finder is "/".
        dir.findChildFiles(bins, juce::File::findFiles, false, "*pss480*.bin;*xe418*.bin;*xe402*.bin");
        for (const auto& b : bins) {
            juce::String msg;
            if (!pgmLoaded_.load(std::memory_order_relaxed) && b.getSize() == static_cast<int64_t>(pss480::PSS480Board::kPgmRomSize))
                loadRomFile(b, msg);
            else if (!waveLoaded_.load(std::memory_order_relaxed) && b.getSize() == static_cast<int64_t>(pss480::PSS480Board::kWaveRomSize))
                loadRomFile(b, msg);
        }
        if (pgmLoaded_.load(std::memory_order_relaxed) && waveLoaded_.load(std::memory_order_relaxed)) return true;
    }

    return pgmLoaded_.load(std::memory_order_relaxed);
}

juce::String OpenPSS480AudioProcessor::romStatusText() const {
    if (pgmLoaded_.load(std::memory_order_relaxed) && waveLoaded_.load(std::memory_order_relaxed))
        return "XE418C00 + XE402A0 ONLINE";
    if (pgmLoaded_.load(std::memory_order_relaxed))
        return "XE418C00 ONLINE (NO WAVE ROM)";
    return "NO ROM - DROP PSS-480 ZIP/BIN";
}

suite::HardwareRomInfo OpenPSS480AudioProcessor::buildHardwareRomInfo() const {
    std::lock_guard<std::mutex> lock(boardMutex_);
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "PSS-480/580: 256 KB Program ROM (XE418C00) + 128 KB RYP7 Wave ROM (XE402A0) or .zip";
    info.loadedPath = pgmPath_.isNotEmpty() ? pgmPath_ : wavePath_;
    info.sha256 = juce::String(pgmSha256_);
    info.crc32Hex = pgmLoaded_.load(std::memory_order_relaxed) ? juce::String::formatted("0x%08X", pgmCrc32_) : "";
    info.firmwareRevision = pgmLoaded_.load(std::memory_order_relaxed)
        ? (waveLoaded_.load(std::memory_order_relaxed) ? "YM3420 OPU + YM3419 RYP7 Online" : "YM3420 OPU Online (Wave ROM missing)")
        : "No ROM Loaded";
    info.dspTelemetry = juce::String::formatted(
        "65C02 @ 1.375 MHz + 2x YM3420 24v FM @ 57.29 kHz + RYP7 PCM | Load %.1f%%", lastCpuPct_);
    return info;
}

void OpenPSS480AudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    int latency = 0;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        currentSampleRate_ = (sampleRate > 1000.0) ? sampleRate : 48000.0;
        safetyLimiter_.prepare(currentSampleRate_);
        resetAuxDelaysLocked();
        const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
        safetyLimiter_.setMode(mode);
        latency = suite::SafetyLimiter::latencyForMode(mode);
        midiOut_.reset();
        midiClockPhase_ = 0.0;
        hostWasPlaying_ = false;
    }
    setLatencySamples(latency);
}

void OpenPSS480AudioProcessor::releaseResources() {}

void OpenPSS480AudioProcessor::releaseTrackedNotesLocked(int channelFilter) {
    const int chStart = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 0;
    const int chEnd   = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 15;
    for (int ch = chStart; ch <= chEnd; ++ch) {
        const auto idx = static_cast<size_t>(ch);
        const uint64_t lo = activeNotesChLo_[idx];
        const uint64_t hi = activeNotesChHi_[idx];
        const bool hadSustain = sustainDown_[idx];
        activeNotesChLo_[idx] = 0;
        activeNotesChHi_[idx] = 0;
        sustainDown_[idx] = false;
        if (channelFilter < 0 && lo == 0 && hi == 0 && !hadSustain && ch != 0) continue;
        const uint8_t susOff[3] = { static_cast<uint8_t>(0xB0u | ch), 64u, 0u };
        board_.sendMidiBytes(susOff, 3);
        if (hadSustain || hasBoard2ActivityLocked())
            sendControlToSecondaryLocked(susOff, 3);
        auto releaseTrackedBit = [&](int note) {
            const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(note), 0u };
            const int8_t owner = noteBoardOwner_[idx][static_cast<size_t>(note)];
            noteBoardOwner_[idx][static_cast<size_t>(note)] = -1;
            if (owner >= 0)
                boardHeldCount_[static_cast<size_t>(owner)] = std::max(0, boardHeldCount_[static_cast<size_t>(owner)] - 1);
            if (owner == 1) {
                sendControlToSecondaryLocked(off, 3);
                return;
            }
            board_.sendMidiBytes(off, 3);
        };
        for (int n = 0; n < 64; ++n) {
            if ((lo >> n) & 1ULL) releaseTrackedBit(n);
            if ((hi >> n) & 1ULL) releaseTrackedBit(n + 64);
        }
    }
}

void OpenPSS480AudioProcessor::releaseAllNotesLocked() {
    board_.releaseAllKeys();
    secondary_->board.releaseAllKeys();
    for (auto& k : uiActiveKeys_) k.store(false, std::memory_order_relaxed);
    releaseTrackedNotesLocked(-1);
    const uint8_t cc123[3] = { 0xB0, 0x7B, 0x00 };
    const uint8_t cc120[3] = { 0xB0, 0x78, 0x00 };
    board_.sendMidiBytes(cc123, 3);
    board_.sendMidiBytes(cc120, 3);
    if (hasBoard2ActivityLocked()) {
        sendControlToSecondaryLocked(cc123, 3);
        sendControlToSecondaryLocked(cc120, 3);
    }
    safetyLimiter_.reset();
    resetAuxDelaysLocked();
}

void OpenPSS480AudioProcessor::reset() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    releaseAllNotesLocked();
    midiOut_.reset();
}

// JUCE ignores MIDI while the host bypasses the plugin, so release every note
// once at the start of a bypass. The firmware plays the note-offs on resume.
void OpenPSS480AudioProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (notesReleasedForBypass_) return;
    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return;
    deferredMidi_.clear();
    releaseAllNotesLocked();
    notesReleasedForBypass_ = true;
}

void OpenPSS480AudioProcessor::resetAuxDelaysLocked() noexcept {
    fmAuxDelay_.reset();
    drAuxDelay_.reset();
    auxDelayWasLookahead_ = false;
}

void OpenPSS480AudioProcessor::alignAuxDelaysLocked(suite::SafetyLimiter::Mode mode,
                                                    float* fmL, float* fmR,
                                                    float* drL, float* drR,
                                                    int numSamples) noexcept {
    if (mode != suite::SafetyLimiter::Mode::Lookahead) {
        auxDelayWasLookahead_ = false;
        fmAuxDelay_.clearIfDirty();
        drAuxDelay_.clearIfDirty();
        return;
    }
    if (!auxDelayWasLookahead_) {
        fmAuxDelay_.reset();
        drAuxDelay_.reset();
        auxDelayWasLookahead_ = true;
    }
    if (fmL && fmR) fmAuxDelay_.process(fmL, fmR, numSamples);
    else            fmAuxDelay_.clearIfDirty();
    if (drL && drR) drAuxDelay_.process(drL, drR, numSamples);
    else            drAuxDelay_.clearIfDirty();
}

bool OpenPSS480AudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::stereo() && mainOut != juce::AudioChannelSet::mono())
        return false;
    for (int bus = 1; bus < layouts.outputBuses.size(); ++bus) {
        const auto ch = layouts.outputBuses[bus];
        if (!ch.isDisabled() && ch != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void OpenPSS480AudioProcessor::enqueueCmd(const PendingCmd& cmd) noexcept {
    (void)uiCmdFifo_.push(cmd);
}

void OpenPSS480AudioProcessor::setPanelButton(int row, int col, bool down) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::PanelButton;
    cmd.a = row; cmd.b = col; cmd.flag = down;
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::pressPanelButtonPulse(int row, int col, int holdMs) {
    PendingCmd down;
    down.type = PendingCmd::Type::PanelButton;
    down.a = row; down.b = col; down.flag = true;
    enqueueCmd(down);

    PendingCmd up;
    up.type = PendingCmd::Type::PanelButton;
    up.a = row; up.b = col; up.flag = false;
    up.delaySamples = static_cast<int>(currentSampleRate_ * holdMs / 1000.0);
    enqueueCmd(up);
}

void OpenPSS480AudioProcessor::setKeyMatrixButton(int row, int col, bool down) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::KeyMatrix;
    cmd.a = row; cmd.b = col; cmd.flag = down;
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::pressKeyMatrixPulse(int row, int col, int holdMs) {
    PendingCmd down;
    down.type = PendingCmd::Type::KeyMatrix;
    down.a = row; down.b = col; down.flag = true;
    enqueueCmd(down);

    PendingCmd up;
    up.type = PendingCmd::Type::KeyMatrix;
    up.a = row; up.b = col; up.flag = false;
    up.delaySamples = static_cast<int>(currentSampleRate_ * holdMs / 1000.0);
    enqueueCmd(up);
}

void OpenPSS480AudioProcessor::setKeyboardNote(int midiNote, bool down) {
    if (midiNote >= 36 && midiNote <= 84)
        uiActiveKeys_[midiNote - 36].store(down, std::memory_order_relaxed);
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::KeyNote;
    cmd.a = midiNote; cmd.flag = down;
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::setPitchWheel(float bipolarMinus1ToPlus1) {
    const float clamped = std::clamp(bipolarMinus1ToPlus1, -1.0f, 1.0f);
    pitchWheelNorm_.store(clamped, std::memory_order_relaxed);
    setParamSynced(apvts, "pitchWheel", clamped);
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::PitchWheel;
    cmd.a = static_cast<int>(normToPitchAdc7(clamped));
    cmd.b = normToPitchBend14(clamped);
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::setModWheel(float unipolar0To1) {
    const float clamped = std::clamp(unipolar0To1, 0.0f, 1.0f);
    modWheelNorm_.store(clamped, std::memory_order_relaxed);
    setParamSynced(apvts, "modWheel", clamped);
}

void OpenPSS480AudioProcessor::sendTestChord() {
    const int notes[4] = { 48, 60, 64, 67 };
    for (int i = 0; i < 4; ++i) {
        PendingCmd on;
        on.type = PendingCmd::Type::KeyNote;
        on.a = notes[i]; on.flag = true;
        on.delaySamples = static_cast<int>(currentSampleRate_ * (i * 0.025));
        enqueueCmd(on);

        PendingCmd off;
        off.type = PendingCmd::Type::KeyNote;
        off.a = notes[i]; off.flag = false;
        off.delaySamples = static_cast<int>(currentSampleRate_ * 0.75);
        enqueueCmd(off);
    }
}

void OpenPSS480AudioProcessor::selectVoiceByNumber(int voice0to99) {
    const int v = std::clamp(voice0to99, 0, 99);
    currentVoiceAtomic_.store(v, std::memory_order_relaxed);
    PendingCmd pc;
    pc.type = PendingCmd::Type::MidiShort;
    pc.midiBytes[0] = 0xC0;
    pc.midiBytes[1] = static_cast<uint8_t>(v);
    pc.midiLen = 2;
    enqueueCmd(pc);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::selectRhythmByNumber(int rhythm0to99) {
    const int r = std::clamp(rhythm0to99, 0, 99);
    const int tens = r / 10;
    const int ones = r % 10;
    auto digitRowCol = [](int d, int& row, int& col) {
        if (d < 5) { row = 0; col = d; }
        else       { row = 1; col = d - 5; }
    };
    auto queuePulse = [&](int row, int col, int startMs) {
        PendingCmd d;
        d.type = PendingCmd::Type::PanelButton;
        d.a = row; d.b = col; d.flag = true;
        d.delaySamples = static_cast<int>(currentSampleRate_ * startMs / 1000.0);
        enqueueCmd(d);

        PendingCmd u;
        u.type = PendingCmd::Type::PanelButton;
        u.a = row; u.b = col; u.flag = false;
        u.delaySamples = static_cast<int>(currentSampleRate_ * (startMs + 45) / 1000.0);
        enqueueCmd(u);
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
    PendingCmd sDown; sDown.type = PendingCmd::Type::PanelButton; sDown.a = 4; sDown.b = 5; sDown.flag = true;
    enqueueCmd(sDown);
    PendingCmd bDown; bDown.type = PendingCmd::Type::PanelButton; bDown.a = 4; bDown.b = b; bDown.flag = true;
    bDown.delaySamples = static_cast<int>(currentSampleRate_ * 0.03);
    enqueueCmd(bDown);
    PendingCmd bUp; bUp.type = PendingCmd::Type::PanelButton; bUp.a = 4; bUp.b = b; bUp.flag = false;
    bUp.delaySamples = static_cast<int>(currentSampleRate_ * 0.09);
    enqueueCmd(bUp);
    PendingCmd sUp; sUp.type = PendingCmd::Type::PanelButton; sUp.a = 4; sUp.b = 5; sUp.flag = false;
    sUp.delaySamples = static_cast<int>(currentSampleRate_ * 0.12);
    enqueueCmd(sUp);
    patchDirty_.store(false, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::resetHardware(bool factoryClear) {
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::Reset;
    cmd.flag = factoryClear;
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::allNotesOff() {
    midiCc_.clearPerformance();
    PendingCmd cmd;
    cmd.type = PendingCmd::Type::Panic;
    enqueueCmd(cmd);
}

void OpenPSS480AudioProcessor::drainPendingCommandsLocked(int numSamples) {
    // 1. Drain lock-free SPSC SysEx bytes directly into board UART ring
    uint8_t sxByte = 0;
    while (sysexTxFifo_.pop(sxByte)) {
        board_.sendMidiByte(sxByte);
        sendControlToSecondaryLocked(&sxByte, 1);
    }

    const int syncWindow = std::max(1, static_cast<int>(currentSampleRate_ * 0.08));
    auto executeCmd = [&](const PendingCmd& c) {
        switch (c.type) {
            case PendingCmd::Type::PanelButton: {
                board_.setButtonRaw(c.a, c.b, c.flag);
                // Keep rhythm, accompaniment, sync-break, and demo exclusively on primary board 0.
                const bool isRhythmOnly = (c.a == 8)
                                       || (c.a == 1 && c.b == 5)
                                       || (c.a == 0 && c.b >= 5)
                                       || (c.a == 7 && c.b == 7);
                if (!isRhythmOnly && secondary_->board.hasProgramRom()) {
                    secondary_->board.setButtonRaw(c.a, c.b, c.flag);
                    board2SyncSamples_ = std::max(board2SyncSamples_, syncWindow);
                    board2PanelEditDirty_ = true;
                }
                break;
            }
            case PendingCmd::Type::KeyMatrix:
                board_.setKeyMatrixRaw(c.a, c.b, c.flag);
                if (c.a == 10 && (c.b == 6 || c.b == 7) && secondary_->board.hasProgramRom()) {
                    secondary_->board.setKeyMatrixRaw(c.a, c.b, c.flag);
                    board2SyncSamples_ = std::max(board2SyncSamples_, syncWindow);
                    board2PanelEditDirty_ = true;
                }
                break;
            case PendingCmd::Type::KeyNote:
                board_.setKeyDown(c.a, c.flag);
                if (c.a >= 36 && c.a <= 84) uiActiveKeys_[c.a - 36].store(c.flag, std::memory_order_relaxed);
                break;
            case PendingCmd::Type::PitchWheel: {
                const uint8_t adc7 = static_cast<uint8_t>(c.a & 0x7F);
                board_.setPitchWheel(adc7);
                secondary_->board.setPitchWheel(adc7);
                const uint8_t pbMsg[3] = {
                    0xE0,
                    static_cast<uint8_t>(c.b & 0x7F),
                    static_cast<uint8_t>((c.b >> 7) & 0x7F)
                };
                board_.sendMidiBytes(pbMsg, 3);
                sendControlToSecondaryLocked(pbMsg, 3);
                break;
            }
            case PendingCmd::Type::MidiShort:
                if (c.midiLen > 0) {
                    board_.sendMidiBytes(c.midiBytes, c.midiLen);
                    sendControlToSecondaryLocked(c.midiBytes, c.midiLen);
                }
                break;
            case PendingCmd::Type::Reset:
                delayedCmdCount_ = 0;
                warmBootLocked(!c.flag);
                for (auto& k : uiActiveKeys_) k.store(false, std::memory_order_relaxed);
                pitchWheelNorm_.store(0.0f, std::memory_order_relaxed);
                modWheelNorm_.store(0.0f, std::memory_order_relaxed);
                safetyLimiter_.reset();
                resetAuxDelaysLocked();
                break;
            case PendingCmd::Type::Panic:
                releaseAllNotesLocked();
                break;
        }
    };

    // 1.5. Advance minimum button-scan hold windows (ensures sub-block clicks register on 65C02 while mouse-down holds stay depressed indefinitely)
    for (auto& rowArr : panelBtnMinHold_)
        for (int& rem : rowArr)
            rem = std::max(0, rem - numSamples);
    for (int& rem : keyRow10MinHold_)
        rem = std::max(0, rem - numSamples);

    const int minHoldSamples = std::max(1, static_cast<int>(currentSampleRate_ * 0.050));
    auto cancelDelayedRelease = [&](PendingCmd::Type t, int row, int col) {
        int dst = 0;
        for (int i = 0; i < delayedCmdCount_; ++i) {
            const auto& d = delayedCmds_[static_cast<size_t>(i)];
            if (d.type == t && d.a == row && d.b == col && !d.flag)
                continue;
            delayedCmds_[static_cast<size_t>(dst++)] = d;
        }
        delayedCmdCount_ = dst;
    };

    // 2. Pop new commands from lock-free SPSC ring
    PendingCmd c;
    while (uiCmdFifo_.pop(c)) {
        if (c.type == PendingCmd::Type::Reset) {
            delayedCmdCount_ = 0;
            panelBtnMinHold_ = {};
            keyRow10MinHold_ = {};
            executeCmd(c);
            continue;
        }
        if (c.delaySamples <= 0) {
            if (c.type == PendingCmd::Type::PanelButton && c.a >= 0 && c.a < 10 && c.b >= 0 && c.b < 8) {
                if (c.flag) {
                    cancelDelayedRelease(PendingCmd::Type::PanelButton, c.a, c.b);
                    panelBtnMinHold_[static_cast<size_t>(c.a)][static_cast<size_t>(c.b)] = minHoldSamples;
                    executeCmd(c);
                    continue;
                }
                const int rem = panelBtnMinHold_[static_cast<size_t>(c.a)][static_cast<size_t>(c.b)];
                panelBtnMinHold_[static_cast<size_t>(c.a)][static_cast<size_t>(c.b)] = 0;
                if (rem > 0 && delayedCmdCount_ < static_cast<int>(delayedCmds_.size())) {
                    c.delaySamples = rem;
                    delayedCmds_[static_cast<size_t>(delayedCmdCount_++)] = c;
                    continue;
                }
            }
            if (c.type == PendingCmd::Type::KeyMatrix && c.a == 10 && c.b >= 0 && c.b < 8) {
                if (c.flag) {
                    cancelDelayedRelease(PendingCmd::Type::KeyMatrix, c.a, c.b);
                    keyRow10MinHold_[static_cast<size_t>(c.b)] = minHoldSamples;
                    executeCmd(c);
                    continue;
                }
                const int rem = keyRow10MinHold_[static_cast<size_t>(c.b)];
                keyRow10MinHold_[static_cast<size_t>(c.b)] = 0;
                if (rem > 0 && delayedCmdCount_ < static_cast<int>(delayedCmds_.size())) {
                    c.delaySamples = rem;
                    delayedCmds_[static_cast<size_t>(delayedCmdCount_++)] = c;
                    continue;
                }
            }
            executeCmd(c);
        } else if (delayedCmdCount_ < static_cast<int>(delayedCmds_.size())) {
            delayedCmds_[static_cast<size_t>(delayedCmdCount_++)] = c;
        }
    }

    // 3. Advance delayed commands (audio-thread only, zero heap allocations)
    int writeIdx = 0;
    for (int i = 0; i < delayedCmdCount_; ++i) {
        auto& d = delayedCmds_[static_cast<size_t>(i)];
        if (d.delaySamples <= 0) {
            executeCmd(d);
        } else {
            d.delaySamples -= numSamples;
            delayedCmds_[static_cast<size_t>(writeIdx++)] = d;
        }
    }
    delayedCmdCount_ = writeIdx;
}

void OpenPSS480AudioProcessor::drainMidiTxLocked(juce::MidiBuffer& midiMessages, int samplePos) {
    uint8_t b = 0;
    while (board_.popMidiTxByte(b))
        midiOut_.pushByte(b, samplePos, midiMessages);
}

void OpenPSS480AudioProcessor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        board_.sendMidiByte(0xFA);
        midiClockPhase_ = 0.0;
    } else if (!playing && hostWasPlaying_) {
        board_.sendMidiByte(0xFC);
    }
    hostWasPlaying_ = playing;
    if (!playing) return;

    const double safeBpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 300.0);
    const double clocksPerSample = (safeBpm * 24.0) / (60.0 * currentSampleRate_);
    midiClockPhase_ += clocksPerSample * static_cast<double>(numSamples);
    while (midiClockPhase_ >= 1.0) {
        board_.sendMidiByte(0xF8);
        midiClockPhase_ -= 1.0;
    }
}

void OpenPSS480AudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();
    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    if (numSamples <= 0 || buffer.getNumChannels() <= 0) {
        // A VST3 host can send MIDI in a zero-sample call.
        for (const auto metadata : midiMessages)
            deferredMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }

    // On a lock miss after bounded pause-spin, keep the events for the next block so a note-off is never lost.
    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    int retry = 0;
    while (!lock.owns_lock() && retry < 8) {
        int spin = 0;
        while (spin < 64) {
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
            _mm_pause();
#elif defined(__aarch64__)
            __asm__ __volatile__("yield" ::: "memory");
#endif
            ++spin;
        }
        (void)lock.try_lock();
        ++retry;
    }
    if (!lock.owns_lock()) {
        for (const auto metadata : midiMessages)
            deferredMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }
    if (!deferredMidi_.isEmpty()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(deferredMidi_);
        deferredMidi_.clear();
    }
    notesReleasedForBypass_ = false;

    const auto rt = rtSettings_.read();
    const float masterGain = MidiCcMapping::valueForEntry(ccMasterGain_);
    const float fmMix = MidiCcMapping::valueForEntry(ccFmMix_);
    const float drumMix = MidiCcMapping::valueForEntry(ccDrumMix_);
    const bool analogFilter = MidiCcMapping::valueForEntry(ccAnalogFilter_) >= 0.5f;
    board_.setTurboMidi(rt.turboMidi);
    board_.setMasterGain(masterGain);
    board_.setFmMix(fmMix);
    board_.setDrumMix(drumMix);
    board_.setAnalogFilterEnabled(analogFilter);
    secondary_->board.setTurboMidi(rt.turboMidi);
    secondary_->board.setMasterGain(masterGain);
    secondary_->board.setFmMix(fmMix);
    secondary_->board.setDrumMix(drumMix);
    secondary_->board.setAnalogFilterEnabled(analogFilter);

    const float pwVal = std::clamp(MidiCcMapping::valueForEntry(ccPitchWheel_), -1.0f, 1.0f);
    if (std::abs(pwVal - lastPitchWheelApvts_) > 0.002f) {
        lastPitchWheelApvts_ = pwVal;
        pitchWheelNorm_.store(pwVal, std::memory_order_relaxed);
        const uint8_t adc7 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround((pwVal + 1.0f) * 63.5f)), 0, 127));
        const int pb14 = std::clamp(static_cast<int>(std::lround((pwVal + 1.0f) * 8191.5f)), 0, 16383);
        board_.setPitchWheel(adc7);
        secondary_->board.setPitchWheel(adc7);
        const uint8_t pbMsg[3] = { 0xE0, static_cast<uint8_t>(pb14 & 0x7F), static_cast<uint8_t>((pb14 >> 7) & 0x7F) };
        board_.sendMidiBytes(pbMsg, 3);
        sendControlToSecondaryLocked(pbMsg, 3);
    }
    const float mwVal = std::clamp(MidiCcMapping::valueForEntry(ccModWheel_), 0.0f, 1.0f);
    const int mwCc = std::clamp(static_cast<int>(std::lround(mwVal * 127.0f)), 0, 127);
    // The firmware silences a held note when CC 1 messages arrive less than about 6 ms apart.
    // Send a changed 7-bit value at most once per 10 ms, with the latest value.
    modWheelCcWait_ = std::max(0, modWheelCcWait_ - numSamples);
    if (mwCc != lastModWheelCc_ && modWheelCcWait_ == 0) {
        lastModWheelCc_ = mwCc;
        modWheelCcWait_ = static_cast<int>(currentSampleRate_ / 100.0);
        modWheelNorm_.store(mwVal, std::memory_order_relaxed);
        const uint8_t modMsg[3] = { 0xB0, 0x01, static_cast<uint8_t>(mwCc) };
        board_.sendMidiBytes(modMsg, 3);
        sendControlToSecondaryLocked(modMsg, 3);
    }
    if (hostModWheelMsg_[0] != 0 && modWheelCcWait_ == 0) {
        modWheelCcWait_ = static_cast<int>(currentSampleRate_ / 100.0);
        board_.sendMidiBytes(hostModWheelMsg_, 3);
        sendControlToSecondaryLocked(hostModWheelMsg_, 3);
        hostModWheelMsg_[0] = 0;
    }

    drainPendingCommandsLocked(numSamples);

    double hostBpm = 120.0;
    bool hostPlaying = false;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto bpm = pos->getBpm()) hostBpm = *bpm;
            hostPlaying = pos->getIsPlaying();
        }
    }
    emitMidiClockIfNeededLocked(numSamples, hostBpm, hostPlaying);

    // Bounds-check bus pointers directly against buffer.getNumChannels() so 1-ch buffers never read OOB.
    const int totalBufCh = buffer.getNumChannels();
    const int bus0Ch = getChannelCountOfBus(false, 0);
    const int mainCh = std::min(totalBufCh, std::max(1, bus0Ch));
    float* outL = buffer.getWritePointer(0);
    float* outR = (mainCh > 1) ? buffer.getWritePointer(1) : nullptr;

    float* fmL = nullptr;
    float* fmR = nullptr;
    int chOff = bus0Ch;
    const int bus1Ch = (getBusCount(false) > 1) ? getChannelCountOfBus(false, 1) : 0;
    if (getBusCount(false) > 1 && getBus(false, 1)->isEnabled() && bus1Ch >= 2 && chOff + 2 <= totalBufCh) {
        fmL = buffer.getWritePointer(chOff);
        fmR = buffer.getWritePointer(chOff + 1);
    }
    chOff += bus1Ch;
    float* drL = nullptr;
    float* drR = nullptr;
    const int bus2Ch = (getBusCount(false) > 2) ? getChannelCountOfBus(false, 2) : 0;
    if (getBusCount(false) > 2 && getBus(false, 2)->isEnabled() && bus2Ch >= 2 && chOff + 2 <= totalBufCh) {
        drL = buffer.getWritePointer(chOff);
        drR = buffer.getWritePointer(chOff + 1);
    }

    auto releaseMidiNote = [&](size_t ch, int note, const uint8_t (&msg3)[3]) {
        const int n7 = note & 0x7F;
        uint64_t& mask = (n7 < 64) ? activeNotesChLo_[ch] : activeNotesChHi_[ch];
        mask &= ~(1ULL << (n7 & 63));
        if (note >= 36 && note <= 84) uiActiveKeys_[note - 36].store(false, std::memory_order_relaxed);
        const int8_t owner = noteBoardOwner_[ch][static_cast<size_t>(n7)];
        if (owner < 0) {
            board_.sendMidiBytes(msg3, 3);
            if (hasBoard2ActivityLocked())
                sendControlToSecondaryLocked(msg3, 3);
            return;
        }
        noteBoardOwner_[ch][static_cast<size_t>(n7)] = -1;
        boardHeldCount_[static_cast<size_t>(owner)] = std::max(0, boardHeldCount_[static_cast<size_t>(owner)] - 1);
        if (owner == 1) {
            sendControlToSecondaryLocked(msg3, 3);
            const int tailHold = std::max(1, static_cast<int>(currentSampleRate_ * 0.05));
            board2TailSamples_ = std::max(board2TailSamples_, tailHold);
            return;
        }
        board_.sendMidiBytes(msg3, 3);
    };

    auto handleMidiMsg = [&](const juce::MidiMessage& msg, int sampleOffset) {
        const int sz = msg.getRawDataSize();
        const uint8_t* raw = msg.getRawData();
        if (sz <= 0 || raw == nullptr) return;
        if (msg.isSysEx()) {
            board_.sendMidiBytes(raw, static_cast<size_t>(sz));
            sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
            return;
        }
        if (rt.midiChannelFilter > 0 && msg.getChannel() != rt.midiChannelFilter) return;

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                releaseTrackedNotesLocked(static_cast<int>(raw[0] & 0x0Fu));
                uint64_t anyLo = 0, anyHi = 0;
                for (size_t c = 0; c < 16; ++c) { anyLo |= activeNotesChLo_[c]; anyHi |= activeNotesChHi_[c]; }
                for (int k = 36; k <= 84; ++k) {
                    const uint64_t m = (k < 64) ? anyLo : anyHi;
                    uiActiveKeys_[k - 36].store(((m >> (k & 63)) & 1ULL) != 0, std::memory_order_relaxed);
                }
                board_.sendMidiBytes(raw, static_cast<size_t>(sz));
                if (hasBoard2ActivityLocked())
                    sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
                if (cc == 120) {
                    safetyLimiter_.reset();
                    resetAuxDelaysLocked();
                }
                return;
            }
            if (cc == 121) {
                sustainDown_[raw[0] & 0x0Fu] = false;
                pitchWheelNorm_.store(0.0f, std::memory_order_relaxed);
                modWheelNorm_.store(0.0f, std::memory_order_relaxed);
                board_.setPitchWheel(0x40);
                secondary_->board.setPitchWheel(0x40);
                midiCc_.clearPerformance();
                board_.sendMidiBytes(raw, static_cast<size_t>(sz));
                sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
                return;
            }
            if (midiCc_.applyCc(cc, val)) {
                const float masterGainNow = MidiCcMapping::valueForEntry(ccMasterGain_);
                const float fmMixNow = MidiCcMapping::valueForEntry(ccFmMix_);
                const float drumMixNow = MidiCcMapping::valueForEntry(ccDrumMix_);
                const bool analogFilterNow = MidiCcMapping::valueForEntry(ccAnalogFilter_) >= 0.5f;
                board_.setMasterGain(masterGainNow);
                board_.setFmMix(fmMixNow);
                board_.setDrumMix(drumMixNow);
                board_.setAnalogFilterEnabled(analogFilterNow);
                secondary_->board.setMasterGain(masterGainNow);
                secondary_->board.setFmMix(fmMixNow);
                secondary_->board.setDrumMix(drumMixNow);
                secondary_->board.setAnalogFilterEnabled(analogFilterNow);
                return;
            }
            if (cc == 64 && rt.sustainInverted) {
                const uint8_t invVal = static_cast<uint8_t>(127 - val);
                sustainDown_[raw[0] & 0x0Fu] = invVal >= 64u;
                uint8_t inv[3] = { raw[0], 64u, invVal };
                board_.sendMidiBytes(inv, 3);
                sendControlToSecondaryLocked(inv, 3);
                return;
            }
            if (cc == 1) {
                modWheelNorm_.store(std::clamp(static_cast<float>(val) / 127.0f, 0.0f, 1.0f), std::memory_order_relaxed);
                // The mod wheel gate at the start of a later block sends the latest value.
                std::copy(raw, raw + 3, hostModWheelMsg_);
                return;
            }
            if (cc == 64)
                sustainDown_[raw[0] & 0x0Fu] = val >= 64;
            board_.sendMidiBytes(raw, static_cast<size_t>(sz));
            sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
            return;
        }
        if (msg.isProgramChange()) {
            if (rt.ignoreProgramChange) return;
            midiCc_.clearPerformance();
            board_.sendMidiBytes(raw, static_cast<size_t>(sz));
            sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
            return;
        }
        if (msg.isPitchWheel()) {
            const int pb14 = msg.getPitchWheelValue();
            const float norm = (pb14 < 8192)
                ? (static_cast<float>(pb14 - 8192) / 8192.0f)
                : (static_cast<float>(pb14 - 8192) / 8191.0f);
            const float clamped = std::clamp(norm, -1.0f, 1.0f);
            pitchWheelNorm_.store(clamped, std::memory_order_relaxed);
            const uint8_t adc7 = normToPitchAdc7(clamped);
            board_.setPitchWheel(adc7);
            secondary_->board.setPitchWheel(adc7);
            board_.sendMidiBytes(raw, static_cast<size_t>(sz));
            sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
            return;
        }
        if (msg.isNoteOn()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const uint8_t vel = static_cast<uint8_t>(suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve));
            uint8_t shaped[3] = { raw[0], static_cast<uint8_t>(note & 0x7F), vel };
            const size_t ch = raw[0] & 0x0Fu;
            if (vel == 0) {
                releaseMidiNote(ch, note, shaped);
                return;
            }
            const int n7 = note & 0x7F;
            uint64_t& mask = (n7 < 64) ? activeNotesChLo_[ch] : activeNotesChHi_[ch];
            mask |= (1ULL << (n7 & 63));
            if (note >= 36 && note <= 84) uiActiveKeys_[note - 36].store(true, std::memory_order_relaxed);

            int target = noteBoardOwner_[ch][static_cast<size_t>(n7)];
            if (target < 0) {
                const int load0 = std::max(boardHeldCount_[0], board_.fm().activeVoiceCount());
                const int load1 = std::max(boardHeldCount_[1], secondary_->board.fm().activeVoiceCount());
                // Prefer primary board 0 when completely idle or on percussion ch 16 so idle CPU stays 1x.
                const bool usePrimary = (ch == 15)
                                     || !secondary_->board.hasProgramRom()
                                     || (load0 == 0 && load1 == 0)
                                     || (load0 < load1)
                                     || (load0 == load1 && nextBoardForCh_[ch] == 0);
                target = usePrimary ? 0 : 1;
                if (ch != 15)
                    nextBoardForCh_[ch] = static_cast<uint8_t>(1 - target);
                noteBoardOwner_[ch][static_cast<size_t>(n7)] = static_cast<int8_t>(target);
                ++boardHeldCount_[static_cast<size_t>(target)];
            }
            if (target == 1) {
                sendControlToSecondaryLocked(shaped, 3);
                return;
            }
            midiOut_.hostNoteOn(shaped, sampleOffset, currentSampleRate_);
            board_.sendMidiBytes(shaped, 3);
            return;
        }
        if (msg.isNoteOff(true)) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            uint8_t shaped[3] = { raw[0], static_cast<uint8_t>(note & 0x7F), raw[2] };
            releaseMidiNote(raw[0] & 0x0Fu, note, shaped);
            return;
        }
        board_.sendMidiBytes(raw, static_cast<size_t>(sz));
        if (raw[0] < 0xF8u)
            sendControlToSecondaryLocked(raw, static_cast<size_t>(sz));
    };

    auto renderBoards = [&](int offset, int len) {
        if (len <= 0) return;
        float* const segOutL = outL + offset;
        float* const segOutR = outR ? (outR + offset) : nullptr;
        float* const segFmL = fmL ? (fmL + offset) : nullptr;
        float* const segFmR = fmR ? (fmR + offset) : nullptr;
        float* const segDrL = drL ? (drL + offset) : nullptr;
        float* const segDrR = drR ? (drR + offset) : nullptr;

        board_.renderAudioMulti(segOutL, segOutR, segFmL, segFmR, segDrL, segDrR, len, currentSampleRate_);
        if (!hasBoard2ActivityLocked()) {
            board2WasActive_ = false;
            return;
        }
        if (!board2WasActive_) {
            secondary_->board.snapGainsToTargets();
            board2WasActive_ = true;
        }

        float peak2 = 0.0f;
        int done = 0;
        while (done < len) {
            const int chunk = std::min(len - done, SecondaryBoard::kChunkSize);
            float* const b2MainL = secondary_->mainL.data();
            float* b2MainR = nullptr;
            if (segOutR != nullptr) b2MainR = secondary_->mainR.data();
            float* b2FmL = nullptr;
            float* b2FmR = nullptr;
            if (segFmL != nullptr) b2FmL = secondary_->fmL.data();
            if (segFmR != nullptr) b2FmR = secondary_->fmR.data();
            float* b2DrL = nullptr;
            float* b2DrR = nullptr;
            if (segDrL != nullptr) b2DrL = secondary_->drL.data();
            if (segDrR != nullptr) b2DrR = secondary_->drR.data();

            secondary_->board.renderAudioMulti(b2MainL, b2MainR, b2FmL, b2FmR, b2DrL, b2DrR, chunk, currentSampleRate_);

            auto mixInto = [chunk, done](float* base, const float* src) {
                if (base == nullptr || src == nullptr) return;
                float* const dst = base + done;
                std::transform(dst, dst + chunk, src, dst, std::plus<float>{});
            };
            mixInto(segOutL, b2MainL);
            mixInto(segOutR, b2MainR);
            mixInto(segFmL, b2FmL);
            mixInto(segFmR, b2FmR);
            mixInto(segDrL, b2DrL);
            mixInto(segDrR, b2DrR);

            auto maxAbs = [](const float* buf, int count) {
                return std::accumulate(buf, buf + count, 0.0f,
                                       [](float acc, float s) { return std::max(acc, std::fabs(s)); });
            };
            peak2 = std::max(peak2, maxAbs(b2MainL, chunk));
            if (b2MainR != nullptr)
                peak2 = std::max(peak2, maxAbs(b2MainR, chunk));
            done += chunk;
        }

        const int syncHold = std::max(1, static_cast<int>(currentSampleRate_ * 0.06));
        const int tailHold = std::max(1, static_cast<int>(currentSampleRate_ * 0.05));
        const bool pendingHw = secondary_->board.hasPendingMidiRx() || secondary_->board.hasAnySwitchDown();
        if (pendingHw)
            board2SyncSamples_ = std::max(board2SyncSamples_, syncHold);
        if (!pendingHw && board2SyncSamples_ > 0) {
            board2SyncSamples_ = std::max(0, board2SyncSamples_ - len);
            if (board2SyncSamples_ == 0 && board2PanelEditDirty_) {
                // Reconcile user banks + live 32-byte voice buffer and Symphonic relay
                // in case key-repeat timing differed while the secondary board slept.
                const auto& srcRam = board_.sram();
                auto& dstRam = secondary_->board.sramMutable();
                std::copy_n(srcRam.data() + 0x0580, 0x00C0, dstRam.data() + 0x0580);
                secondary_->board.setStereoSymphonicEnabled(board_.stereoSymphonicEnabled());
                board2PanelEditDirty_ = false;
            }
        }
        const bool audioAlive = boardHeldCount_[1] > 0
                             || secondary_->board.fm().activeVoiceCount() > 0
                             || peak2 > 1.0e-5f;
        if (audioAlive)
            board2TailSamples_ = tailHold;
        if (!audioAlive && board2TailSamples_ > 0)
            board2TailSamples_ = std::max(0, board2TailSamples_ - len);
    };

    // Sample-accurate MIDI sub-block rendering!
    int cursor = 0;
    for (const auto metadata : midiMessages) {
        const int evPos = std::clamp(metadata.samplePosition, cursor, numSamples);
        if (evPos > cursor) {
            renderBoards(cursor, evPos - cursor);
            cursor = evPos;
        }
        handleMidiMsg(metadata.getMessage(), evPos);
    }
    if (cursor < numSamples)
        renderBoards(cursor, numSamples - cursor);

    // Master Volume + Safety Limiter on Main stereo output; align aux stems to PDC lookahead delay
    const auto activeLimiterMode = suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode);
    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter_.setMode(activeLimiterMode);
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR ? outR : outL, numSamples);
    alignAuxDelaysLocked(activeLimiterMode, fmL, fmR, drL, drR, numSamples);

    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR ? outR : outL, numSamples, currentSampleRate_);
    const float* tapPtrs[2] = { outL, outR ? outR : outL };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    float pkL = 0.0f, pkR = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        pkL = std::max(pkL, std::fabs(outL[i]));
        if (outR) pkR = std::max(pkR, std::fabs(outR[i]));
    }
    if (!outR) pkR = pkL;
    peakMeterL_.store(std::max(pkL, peakMeterL_.load(std::memory_order_relaxed) * 0.88f), std::memory_order_relaxed);
    peakMeterR_.store(std::max(pkR, peakMeterR_.load(std::memory_order_relaxed) * 0.88f), std::memory_order_relaxed);

    midiMessages.clear();
    drainMidiTxLocked(midiMessages, numSamples - 1);
    midiOut_.endBlock(numSamples);

    const auto t1 = std::chrono::steady_clock::now();
    const double blockUs = (static_cast<double>(numSamples) / currentSampleRate_) * 1e6;
    const double spentUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const float instantPct = (blockUs > 1.0) ? static_cast<float>(std::clamp(spentUs / blockUs * 100.0, 0.0, 100.0)) : 0.0f;
    lastCpuPct_ = 0.85f * lastCpuPct_ + 0.15f * instantPct;

    publishTelemetryLocked();
}

int OpenPSS480AudioProcessor::getCurrentProgram() {
    return std::clamp(currentVoiceAtomic_.load(std::memory_order_relaxed), 0, 99);
}

void OpenPSS480AudioProcessor::setCurrentProgram(int index) {
    selectVoiceByNumber(index);
}

const juce::String OpenPSS480AudioProcessor::getProgramName(int index) {
    if (index >= 0 && index < 100)
        return juce::String(index).paddedLeft('0', 2) + " " + juce::String(pss480::kVoiceNames[index]);
    return {};
}

void OpenPSS480AudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::ValueTree root("OpenPSS480State");
    root.setProperty("version", 2, nullptr);
    root.addChild(apvts.copyState(), -1, nullptr);

    std::vector<uint8_t> sram(pss480::PSS480Board::kSramSize);
    std::vector<uint8_t> liveEdit(pss480::PSS480Board::kLiveEditSize);
    juce::String pgmPathCopy;
    juce::String wavePathCopy;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        std::memcpy(sram.data(), board_.sram().data(), sram.size());
        board_.copyLiveEditState(liveEdit.data());
        pgmPathCopy = pgmPath_;
        wavePathCopy = wavePath_;
    }
    root.setProperty("pgmPath", pgmPathCopy, nullptr);
    root.setProperty("wavePath", wavePathCopy, nullptr);
    root.setProperty("voice", currentVoiceAtomic_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("sramB64", juce::Base64::toBase64(sram.data(), sram.size()), nullptr);
    root.setProperty("liveEditB64", juce::Base64::toBase64(liveEdit.data(), liveEdit.size()), nullptr);
    midiCc_.writeState(root);
    if (auto abXml = abSlots_.toXml()) root.addChild(juce::ValueTree::fromXml(*abXml), -1, nullptr);
    if (auto extXml = extSettings_.toXml()) root.addChild(juce::ValueTree::fromXml(*extXml), -1, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void OpenPSS480AudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (!data || sizeInBytes < 8) return;
    if (lastSession_.shouldIgnoreIncomingState()) return;

    bool restoredOk = false;
    {
        auto suppress = lastSession_.suppressMarkingDirty();

        bool prevLock = false;
        float prevMasterDb = 0.0f;
        int prevLimiterMode = 0;
        float prevCeilingDb = -0.3f;
        {
            std::lock_guard<std::mutex> lock(boardMutex_);
            prevLock = extSettings_.rt.lockMasterSection;
            prevMasterDb = extSettings_.rt.masterVolumeDb;
            prevLimiterMode = extSettings_.rt.limiterMode;
            prevCeilingDb = extSettings_.rt.limiterCeilingDb;
        }
        auto* masterGainParam = apvts.getParameter("masterGain");
        const float prevMasterGainNorm = masterGainParam != nullptr ? masterGainParam->getValue() : 0.75f;

        // Check legacy v1 binary blob ("P480" header) first for 100% backward compatibility!
        bool handledLegacyV1 = false;
        if (sizeInBytes >= 16) {
            juce::MemoryInputStream mis(data, static_cast<size_t>(sizeInBytes), false);
            const uint32_t magic = static_cast<uint32_t>(mis.readInt());
            const uint32_t ver = static_cast<uint32_t>(mis.readInt());
            if (magic == kStateMagic && ver == kStateVersion) {
                handledLegacyV1 = true;
                const juce::String xmlStr = mis.readString();
                if (xmlStr.isNotEmpty()) {
                    if (auto xml = juce::parseXML(xmlStr))
                        apvts.replaceState(juce::ValueTree::fromXml(*xml));
                }
                if (prevLock && masterGainParam != nullptr)
                    masterGainParam->setValueNotifyingHost(prevMasterGainNorm);
                const juce::String savedPgm = mis.readString();
                const juce::String savedWave = mis.readString();
                if (!pgmLoaded_.load(std::memory_order_relaxed) && savedPgm.isNotEmpty()) {
                    juce::String msg; loadRomFile(juce::File(savedPgm), msg);
                }
                if (!waveLoaded_.load(std::memory_order_relaxed) && savedWave.isNotEmpty()) {
                    juce::String msg; loadRomFile(juce::File(savedWave), msg);
                }
                const int sramLen = mis.readInt();
                if (sramLen == static_cast<int>(pss480::PSS480Board::kSramSize) && mis.getNumBytesRemaining() >= sramLen) {
                    std::vector<uint8_t> sram(static_cast<size_t>(sramLen));
                    mis.read(sram.data(), sramLen);
                    std::lock_guard<std::mutex> lock(boardMutex_);
                    board_.loadSramState(sram.data(), sram.size());
                    if (board_.hasProgramRom()) warmBootLocked(true);
                    publishTelemetryLocked();
                }
                lastSavedBlock_ = capturePatchStateBlock();
                restoredOk = true;
            }
        }

        if (!handledLegacyV1) {
            // Modern v2 XML state (<OpenPSS480State>)
            auto xml = getXmlFromBinary(data, sizeInBytes);
            if (xml) {
                juce::ValueTree root = juce::ValueTree::fromXml(*xml);
                if (root.isValid()) {
                    if (auto paramsTree = root.getChildWithName(apvts.state.getType()); paramsTree.isValid())
                        apvts.replaceState(paramsTree.createCopy());
                    if (prevLock && masterGainParam != nullptr)
                        masterGainParam->setValueNotifyingHost(prevMasterGainNorm);

                    const juce::String savedPgm = root.getProperty("pgmPath").toString();
                    const juce::String savedWave = root.getProperty("wavePath").toString();
                    if (savedPgm.isNotEmpty() && savedPgm != pgmPath_) {
                        juce::String msg; loadRomFile(juce::File(savedPgm), msg);
                    }
                    if (savedWave.isNotEmpty() && savedWave != wavePath_) {
                        juce::String msg; loadRomFile(juce::File(savedWave), msg);
                    }

                    const juce::String sramB64 = root.getProperty("sramB64").toString();
                    const juce::String liveB64 = root.getProperty("liveEditB64").toString();
                    bool extRestored = false;
                    int restoredLat = 0;
                    {
                        std::lock_guard<std::mutex> lock(boardMutex_);
                        if (sramB64.isNotEmpty()) {
                            juce::MemoryBlock mb;
                            if (mb.fromBase64Encoding(sramB64) && mb.getSize() == pss480::PSS480Board::kSramSize) {
                                board_.loadSramState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                                if (board_.hasProgramRom()) warmBootLocked(true);
                            }
                        }
                        // Overlay live unsaved edit buffer AFTER warm boot so unsaved panel edits survive DAW reload!
                        if (liveB64.isNotEmpty()) {
                            juce::MemoryBlock mb;
                            if (mb.fromBase64Encoding(liveB64)) {
                                board_.loadLiveEditState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                                secondary_->board.loadLiveEditState(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                                // Keep rhythm/accompaniment exclusive to primary board 0 after state restore.
                                secondary_->board.sramMutable()[0x2107 - 0x2000] &= static_cast<uint8_t>(~0x05u);
                                secondary_->board.releaseAllKeys();
                                secondary_->board.releaseAllButtons();
                            }
                        }
                        midiCc_.restoreState(root);
                        if (auto abTree = root.getChildWithName("OpenAMAbCompare"); abTree.isValid()) {
                            if (auto abXml = abTree.createXml()) abSlots_.fromXml(abXml.get());
                        }
                        if (auto extTree = root.getChildWithName("OpenAMExtendedSettings"); extTree.isValid()) {
                            if (auto extXml = extTree.createXml()) {
                                suite::ExtendedSettings restored;
                                restored.fromXml(extXml.get());
                                if (prevLock) {
                                    restored.rt.lockMasterSection = true;
                                    restored.rt.masterVolumeDb = prevMasterDb;
                                    restored.rt.limiterMode = prevLimiterMode;
                                    restored.rt.limiterCeilingDb = prevCeilingDb;
                                }
                                extSettings_ = restored;
                                rtSettings_.publish(extSettings_.rt);
                                const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
                                safetyLimiter_.setMode(mode);
                                safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
                                safetyLimiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
                                restoredLat = suite::SafetyLimiter::latencyForMode(mode);
                                extRestored = true;
                            }
                        }
                        if (root.hasProperty("editorWidth"))
                            savedEditorW_.store(int(root.getProperty("editorWidth")), std::memory_order_relaxed);
                        if (root.hasProperty("editorHeight"))
                            savedEditorH_.store(int(root.getProperty("editorHeight")), std::memory_order_relaxed);
                        publishTelemetryLocked();
                    }
                    if (extRestored)
                        setLatencySamples(restoredLat);

                    lastSavedBlock_ = capturePatchStateBlock();
                    restoredOk = true;
                }
            }
        }

        // replaceState skips a bool when its stored value (such as 0.6) snaps to the restored value.
        // Store the snapped value so the host reads back 0 or 1.
        if (restoredOk) {
            for (auto* p : getParameters())
                if (auto* b = dynamic_cast<juce::AudioParameterBool*>(p))
                    p->setValue(b->get() ? 1.0f : 0.0f);
        }
    }

    if (restoredOk)
        lastSession_.onExternalStateRestored();
}

OpenPSS480AudioProcessor::Telemetry OpenPSS480AudioProcessor::getTelemetry() const {
    return telemetryBuf_.read();
}

void OpenPSS480AudioProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
    safetyLimiter_.setMode(mode);
    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
    safetyLimiter_.setMasterVolumeDb(extSettings_.rt.masterVolumeDb);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;

    // 1. Default Bank: Alan M Bank A (100 1-hop translated YM3420 voices)
    {
        const auto& names = bundledAlanMVoiceNames();
        const int count = static_cast<int>(std::max<size_t>(0, BinaryData::Alan_M_PSS480_Bank_A_syxSize / kFormat00VoiceBytes));
        suite::BankRecord b;
        b.id = "alan_m_bank_a";
        b.name = "Alan M Bank A";
        b.kind = suite::BankKind::Factory;
        b.readOnly = true;
        b.originalIndex = 0;
        const auto* raw = reinterpret_cast<const uint8_t*>(BinaryData::Alan_M_PSS480_Bank_A_syx);
        for (int v = 0; v < count; ++v) {
            suite::PatchRecord r;
            r.uri = "alan_m_bank_a::" + juce::String(v).paddedLeft('0', 3);
            r.bankId = b.id;
            r.bankIndex = 0;
            r.slotIndex = v;
            r.name = (static_cast<size_t>(v) < names.size())
                         ? juce::String(names[static_cast<size_t>(v)])
                         : (juce::String(v).paddedLeft('0', 2) + " Alan M Voice");
            r.stdCategory = suite::mapNativeCategoryToStandard({}, r.name);
            r.readOnly = true;
            r.contentHash = suite::fnv1a64(raw + static_cast<size_t>(v) * kFormat00VoiceBytes, kFormat00VoiceBytes);
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }

    // 2. Factory ROM Bank (100 PSS-480 Voices 00..99)
    {
        suite::BankRecord b;
        b.id = "factory_voices";
        b.name = "PSS-480 Factory Voices (00-99)";
        b.kind = suite::BankKind::Factory;
        b.readOnly = true;
        b.originalIndex = 1;
        for (int v = 0; v < 100; ++v) {
            suite::PatchRecord r;
            r.uri = "factory_voices::" + juce::String(v).paddedLeft('0', 2);
            r.bankId = b.id;
            r.bankIndex = 1;
            r.slotIndex = v;
            r.name = juce::String(v).paddedLeft('0', 2) + " " + juce::String(pss480::kVoiceNames[v]);
            r.stdCategory = (v < 20) ? "Keys" : (v < 45) ? "Strings" : (v < 70) ? "Brass" : (v < 85) ? "Lead" : "FX";
            r.readOnly = true;
            r.contentHash = suite::fnv1a64(r.uri.toRawUTF8(), r.uri.getNumBytesAsUTF8());
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }

    // 3. Hardware Digital Synthesizer User Banks 1..5 (SRAM)
    {
        suite::BankRecord b;
        b.id = "hw_user_banks";
        b.name = "Hardware Digital Synth Banks (1-5)";
        b.kind = suite::BankKind::HardwareRom;
        b.readOnly = false;
        b.originalIndex = 2;
        for (int s = 0; s < 5; ++s) {
            suite::PatchRecord r;
            r.uri = "hw_user_banks::" + juce::String(s + 1);
            r.bankId = b.id;
            r.bankIndex = 2;
            r.slotIndex = s;
            r.name = "User Bank " + juce::String(s + 1);
            r.stdCategory = "Lead";
            r.readOnly = false;
            r.contentHash = suite::fnv1a64(r.uri.toRawUTF8(), r.uri.getNumBytesAsUTF8());
            b.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(b));
    }

    // 3. Unlimited User Patch Banks on Disk
    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder,
                          bool recursive = true, bool readOnly = false, bool skipIfEmpty = false) {
        const auto files = suite::PatchBankManager::collectPatchFiles(
            folder, ".pss480patch;.syx;.xml", patchManager_.zipCacheDirectory(), recursive);
        if (skipIfEmpty && files.empty())
            return;
        const int idx = static_cast<int>(banks.size());
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = readOnly;
        b.originalIndex = idx;
        b.folderPath = folder;
        int slot = 0;
        for (const auto& f : files) {
            suite::PatchRecord rec;
            rec.uri = bankId + "::" + juce::String(slot) + "::" + f.getFileNameWithoutExtension();
            rec.bankId = bankId;
            rec.bankIndex = idx;
            rec.slotIndex = slot++;
            rec.name = f.getFileNameWithoutExtension();
            rec.stdCategory = "Keys";
            rec.readOnly = readOnly;
            rec.sourceFile = f;
            juce::MemoryBlock bytes;
            if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
            b.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(b));
    };

    scanFolder("user_default", "User Patches", userBanksRoot_.getChildFile("User"));
    if (userBanksRoot_.isDirectory()) {
        // Non-recursive root scan picks up loose files/.zips without double-counting subfolders.
        scanFolder("user_root", "UserBanks Root", userBanksRoot_, false, false, true);
        for (const auto& sub : userBanksRoot_.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.getFileName() == "User") continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled) continue;
        const juce::File target(src.path);
        if (!target.exists()) continue;
        scanFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, true, true);
    }

    patchManager_.setBanks(std::move(banks));
}

bool OpenPSS480AudioProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankId == "alan_m_bank_a") {
        std::array<uint8_t, kFormat00VoiceBytes> pkt{};
        if (!loadBundledAlanMVoice72(rec.slotIndex, pkt, 0))
            return false;
        for (uint8_t b : pkt)
            (void)sysexTxFifo_.push(b);
        PendingCmd d;
        d.type = PendingCmd::Type::PanelButton;
        d.a = 4;
        d.b = 0;
        d.flag = true;
        d.delaySamples = static_cast<int>(currentSampleRate_ * 0.045);
        enqueueCmd(d);
        PendingCmd u = d;
        u.flag = false;
        u.delaySamples = static_cast<int>(currentSampleRate_ * 0.100);
        enqueueCmd(u);
        patchDirty_.store(false, std::memory_order_relaxed);
        lastSession_.markDirty();
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == "factory_voices") {
        selectVoiceByNumber(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == "hw_user_banks") {
        pressPanelButtonPulse(4, std::clamp(rec.slotIndex, 0, 4), 55);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.sourceFile.existsAsFile()) {
        const auto ext = rec.sourceFile.getFileExtension().toLowerCase();
        if (ext == ".syx") {
            juce::String msg;
            if (loadSysExFile(rec.sourceFile, msg)) {
                patchManager_.recordRecent(rec.uri);
                return true;
            }
            return false;
        }
        juce::MemoryBlock mb;
        if (rec.sourceFile.loadFileAsData(mb) && mb.getSize() > 0) {
            applyPatchStateBlock(mb, true);
            patchManager_.recordRecent(rec.uri);
            return true;
        }
    }
    return false;
}

bool OpenPSS480AudioProcessor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId) {
    juce::File folder = userBanksRoot_.getChildFile("User");
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.getFullPathName().isNotEmpty()) {
            folder = b.folderPath;
            break;
        }
    }
    folder.createDirectory();
    const auto safe = juce::File::createLegalFileName(name.trim().isEmpty() ? "Untitled" : name.trim());
    const juce::File dst = folder.getChildFile(safe + ".pss480patch");
    const auto mb = capturePatchStateBlock();
    if (!dst.replaceWithData(mb.getData(), mb.getSize())) return false;
    lastSavedBlock_ = mb;
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenPSS480AudioProcessor::revertToSavedPatch() {
    if (lastSavedBlock_.getSize() > 0) applyPatchStateBlock(lastSavedBlock_);
}

void OpenPSS480AudioProcessor::initPatch() {
    selectVoiceByNumber(0);
    setParamSynced(apvts, "fmMix", 1.0f);
    setParamSynced(apvts, "drumMix", 1.0f);
    setParamSynced(apvts, "analogFilter", 1.0f);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts, std::clamp(amount, 0.05f, 1.0f),
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [this](const juce::String& id) {
            return (extSettings_.rt.lockMasterSection && id == "masterGain") || id == "pitchWheel";
        },
        static_cast<uint32_t>(juce::Time::getMillisecondCounter()));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::copyPatchToClipboard() { clipboardBlock_ = capturePatchStateBlock(); }
bool OpenPSS480AudioProcessor::pastePatchFromClipboard() {
    if (clipboardBlock_.getSize() == 0) return false;
    applyPatchStateBlock(clipboardBlock_, true);
    return true;
}

bool OpenPSS480AudioProcessor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile()) return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx" || ext == ".bin" || ext == ".rom" || ext == ".zip") {
        juce::String msg;
        return loadRomFile(file, msg);
    }
    juce::MemoryBlock mb;
    if (file.loadFileAsData(mb) && mb.getSize() > 0) {
        applyPatchStateBlock(mb, true);
        return true;
    }
    return false;
}

bool OpenPSS480AudioProcessor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<juce::File> files;
    if (userBanksRoot_.isDirectory()) {
        for (const auto& f : userBanksRoot_.findChildFiles(juce::File::findFiles, true, "*.pss480patch;*.syx"))
            files.push_back(f);
    }
    if (files.empty()) {
        juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss480_current.syx");
        if (exportVoiceSysex(tmp)) files.push_back(tmp);
    }
    return suite::PatchBankManager::exportFilesToZip(destZip, files);
}

bool OpenPSS480AudioProcessor::createUserPatchBank(const juce::String& name) {
    const auto safe = juce::File::createLegalFileName(name.trim());
    if (safe.isEmpty()) return false;
    const bool ok = userBanksRoot_.getChildFile(safe).createDirectory().wasOk();
    rebuildPatchManagerBanks();
    return ok;
}

bool OpenPSS480AudioProcessor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto safe = juce::File::createLegalFileName(newName.trim());
    if (safe.isEmpty()) return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const bool ok = b.folderPath.moveFileTo(b.folderPath.getParentDirectory().getChildFile(safe));
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

bool OpenPSS480AudioProcessor::duplicateUserPatchBank(const juce::String& bankId) {
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const auto dst = b.folderPath.getParentDirectory().getChildFile(b.folderPath.getFileName() + " Copy");
            const bool ok = b.folderPath.copyDirectoryTo(dst);
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

bool OpenPSS480AudioProcessor::deleteUserPatchBank(const juce::String& bankId) {
    if (bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id == bankId && b.kind == suite::BankKind::User && b.folderPath.isDirectory()) {
            const bool ok = b.folderPath.deleteRecursively();
            rebuildPatchManagerBanks();
            return ok;
        }
    }
    return false;
}

juce::MemoryBlock OpenPSS480AudioProcessor::capturePatchStateBlock(bool tryLock) {
    std::vector<uint8_t> live(pss480::PSS480Board::kLiveEditSize);
    {
        std::unique_lock<std::mutex> lock(boardMutex_, std::defer_lock);
        if (tryLock && !lock.try_lock())
            return {};
        if (!tryLock)
            lock.lock();
        board_.copyLiveEditState(live.data());
    }
    juce::ValueTree t("PSS480Patch");
    t.addChild(apvts.copyState(), -1, nullptr);
    t.setProperty("live", juce::MemoryBlock(live.data(), live.size()), nullptr);
    juce::MemoryBlock mb;
    juce::MemoryOutputStream mos(mb, false);
    t.writeToStream(mos);
    return mb;
}

void OpenPSS480AudioProcessor::applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked) {
    if (mb.getSize() == 0) return;
    auto t = juce::ValueTree::readFromData(mb.getData(), mb.getSize());
    if (!t.isValid()) return;
    std::vector<std::pair<juce::RangedAudioParameter*, float>> preserved;
    if (preserveLocked) {
        const bool lockMaster = extSettings_.rt.lockMasterSection;
        for (auto* p : getParameters()) {
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                const auto id = ranged->getParameterID();
                if (midiCc_.isLocked(id) || (lockMaster && id == "masterGain"))
                    preserved.emplace_back(ranged, ranged->getValue());
            }
        }
    }
    if (auto paramsTree = t.getChildWithName(apvts.state.getType()); paramsTree.isValid())
        apvts.replaceState(paramsTree.createCopy());
    for (const auto& [ranged, val] : preserved)
        ranged->setValueNotifyingHost(val);
    if (const auto* lb = t.getProperty("live").getBinaryData(); lb != nullptr && lb->getSize() > 0) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        board_.loadLiveEditState(static_cast<const uint8_t*>(lb->getData()), lb->getSize());
        if (board_.hasProgramRom()) {
            secondary_->board.loadSramState(board_.sram().data(), board_.sram().size());
            secondary_->board.reset(true);
            const int bootSamples = static_cast<int>(pss480::YM3420Fm::kSampleRateHz * 0.75);
            int i = 0;
            while (i++ < bootSamples) {
                float l = 0.0f, r = 0.0f;
                secondary_->board.stepNativeSample(l, r);
            }
            const auto& srcRam = board_.sram();
            auto& dstRam = secondary_->board.sramMutable();
            dstRam[0x054C] = srcRam[0x054C];
            std::copy_n(srcRam.data() + 0x0580, 0x00C0, dstRam.data() + 0x0580);
            secondary_->board.setStereoSymphonicEnabled(board_.stereoSymphonicEnabled());
        }
        clearBoardRoutingLocked();
        publishTelemetryLocked();
    }
}

bool OpenPSS480AudioProcessor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenPSS480AudioProcessor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenPSS480AudioProcessor::canUndo() const { return undo_.canUndo(); }
bool OpenPSS480AudioProcessor::canRedo() const { return undo_.canRedo(); }

void OpenPSS480AudioProcessor::selectAbSlot(int slot) {
    abSlots_.selectSlot(
        slot,
        [this]() { return capturePatchStateBlock(); },
        [this](const juce::MemoryBlock& mb) { applyPatchStateBlock(mb); });
    lastSession_.markDirty();
}

void OpenPSS480AudioProcessor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchStateBlock(); });
    lastSession_.markDirty();
}

juce::File OpenPSS480AudioProcessor::renderPreviewWav() {
    constexpr double sr = 44100.0;
    constexpr int totalSamples = 44100 * 2;
    juce::AudioBuffer<float> out(2, totalSamples);
    out.clear();

    // Synthesize a clean FM preview tone if ROM is absent, or render live board if loaded
    if (hasProgramRom()) {
        std::lock_guard<std::mutex> lock(boardMutex_);
        const int notes[3] = { 60, 64, 67 };
        for (int n : notes) board_.setKeyDown(n, true);
        board_.renderAudio(out.getWritePointer(0), out.getWritePointer(1), totalSamples / 2, sr);
        for (int n : notes) board_.setKeyDown(n, false);
        board_.renderAudio(out.getWritePointer(0) + totalSamples / 2,
                           out.getWritePointer(1) + totalSamples / 2, totalSamples / 2, sr);
    } else {
        for (int i = 0; i < totalSamples; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(sr);
            const float env = std::exp(-t * 2.2f);
            const float mod = std::sin(6.2831853f * 523.25f * t) * 1.4f * env;
            const float s = 0.25f * env * std::sin(6.2831853f * 261.63f * t + mod);
            out.setSample(0, i, s);
            out.setSample(1, i, s);
        }
    }

    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS480-Preview.wav");
    dst.deleteFile();
    juce::WavAudioFormat wav;
    if (auto os = dst.createOutputStream()) {
        if (auto* w = wav.createWriterFor(os.get(), sr, 2, 24, {}, 0)) {
            os.release();
            w->writeFromAudioSampleBuffer(out, 0, totalSamples);
            delete w;
        }
    }
    return dst;
}

juce::File OpenPSS480AudioProcessor::renderSeqMidiClip() {
    // Export current PSS-480 Auto-Accompaniment rhythm + FM chord pattern as a standard 480-PPQ .mid clip!
    constexpr int tpq = 480;
    const auto t = getTelemetry();
    const int bpm = std::clamp(t.tempoBpm > 30 ? t.tempoBpm : 120, 40, 240);

    juce::MidiMessageSequence seq;
    seq.addEvent(juce::MidiMessage::tempoMetaEvent(60000000 / bpm), 0.0);
    seq.addEvent(juce::MidiMessage::programChange(1, std::clamp(t.voiceNumber, 0, 99)), 0.0);

    // 2-bar PSS-480 groove: FM synth chord + bassline (Ch 1) + RYP7 drum rhythm (Ch 10)
    const int chords[2][4] = { { 48, 60, 64, 67 }, { 43, 59, 62, 67 } };
    for (int bar = 0; bar < 2; ++bar) {
        const double barStart = bar * 4.0 * tpq;
        for (int n : chords[bar]) {
            seq.addEvent(juce::MidiMessage::noteOn(1, n, static_cast<uint8_t>(96)), barStart);
            seq.addEvent(juce::MidiMessage::noteOff(1, n), barStart + 3.5 * tpq);
        }
        for (int step = 0; step < 8; ++step) {
            const double st = barStart + step * 0.5 * tpq;
            // Closed Hi-Hat every 8th note, Kick on 1 & 3, Snare on 2 & 4
            seq.addEvent(juce::MidiMessage::noteOn(10, 42, static_cast<uint8_t>(84)), st);
            seq.addEvent(juce::MidiMessage::noteOff(10, 42), st + 0.25 * tpq);
            if (step == 0 || step == 4) {
                seq.addEvent(juce::MidiMessage::noteOn(10, 36, static_cast<uint8_t>(112)), st);
                seq.addEvent(juce::MidiMessage::noteOff(10, 36), st + 0.25 * tpq);
            }
            if (step == 2 || step == 6) {
                seq.addEvent(juce::MidiMessage::noteOn(10, 38, static_cast<uint8_t>(104)), st);
                seq.addEvent(juce::MidiMessage::noteOff(10, 38), st + 0.25 * tpq);
            }
        }
    }
    seq.updateMatchedPairs();

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(tpq);
    mf.addTrack(seq);
    const juce::File dst = juce::File::getSpecialLocation(juce::File::tempDirectory)
                               .getChildFile("OpenAM-PSS480-Pattern.mid");
    dst.deleteFile();
    if (auto os = dst.createOutputStream()) mf.writeTo(*os);
    return dst;
}

juce::AudioProcessorEditor* OpenPSS480AudioProcessor::createEditor() {
    return new OpenPSS480AudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenPSS480AudioProcessor();
}
