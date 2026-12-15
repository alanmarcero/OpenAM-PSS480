// Headless UI screenshot generator and real JUCE VST3 host validation tool for OpenPSS480.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

namespace {

bool saveComponentPng(juce::Component& comp, const juce::String& relPath) {
    juce::Image img(juce::Image::ARGB, comp.getWidth(), comp.getHeight(), true);
    {
        juce::Graphics g(img);
        comp.paintEntireComponent(g, false);
    }
    juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile(relPath);
    outFile.getParentDirectory().createDirectory();
    juce::FileOutputStream fos(outFile);
    if (!fos.openedOk()) {
        std::printf("ERROR: failed to open %s\n", outFile.getFullPathName().toRawUTF8());
        return false;
    }
    fos.setPosition(0);
    fos.truncate();
    juce::PNGImageFormat png;
    const bool ok = png.writeImageToStream(img, fos);
    std::printf("Wrote screenshot (%dx%d): %s [%s]\n",
                img.getWidth(), img.getHeight(), outFile.getFullPathName().toRawUTF8(),
                ok ? "OK" : "FAIL");
    return ok;
}

int validateVst3Bundle(const juce::String& vst3Path) {
    juce::File f(vst3Path);
    if (!f.exists()) {
        f = juce::File::getCurrentWorkingDirectory().getChildFile(vst3Path);
    }
    if (!f.exists()) {
        std::printf("VST3 VALIDATION ERROR: not found: %s\n", vst3Path.toRawUTF8());
        return 1;
    }

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descs;
    format.findAllTypesForFile(descs, f.getFullPathName());
    if (descs.isEmpty()) {
        std::printf("VST3 VALIDATION ERROR: findAllTypesForFile returned 0 plugins for %s\n",
                    f.getFullPathName().toRawUTF8());
        return 1;
    }

    const auto& d = *descs[0];
    std::printf("VST3 Scan OK: name='%s' manufacturer='%s' version='%s' isInstrument=%d\n",
                d.name.toRawUTF8(), d.manufacturerName.toRawUTF8(),
                d.version.toRawUTF8(), d.isInstrument ? 1 : 0);

    juce::String err;
    auto inst = format.createInstanceFromDescription(d, 44100.0, 512, err);
    if (!inst) {
        std::printf("VST3 VALIDATION ERROR: createPluginInstance failed: %s\n", err.toRawUTF8());
        return 1;
    }

    // 1. Test real-time stereo rendering at 44.1 kHz (57.29 kHz -> 44.1 kHz Hermite resampler!)
    inst->prepareToPlay(44100.0, 512);
    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer chord;
    chord.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(115)), 0);
    chord.addEvent(juce::MidiMessage::noteOn(1, 64, uint8_t(110)), 0);
    chord.addEvent(juce::MidiMessage::noteOn(1, 67, uint8_t(105)), 0);

    float peak44 = 0.0f;
    bool bad = false;
    for (int b = 0; b < 24; ++b) {
        buf.clear();
        juce::MidiBuffer m;
        if (b == 0) m = chord;
        inst->processBlock(buf, m);
        for (int ch = 0; ch < 2; ++ch) {
            const float* ptr = buf.getReadPointer(ch);
            for (int i = 0; i < 512; ++i) {
                if (!std::isfinite(ptr[i])) bad = true;
                peak44 = std::max(peak44, std::fabs(ptr[i]));
            }
        }
    }

    // 2. Test at 48.0 kHz with Program Change to Voice 05 (Electric Piano 1)
    inst->prepareToPlay(48000.0, 512);
    juce::MidiBuffer pcAndNote;
    pcAndNote.addEvent(juce::MidiMessage::programChange(1, 5), 0);
    pcAndNote.addEvent(juce::MidiMessage::noteOn(1, 69, uint8_t(120)), 32);
    float peak48 = 0.0f;
    for (int b = 0; b < 18; ++b) {
        buf.clear();
        juce::MidiBuffer m;
        if (b == 0) m = pcAndNote;
        inst->processBlock(buf, m);
        for (int ch = 0; ch < 2; ++ch) {
            const float* ptr = buf.getReadPointer(ch);
            for (int i = 0; i < 512; ++i) {
                if (!std::isfinite(ptr[i])) bad = true;
                peak48 = std::max(peak48, std::fabs(ptr[i]));
            }
        }
    }

    // 3. Test DAW State Save & Restore (8 KB battery SRAM + APVTS XML)
    juce::MemoryBlock state;
    inst->getStateInformation(state);
    if (state.getSize() < 8192) {
        std::printf("VST3 VALIDATION ERROR: state too small (%zu bytes)\n", state.getSize());
        return 1;
    }
    inst->setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    // 4. Test creating & painting the VST3 native JUCE Editor
    std::unique_ptr<juce::AudioProcessorEditor> ed(inst->createEditor());
    if (!ed || ed->getWidth() < 800 || ed->getHeight() < 400) {
        std::printf("VST3 VALIDATION ERROR: invalid editor dimensions\n");
        return 1;
    }
    juce::Image testImg(juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
    {
        juce::Graphics g(testImg);
        ed->paintEntireComponent(g, false);
    }
    ed.reset();
    inst->releaseResources();
    inst.reset();

    std::printf("VST3 Host Validation OK: 44.1kHz peak=%.4f | 48kHz peak=%.4f | state=%zu bytes | finite=%d\n",
                peak44, peak48, state.getSize(), bad ? 0 : 1);
    return (!bad && peak44 > 0.05f && peak48 > 0.05f) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;

    if (argc >= 3 && juce::String(argv[1]) == "--validate-vst3") {
        return validateVst3Bundle(argv[2]);
    }

    OpenPSS480AudioProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    if (!proc.hasProgramRom()) {
        std::printf("ERROR: No Yamaha PSS-480 ROM auto-discovered for screenshots!\n");
        return 1;
    }

    juce::AudioBuffer<float> buf(2, 512);
    auto pumpBlocks = [&](int numBlocks, juce::MidiBuffer* midi = nullptr) {
        for (int b = 0; b < numBlocks; ++b) {
            buf.clear();
            juce::MidiBuffer m;
            if (b == 0 && midi != nullptr) m = *midi;
            proc.processBlock(buf, m);
        }
    };

    auto pressBtn = [&](int row, int col) {
        proc.setPanelButton(row, col, true);
        pumpBlocks(7);  // ~75 ms
        proc.setPanelButton(row, col, false);
        pumpBlocks(12); // ~128 ms
    };

    std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
        static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
    ed->setSize(pss480ui::PSS480Panel::kLogicalW, pss480ui::PSS480Panel::kLogicalH);

    // 1. Hero Shot: Voice 00 (Synth Brass) + Stereo Symphonic ON + live Cmaj9 chord + phosphor scope!
    pressBtn(6, 4); // Stereo Symphonic ON ($031B bit 0 + L10 bit 4!)
    proc.setKeyboardNote(48, true);
    proc.setKeyboardNote(60, true);
    proc.setKeyboardNote(64, true);
    proc.setKeyboardNote(67, true);
    proc.setKeyboardNote(71, true);
    pumpBlocks(14);
    ed->panel().refreshTelemetry();
    const bool ok1 = saveComponentPng(*ed, "docs/screenshots/pss480-hero.png");

    // 2. Digital Synthesizer Edit Shot: Voice 73 (Synth Brass 2) + WAVE/FB parameter (6.0x) + Vibrato + Sustain!
    proc.setKeyboardNote(48, false);
    proc.setKeyboardNote(60, false);
    proc.setKeyboardNote(64, false);
    proc.setKeyboardNote(67, false);
    proc.setKeyboardNote(71, false);
    pumpBlocks(20);

    proc.selectVoiceByNumber(73); // Synth Brass 2
    pumpBlocks(10);
    pressBtn(6, 0); // Vibrato ON
    pressBtn(6, 1); // Sustain ON
    pressBtn(5, 4); // WAVE / FB synth edit (displays 6.xx!)
    proc.setKeyboardNote(53, true);
    proc.setKeyboardNote(65, true);
    proc.setKeyboardNote(69, true);
    proc.setKeyboardNote(72, true);
    pumpBlocks(12);
    ed->panel().refreshTelemetry();
    const bool ok2 = saveComponentPng(*ed, "docs/screenshots/pss480-synth-edit.png");

    // 3. Rhythm & Demo Live Shot: Built-in 1988 Demo Song running with Tempo LED + RYP7 PCM drums + live FM voices!
    proc.setKeyboardNote(53, false);
    proc.setKeyboardNote(65, false);
    proc.setKeyboardNote(69, false);
    proc.setKeyboardNote(72, false);
    pumpBlocks(10);

    pressBtn(7, 0); // Switch 3-digit LED to TEMPO display (shows live 124 BPM during Demo!)
    pressBtn(4, 6); // Switch 2-digit LED to RHYTHM mode!
    pressBtn(1, 5); // DEMO SONG start!
    // Advance until multiple RYP7 drums & FM voices are firing dynamically!
    for (int step = 0; step < 260; ++step) {
        pumpBlocks(2);
        ed->panel().refreshTelemetry();
        auto t = proc.getTelemetry();
        int drumCount = 0;
        for (int b = 0; b < 11; ++b) {
            if (t.activeDrumMask & (1u << b)) ++drumCount;
        }
        if (step >= 55 && drumCount >= 2 && t.activeFmVoices >= 4 && (t.meterL + t.meterR) > 0.35f) {
            break;
        }
    }
    ed->panel().refreshTelemetry();
    const bool ok3 = saveComponentPng(*ed, "docs/screenshots/pss480-rhythm-live.png");

    ed.reset();
    return (ok1 && ok2 && ok3) ? 0 : 1;
}
