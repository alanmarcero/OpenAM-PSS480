#include <cstddef>
// Headless UI screenshot generator and real JUCE VST3 host validation tool for OpenAM-PSS480.
#include "BinaryData.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "suite/MidiOutFramer.h"
#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>

namespace {

// Standard 7-segment bitmask encoding matching PSS-480 gate array display latches ($1803..$1809)
constexpr uint8_t kSegDigit[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

bool saveComponentPng(juce::Component& comp, const juce::String& relPath) {
    juce::Image img(juce::Image::ARGB, comp.getWidth(), comp.getHeight(), true);
    {
        juce::Graphics g(img);
        comp.paintEntireComponent(g, false);
    }
    juce::File outFile = juce::File::isAbsolutePath(relPath)
                             ? juce::File(relPath)
                             : juce::File::getCurrentWorkingDirectory().getChildFile(relPath);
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

void fillSynthScope(std::array<float, 256>& scope, float freqA, float modDepth, float modRatio, float phaseShift) {
    constexpr float kTwoPi = 6.28318530718f;
    for (int i = 0; i < 256; ++i) {
        const float t = static_cast<float>(i) / 256.0f;
        const float mod = std::sin(kTwoPi * freqA * modRatio * t + phaseShift);
        const float car = std::sin(kTwoPi * freqA * t + modDepth * mod);
        const float sub = 0.25f * std::sin(kTwoPi * (freqA * 0.5f) * t);
        scope[i] = std::clamp((car * 0.62f + sub) * 0.92f, -1.0f, 1.0f);
    }
}

void setMidiNoteFmVoice(pss480::YM3420Fm::VoiceTelemetry& v, int midiNote, uint8_t modWave, uint8_t carWave,
                        uint8_t modMul, uint8_t carMul, uint8_t modTl, uint8_t carTl, uint8_t fb,
                        float modEnv, float carEnv) {
    const double freq = 440.0 * std::pow(2.0, (midiNote - 69) / 12.0);
    const double inc = freq * static_cast<double>(1u << 23) / pss480::YM3420Fm::kSampleRateHz;
    uint8_t blk = 0;
    double fn = inc;
    while (fn > 8191.0 && blk < 7) {
        fn *= 0.5;
        ++blk;
    }
    v.keyOn = true;
    v.fnum = static_cast<uint16_t>(std::clamp(std::lround(fn), 1l, 8191l));
    v.block = blk;
    v.feedback = fb;
    v.modWave = modWave;
    v.carWave = carWave;
    v.modMul = modMul;
    v.carMul = carMul;
    v.modTl = modTl;
    v.carTl = carTl;
    v.modEnvLevel = modEnv;
    v.carEnvLevel = carEnv;
    v.outputLevel = carEnv * 0.8f;
}

int renderDemoUiSnapshots() {
    OpenPSS480AudioProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
        static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
    ed->setSize(OpenPSS480AudioProcessorEditor::kWidth, OpenPSS480AudioProcessorEditor::kHeight);

    // 1. Hero & Preview Shot: Voice 00 Synth Brass + Tempo 120 + Stereo Symphonic + Cmaj9 chord
    OpenPSS480AudioProcessor::Telemetry hero{};
    hero.pgmLoaded = true;
    hero.waveLoaded = true;
    hero.voiceNumber = 0;
    hero.rhythmNumber = 0;
    hero.tempoBpm = 120;
    hero.stereoSymphonic = true;
    hero.activeFmVoices = 5;
    hero.meterL = 0.62f;
    hero.meterR = 0.58f;
    hero.pitchWheel = 0.0f;
    hero.modWheel = 0.28f;
    hero.latches[1] = static_cast<uint8_t>(kSegDigit[0] | 0x80); // Voice LED + '0'
    hero.latches[0] = kSegDigit[0];                              // '0'
    hero.latches[6] = kSegDigit[1];                              // '1'
    hero.latches[5] = kSegDigit[2];                              // '2'
    hero.latches[4] = kSegDigit[0];                              // '0'
    hero.latches[8] = 0x20;                                      // ABC OFF
    hero.latches[10] = 0x10;                                     // Stereo Symphonic LED
    hero.latches[11] = 0x04;                                     // SYNCHRO BREAK on
    const int heroNotes[5] = { 48, 60, 64, 67, 71 };
    for (int i = 0; i < 5; ++i) {
        hero.activeKeys[heroNotes[i] - 36] = true;
        setMidiNoteFmVoice(hero.fmVoices[i], heroNotes[i], 0, 0, 1, 1, 27, 24, 7, 0.72f, 0.88f);
    }
    fillSynthScope(hero.scope, 3.0f, 1.35f, 2.0f, 0.4f);

    ed->panel().setPreviewTelemetry(hero, true);
    ed->refreshUiNow();
    const bool okHero = saveComponentPng(*ed, "docs/screenshots/pss480-hero.png");
    const bool okPrev = saveComponentPng(*ed, "docs/screenshots/preview.png");

    // 2. Digital Synthesizer Edit Shot: Voice 73 Classic Guitar + 6.07 F.B. LEVEL + Vibrato + Sustain + Symphonic
    OpenPSS480AudioProcessor::Telemetry edit{};
    edit.pgmLoaded = true;
    edit.waveLoaded = true;
    edit.voiceNumber = 73;
    edit.rhythmNumber = 0;
    edit.tempoBpm = 120;
    edit.synthParam = 6;
    edit.stereoSymphonic = true;
    edit.activeFmVoices = 4;
    edit.meterL = 0.56f;
    edit.meterR = 0.60f;
    edit.pitchWheel = 0.34f;
    edit.modWheel = 0.64f;
    edit.latches[1] = static_cast<uint8_t>(kSegDigit[7] | 0x80); // Voice LED + '7'
    edit.latches[0] = kSegDigit[3];                              // '3'
    edit.latches[6] = static_cast<uint8_t>(kSegDigit[6] | 0x80); // '6.' (DP lit = synth edit!)
    edit.latches[5] = kSegDigit[0];                              // '0'
    edit.latches[4] = kSegDigit[7];                              // '7'
    edit.latches[8] = 0x20;
    edit.latches[10] = 0x13;                                     // Vibrato + Sustain + Symphonic
    edit.latches[11] = 0x04;
    const int editNotes[4] = { 53, 65, 69, 72 };
    for (int i = 0; i < 4; ++i) {
        edit.activeKeys[editNotes[i] - 36] = true;
        setMidiNoteFmVoice(edit.fmVoices[i + 5], editNotes[i], 2, 1, 3, 1, 34, 15, 7, 0.64f, 0.92f);
    }
    fillSynthScope(edit.scope, 2.5f, 2.1f, 3.0f, 1.1f);

    ed->panel().setPreviewTelemetry(edit, true);
    ed->refreshUiNow();
    const bool okEdit = saveComponentPng(*ed, "docs/screenshots/pss480-synth-edit.png");

    // 3. Rhythm & Demo Live Shot: 124 BPM + Demo Song + RYP7 PCM drums + live FM keyboard tracking
    OpenPSS480AudioProcessor::Telemetry live{};
    live.pgmLoaded = true;
    live.waveLoaded = true;
    live.voiceNumber = 73;
    live.rhythmNumber = 99;
    live.tempoBpm = 124;
    live.rhythmPlaying = true;
    live.stereoSymphonic = true;
    live.activeFmVoices = 4;
    live.activeDrumMask = (1u << 0) | (1u << 2) | (1u << 9);     // KICK + CHH + TOM L
    live.meterL = 0.74f;
    live.meterR = 0.78f;
    live.pitchWheel = 0.0f;
    live.modWheel = 0.18f;
    live.latches[1] = kSegDigit[9];
    live.latches[0] = static_cast<uint8_t>(kSegDigit[9] | 0x80); // Rhythm LED + '9'
    live.latches[6] = kSegDigit[1];                              // '1'
    live.latches[5] = kSegDigit[2];                              // '2'
    live.latches[4] = kSegDigit[4];                              // '4'
    live.latches[8] = 0x40;                                      // Single Finger ABC
    live.latches[10] = 0x10;                                     // Symphonic
    live.latches[11] = 0x04;                                     // SYNCHRO BREAK on
    const int fmNotes[4] = { 43, 55, 59, 64 };
    for (int i = 0; i < 4; ++i) {
        setMidiNoteFmVoice(live.fmVoices[i + 8], fmNotes[i], 0, 0, 1, 1, 22, 20, 4, 0.80f, 0.86f);
    }
    fillSynthScope(live.scope, 4.0f, 0.95f, 1.5f, 0.2f);

    ed->panel().setPreviewTelemetry(live, true);
    ed->refreshUiNow();
    const bool okLive = saveComponentPng(*ed, "docs/screenshots/pss480-rhythm-live.png");

    ed.reset();
    return (okHero && okPrev && okEdit && okLive) ? 0 : 1;
}

int runUiAndWheelSelfTests() {
    OpenPSS480AudioProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    // 1. Verify UI pitch & mod wheel clamping and exact Gate Array $1810 ADC range (0x00 .. 0x40 .. 0x7F)
    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer emptyMidi;

    proc.setPitchWheel(-2.5f);
    proc.setModWheel(2.0f);
    proc.processBlock(buf, emptyMidi);
    auto t = proc.getTelemetry();
    if (std::fabs(t.pitchWheel - (-1.0f)) > 1e-4f || std::fabs(t.modWheel - 1.0f) > 1e-4f || t.pitchWheelAdc != 0x00) {
        std::printf("UI TEST FAIL: wheel lower clamp/ADC failed (pb=%.3f mod=%.3f adc=0x%02X)\n",
                    t.pitchWheel, t.modWheel, t.pitchWheelAdc);
        return 1;
    }

    proc.setPitchWheel(2.5f);
    emptyMidi.clear();
    proc.processBlock(buf, emptyMidi);
    t = proc.getTelemetry();
    if (std::fabs(t.pitchWheel - 1.0f) > 1e-4f || t.pitchWheelAdc != 0x7F) {
        std::printf("UI TEST FAIL: wheel upper clamp/ADC failed (pb=%.3f adc=0x%02X)\n",
                    t.pitchWheel, t.pitchWheelAdc);
        return 1;
    }

    proc.setPitchWheel(0.0f);
    proc.setModWheel(-0.5f);
    emptyMidi.clear();
    proc.processBlock(buf, emptyMidi);
    t = proc.getTelemetry();
    if (std::fabs(t.pitchWheel) > 1e-4f || std::fabs(t.modWheel) > 1e-4f || t.pitchWheelAdc != 0x40) {
        std::printf("UI TEST FAIL: wheel zero/lower clamp failed (pb=%.3f mod=%.3f adc=0x%02X)\n",
                    t.pitchWheel, t.modWheel, t.pitchWheelAdc);
        return 1;
    }

    // 2. Verify incoming DAW MIDI Pitch Bend (0..16383), CC1, and Note-On vel 0 Note-Off
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::pitchWheel(1, 0), 0); // -1.0 -> ADC 0x00
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
    proc.processBlock(buf, midi);
    t = proc.getTelemetry();
    if (std::fabs(t.pitchWheel - (-1.0f)) > 1e-4f || t.pitchWheelAdc != 0x00 || !t.activeKeys[60 - 36]) {
        std::printf("UI TEST FAIL: DAW MIDI PB=0 / NoteOn failed (pb=%.3f adc=0x%02X key60=%d)\n",
                    t.pitchWheel, t.pitchWheelAdc, t.activeKeys[60 - 36] ? 1 : 0);
        return 1;
    }

    midi.clear();
    const uint8_t noteOnVel0[3] = { 0x90, 60, 0x00 }; // Standard running-status Note Off
    midi.addEvent(juce::MidiMessage(noteOnVel0, 3), 0);
    midi.addEvent(juce::MidiMessage::pitchWheel(1, 12288), 0); // +0.5
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0); // 1.0
    proc.processBlock(buf, midi);
    t = proc.getTelemetry();
    if (t.activeKeys[60 - 36] || std::fabs(t.pitchWheel - 0.5f) > 0.02f || std::fabs(t.modWheel - 1.0f) > 0.02f) {
        std::printf("UI TEST FAIL: DAW vel-0 NoteOff or PB/CC1 sync failed (key60=%d pb=%.3f mod=%.3f)\n",
                    t.activeKeys[60 - 36] ? 1 : 0, t.pitchWheel, t.modWheel);
        return 1;
    }

    // 3. Verify hardware reset zeros wheel state and flushes delayed queued commands (e.g. audition chord)
    proc.sendTestChord();
    proc.resetHardware(false);
    for (int i = 0; i < 6; ++i) {
        emptyMidi.clear();
        proc.processBlock(buf, emptyMidi);
    }
    t = proc.getTelemetry();
    if (std::fabs(t.pitchWheel) > 1e-4f || std::fabs(t.modWheel) > 1e-4f || t.pitchWheelAdc != 0x40 ||
        t.activeKeys[48 - 36] || t.activeKeys[60 - 36]) {
        std::printf("UI TEST FAIL: reset did not clear wheel/queued chord state (pb=%.3f mod=%.3f adc=0x%02X)\n",
                    t.pitchWheel, t.modWheel, t.pitchWheelAdc);
        return 1;
    }

    // 4. Verify editor creation & non-blank paint across min, logical, and HiDPI sizes (including ROM-less empty state)
    std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
        static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
    if (!ed) {
        std::printf("UI TEST FAIL: createEditor returned null\n");
        return 1;
    }

    const std::pair<int, int> sizes[3] = { { 990, 540 }, { 1320, 720 }, { 1980, 1080 } };
    for (const auto& sz : sizes) {
        ed->setSize(sz.first, sz.second);
        juce::Image img(juce::Image::ARGB, sz.first, sz.second, true);
        {
            juce::Graphics g(img);
            ed->paintEntireComponent(g, false);
        }
        // Sample center & keybed pixels to ensure rendering is active and non-empty
        const auto cTop = img.getPixelAt(sz.first / 2, sz.second / 4);
        const auto cKey = img.getPixelAt(sz.first / 2, (sz.second * 85) / 100);
        if (cTop.getAlpha() != 255 || cKey.getAlpha() != 255 || cTop == cKey) {
            std::printf("UI TEST FAIL: blank or uniform render at %dx%d\n", sz.first, sz.second);
            return 1;
        }
    }

    // 4b. Verify HoverInfoBar defaults to v<version> and renders it when non-empty
    {
        suite::HoverInfoBar versionBar;
        const juce::String expectedVersion = juce::String("v") + JucePlugin_VersionString;
        if (versionBar.versionText() != expectedVersion) {
            std::printf("UI TEST FAIL: HoverInfoBar versionText '%s' != '%s'\n",
                        versionBar.versionText().toRawUTF8(), expectedVersion.toRawUTF8());
            return 1;
        }
        versionBar.setSize(660, suite::HoverInfoBar::kBarHeight);
        juce::Image imgWithVer(juce::Image::ARGB, versionBar.getWidth(), versionBar.getHeight(), true);
        {
            juce::Graphics g(imgWithVer);
            versionBar.paintEntireComponent(g, false);
        }
        versionBar.setVersionText({});
        juce::Image imgNoVer(juce::Image::ARGB, versionBar.getWidth(), versionBar.getHeight(), true);
        {
            juce::Graphics g(imgNoVer);
            versionBar.paintEntireComponent(g, false);
        }
        juce::MemoryBlock pngWithVer, pngNoVer;
        juce::MemoryOutputStream mosWithVer(pngWithVer, false);
        juce::MemoryOutputStream mosNoVer(pngNoVer, false);
        juce::PNGImageFormat pngFmt;
        pngFmt.writeImageToStream(imgWithVer, mosWithVer);
        pngFmt.writeImageToStream(imgNoVer, mosNoVer);
        if (versionBar.versionText().isNotEmpty() || pngWithVer == pngNoVer) {
            std::printf("UI TEST FAIL: HoverInfoBar version text did not affect rendered output\n");
            return 1;
        }
    }

    // 5. Verify mouse interaction invariants, async PopupMenu dismissal, and editor teardown safety
    {
        auto makeMouseEvent = [](pss480ui::PSS480Panel& target, juce::Point<float> pos) {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos,
                                    juce::ModifierKeys::leftButtonModifier,
                                    juce::MouseInputSource::defaultPressure,
                                    juce::MouseInputSource::defaultOrientation,
                                    juce::MouseInputSource::defaultRotation,
                                    juce::MouseInputSource::defaultTiltX,
                                    juce::MouseInputSource::defaultTiltY,
                                    &target, &target, now, pos, now, 1, false);
        };
        auto stepAudio = [&]() {
            emptyMidi.clear();
            proc.processBlock(buf, emptyMidi);
            return proc.getTelemetry();
        };

        auto& panel = ed->panel();

        // 5a. Overlapping mouseDown on a second key must release the first held key (no stuck note)
        panel.mouseDown(makeMouseEvent(panel, { 455.0f, 670.0f })); // C3 (MIDI 48)
        t = stepAudio();
        if (!t.activeKeys[48 - 36]) {
            std::printf("UI TEST FAIL: mouseDown on C3 key did not activate MIDI note 48\n");
            return 1;
        }
        panel.mouseDown(makeMouseEvent(panel, { 725.0f, 670.0f })); // C4 (MIDI 60) without prior mouseUp
        t = stepAudio();
        if (t.activeKeys[48 - 36] || !t.activeKeys[60 - 36]) {
            std::printf("UI TEST FAIL: overlapping key mouseDown left C3 stuck or failed C4 (C3=%d C4=%d)\n",
                        t.activeKeys[48 - 36] ? 1 : 0, t.activeKeys[60 - 36] ? 1 : 0);
            return 1;
        }
        panel.mouseUp(makeMouseEvent(panel, { 725.0f, 670.0f }));
        t = stepAudio();
        if (t.activeKeys[48 - 36] || t.activeKeys[60 - 36]) {
            std::printf("UI TEST FAIL: mouseUp did not clear held keybed note\n");
            return 1;
        }

        // 5b. Dragging from empty chassis onto keybed must NOT trigger phantom notes
        panel.mouseDown(makeMouseEvent(panel, { 100.0f, 100.0f }));
        panel.mouseDrag(makeMouseEvent(panel, { 455.0f, 670.0f }));
        t = stepAudio();
        if (t.activeKeys[48 - 36]) {
            std::printf("UI TEST FAIL: dragging from non-keybed area triggered phantom C3 note\n");
            return 1;
        }
        panel.mouseUp(makeMouseEvent(panel, { 455.0f, 670.0f }));

        // 5c. The panel has no pitch wheel: a drag where it was leaves pitch bend centred.
        panel.mouseDown(makeMouseEvent(panel, { 47.0f, 614.0f }));
        panel.mouseDrag(makeMouseEvent(panel, { 47.0f, 550.0f }));
        panel.mouseUp(makeMouseEvent(panel, { 47.0f, 550.0f }));
        t = stepAudio();
        if (std::fabs(t.pitchWheel) > 1e-4f || t.pitchWheelAdc != 0x40) {
            std::printf("UI TEST FAIL: a drag at the old pitch wheel position bent the pitch (pb=%.3f adc=0x%02X)\n",
                        t.pitchWheel, t.pitchWheelAdc);
            return 1;
        }

        // 5d. Clicking lower readout in Synth Edit mode must NOT open Rhythm PopupMenu
        OpenPSS480AudioProcessor::Telemetry editPreview{};
        editPreview.pgmLoaded = true;
        editPreview.latches[6] = static_cast<uint8_t>(kSegDigit[6] | 0x80);
        panel.setPreviewTelemetry(editPreview, true);
        panel.mouseDown(makeMouseEvent(panel, { 320.0f, 104.0f }));
        if (juce::PopupMenu::dismissAllActiveMenus()) {
            std::printf("UI TEST FAIL: clicking Synth Edit banner unexpectedly opened a PopupMenu\n");
            return 1;
        }
        panel.setPreviewTelemetry({}, false);

        // 5e. Host destroys editor while keybed note is held -> note must be released
        panel.mouseDown(makeMouseEvent(panel, { 455.0f, 670.0f }));
        t = stepAudio();
        if (!t.activeKeys[48 - 36]) {
            std::printf("UI TEST FAIL: C3 hold before teardown failed\n");
            return 1;
        }
        ed.reset();
        t = stepAudio();
        if (t.activeKeys[48 - 36]) {
            std::printf("UI TEST FAIL: destroying editor left mouse-held C3 key stuck on\n");
            return 1;
        }

        // 5g. Host destroys editor while async VOICES PopupMenu is open -> destructor itself must dismiss menu
        const int modalsBefore = juce::ModalComponentManager::getInstance()->getNumModalComponents();
        ed.reset(static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        ed->focusLost(juce::Component::focusChangedByMouseClick);
        ed->panel().mouseDown(makeMouseEvent(ed->panel(), { 580.0f, 18.0f })); // VOICES async PopupMenu
        ed.reset();
        // Pump across multiple slices so macOS CFRunLoop / ModalComponentManager completes ~MenuWindow cleanup.
        for (int i = 0; i < 15; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        for (int waitMs = 750; waitMs < 2500; waitMs += 50) {
            if (juce::ModalComponentManager::getInstance()->getNumModalComponents() <= modalsBefore)
                break;
            juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        }
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > modalsBefore
            || juce::PopupMenu::dismissAllActiveMenus()) {
            std::printf("UI TEST FAIL: destroying editor left an orphaned async PopupMenu alive\n");
            return 1;
        }

        // 5h. A right-click or Alt-click on a panel slider opens the menu and keeps the value.
        ed.reset(static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        int sliders = 0;
        for (auto* child : ed->panel().getChildren()) {
            auto* slider = dynamic_cast<juce::Slider*>(child);
            if (slider == nullptr)
                continue;
            ++sliders;
            for (const int mods : { int(juce::ModifierKeys::rightButtonModifier),
                                    juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier }) {
                slider->setValue(slider->proportionOfLengthToValue(0.3), juce::sendNotificationSync);
                const double before = slider->getValue();
                const juce::Point<float> pos(slider->getWidth() * 0.9f, slider->getHeight() * 0.5f);
                const auto now = juce::Time::getCurrentTime();
                const juce::MouseEvent e(juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys(mods),
                                         juce::MouseInputSource::defaultPressure,
                                         juce::MouseInputSource::defaultOrientation,
                                         juce::MouseInputSource::defaultRotation,
                                         juce::MouseInputSource::defaultTiltX,
                                         juce::MouseInputSource::defaultTiltY,
                                         slider, slider, now, pos, now, 1, false);
                slider->mouseDown(e);
                slider->mouseUp(e);
                if (std::abs(slider->getValue() - before) > 1e-6) {
                    std::printf("UI TEST FAIL: menu click changed \"%s\" from %.3f to %.3f\n",
                                slider->getTitle().toRawUTF8(), before, slider->getValue());
                    return 1;
                }
            }
        }
        ed.reset();
        if (sliders < 3) {
            std::printf("UI TEST FAIL: found %d panel sliders, expected 3\n", sliders);
            return 1;
        }
    }

    // 6. Phase 0-3 Suite Regression Checks (v2/v1 state, multi-bus, MidiOutFramer, SysEx/MIDI export, QWERTY, overlays)
    {
        // 6a. Multi-output bus layout (Main + FM Out + Drum Out)
        if (proc.getBusCount(false) != 3) {
            std::printf("UI TEST FAIL: expected 3 output buses (Main + FM + Drums), got %d\n", proc.getBusCount(false));
            return 1;
        }

        // 6b. v2 XML state persistence (APVTS + liveEditB64 + ExtendedSettings)
        if (auto* p = proc.apvts.getParameter("fmMix"))
            p->setValueNotifyingHost(p->convertTo0to1(1.25f));
        auto ext = proc.getExtendedSettings();
        ext.rt.ignoreProgramChange = true;
        ext.rt.turboMidi = true;
        proc.applyExtendedSettings(ext);

        juce::MemoryBlock stateV2;
        proc.getStateInformation(stateV2);
        auto xmlV2 = juce::AudioProcessor::getXmlFromBinary(stateV2.getData(), int(stateV2.getSize()));
        if (!xmlV2 || !xmlV2->hasTagName("OpenPSS480State") || !xmlV2->hasAttribute("liveEditB64")) {
            std::printf("UI TEST FAIL: v2 state missing <OpenPSS480State> or liveEditB64\n");
            return 1;
        }
        OpenPSS480AudioProcessor proc2;
        proc2.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc2.prepareToPlay(48000.0, 512);
        proc2.setStateInformation(stateV2.getData(), int(stateV2.getSize()));
        if (std::fabs(proc2.apvts.getRawParameterValue("fmMix")->load() - 1.25f) > 0.02f ||
            !proc2.getExtendedSettings().rt.ignoreProgramChange || !proc2.getExtendedSettings().rt.turboMidi) {
            std::printf("UI TEST FAIL: v2 state did not restore APVTS or ExtendedSettings\n");
            return 1;
        }

        // 6c. v1 binary ("P480") backward-compatibility restore
        juce::MemoryBlock v1Blob;
        {
            juce::MemoryOutputStream mos(v1Blob, false);
            mos.writeInt(static_cast<int>(0x50343830u));
            mos.writeInt(1);
            auto xml = proc.apvts.copyState().createXml();
            mos.writeString(xml ? xml->toString() : juce::String());
            mos.writeString("");
            mos.writeString("");
            std::array<uint8_t, 8192> zeroSram{};
            mos.writeInt(8192);
            mos.write(zeroSram.data(), zeroSram.size());
        }
        proc2.setStateInformation(v1Blob.getData(), static_cast<int>(v1Blob.getSize()));
        if (std::fabs(proc2.apvts.getRawParameterValue("fmMix")->load() - 1.25f) > 0.02f) {
            std::printf("UI TEST FAIL: v1 legacy P480 binary state restore failed\n");
            return 1;
        }

        // 6c2. Regression: mono 1-channel 2048-sample buffer under stereo bus layout never reads OOB
        {
            juce::AudioBuffer<float> monoBuf(1, 2048);
            monoBuf.clear();
            juce::MidiBuffer mm;
            mm.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
            proc2.processBlock(monoBuf, mm);
            for (int i = 0; i < monoBuf.getNumSamples(); ++i) {
                if (!std::isfinite(monoBuf.getSample(0, i))) {
                    std::printf("UI TEST FAIL: mono 1-ch buffer produced non-finite sample\n");
                    return 1;
                }
            }
        }

        // 6c3. Regression: lockMasterSection preserves master volume & limiter across setStateInformation()
        {
            juce::MemoryBlock stateV2;
            proc.getStateInformation(stateV2);
            auto lockExt = proc2.getExtendedSettings();
            lockExt.rt.lockMasterSection = true;
            lockExt.rt.masterVolumeDb = -5.0f;
            lockExt.rt.limiterMode = 2;
            proc2.applyExtendedSettings(lockExt);
            if (auto* mg = proc2.apvts.getParameter("masterGain"))
                mg->setValueNotifyingHost(0.37f);
            proc2.setStateInformation(stateV2.getData(), static_cast<int>(stateV2.getSize()));
            const auto afterExt = proc2.getExtendedSettings();
            const float lockedGain = proc2.apvts.getParameter("masterGain") != nullptr
                                         ? proc2.apvts.getParameter("masterGain")->getValue()
                                         : 0.0f;
            if (!afterExt.rt.lockMasterSection
                || std::fabs(afterExt.rt.masterVolumeDb - (-5.0f)) > 0.01f
                || afterExt.rt.limiterMode != 2
                || std::fabs(lockedGain - 0.37f) > 0.01f) {
                std::printf("UI TEST FAIL: lockMasterSection failed to preserve master volume/limiter\n");
                return 1;
            }

            // Regression: pastePatchFromClipboard preserves locked masterGain & locked parameters
            if (auto* mg = proc2.apvts.getParameter("masterGain")) mg->setValueNotifyingHost(0.90f);
            proc2.copyPatchToClipboard();
            if (auto* mg = proc2.apvts.getParameter("masterGain")) mg->setValueNotifyingHost(0.24f);
            if (auto* fm = proc2.apvts.getParameter("fmMix")) fm->setValueNotifyingHost(0.71f);
            proc2.midiCc().setLocked("fmMix", true);
            proc2.pastePatchFromClipboard();
            const float pasteGain = proc2.apvts.getParameter("masterGain") != nullptr
                                        ? proc2.apvts.getParameter("masterGain")->getValue()
                                        : 0.0f;
            const float pasteFm = proc2.apvts.getParameter("fmMix") != nullptr
                                      ? proc2.apvts.getParameter("fmMix")->getValue()
                                      : 0.0f;
            proc2.midiCc().setLocked("fmMix", false);
            if (std::fabs(pasteGain - 0.24f) > 0.01f || std::fabs(pasteFm - 0.71f) > 0.01f) {
                std::printf("UI TEST FAIL: pastePatchFromClipboard clobbered locked masterGain or locked fmMix\n");
                return 1;
            }
        }

        // 6d. MidiOutFramer SysEx + interleaved realtime + channel message framing
        suite::MidiOutFramer<> framer;
        juce::MidiBuffer outM;
        const uint8_t bytes[] = { 0xF0, 0x43, 0x76, 0xF8, 0x00, 0x01, 0xF7, 0x90, 0x3C, 0x7F };
        for (uint8_t b : bytes) framer.pushByteToMidiBuffer(b, 0, outM);
        int sx = 0, clk = 0, nn = 0;
        for (const auto m : outM) {
            if (m.getMessage().isSysEx()) ++sx;
            else if (m.getMessage().isMidiClock()) ++clk;
            else if (m.getMessage().isNoteOn()) ++nn;
        }
        if (sx != 1 || clk != 1 || nn != 1) {
            std::printf("UI TEST FAIL: MidiOutFramer failed (sx=%d clk=%d nn=%d)\n", sx, clk, nn);
            return 1;
        }

        // 6e. Voice .syx export + Drag-to-DAW MIDI clip (.mid) export + PatchBankManager
        juce::File tmpSyx = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss480_verify.syx");
        {
            // User voice 1 and the edit buffer get bundled voice 0, which has bytes with bit 7 set.
            const auto* bank = reinterpret_cast<const uint8_t*>(BinaryData::Alan_M_PSS480_Bank_A_syx);
            const juce::File tmpSram = tmpSyx.withFileExtension("sram");
            OpenPSS480AudioProcessor px;
            juce::MemoryBlock sram, exported;
            px.exportNvramBackup(tmpSram);
            tmpSram.loadFileAsData(sram);
            auto* ram = static_cast<uint8_t*>(sram.getData());
            ram[0x054C] = 0xFA;
            for (size_t i = 0; i < 32; ++i)
                ram[0x0580 + i] = ram[0x0620 + i] = static_cast<uint8_t>((bank[6 + 2 * i] << 4) | bank[7 + 2 * i]);
            tmpSram.replaceWithData(sram.getData(), sram.getSize());
            const bool ok = px.importNvramBackup(tmpSram) && px.exportVoiceSysex(tmpSyx) && tmpSyx.loadFileAsData(exported);
            std::printf("  voice export (%s): %d bytes\n", px.romStatusText().toRawUTF8(), static_cast<int>(exported.getSize()));
            tmpSram.deleteFile();
            tmpSyx.deleteFile();
            if (!ok || exported != juce::MemoryBlock(bank, 72)) {
                std::printf("UI TEST FAIL: voice .syx export does not match bundled voice packet 0\n");
                return 1;
            }
        }
        juce::File midClip = proc.renderSeqMidiClip();
        if (!midClip.existsAsFile() || midClip.getSize() < 32) {
            std::printf("UI TEST FAIL: Drag-to-DAW MIDI clip export failed\n");
            return 1;
        }
        midClip.deleteFile();

        // 6f. QWERTY capture defaults OFF & overlays open/close cleanly
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed2(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        if (!ed2 || ed2->getWantsKeyboardFocus()) {
            std::printf("UI TEST FAIL: QWERTY capture must default OFF in plugin editor\n");
            return 1;
        }
        ed2->setBrowserOverlayVisible(true);
        ed2->setBrowserOverlayVisible(false);
        ed2->setSettingsOverlayVisible(true);
        {
            // Extended Settings shows no control for a setting that the plugin never reads.
            juce::StringArray texts;
            std::function<void(juce::Component&)> collect = [&](juce::Component& c) {
                if (auto* label = dynamic_cast<juce::Label*>(&c)) texts.add(label->getText());
                if (auto* button = dynamic_cast<juce::Button*>(&c)) texts.add(button->getButtonText());
                if (auto* editor = dynamic_cast<juce::TextEditor*>(&c)) texts.add(editor->getText());
                if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c)) {
                    texts.addArray(tabs->getTabNames());
                    for (int i = 0; i < tabs->getNumTabs(); ++i) collect(*tabs->getTabContentComponent(i));
                }
                for (auto* child : c.getChildren()) collect(*child);
            };
            for (auto* child : ed2->getChildren())
                if (auto* dialog = dynamic_cast<suite::ExtendedSettingsDialog*>(child)) collect(*dialog);
            const juce::StringArray unread{ "Realtime Quality:", "Offline Render Quality:", "HW Safety Buffer:",
                "CPU Multicore Processing", "OpenGL UI Acceleration (restart editor)", "Aftertouch Curve:",
                "Pitch Bend Override:", "Enable MPE (Per-Note Bend / Slide CC74 / Pressure)", "Assignable Macros (1-8):",
                "Master A4 (Hz):", "Fine Tune (cents):", "Polyphony Limit (0=Def):", "Vintage Drift:", "Stereo Voice Spread:",
                "Voice Steal Priority:", "Mono Note Priority:", "Authentic Hardware DAC Character", "Show On-Screen Keyboard",
                "Post-FX" };
            const auto shown = std::find_if(unread.begin(), unread.end(), [&](const juce::String& t) { return texts.contains(t); });
            if (shown != unread.end()) {
                std::printf("UI TEST FAIL: Extended Settings shows the unread setting \"%s\"\n", shown->toRawUTF8());
                return 1;
            }
            if (!texts.contains("Velocity Curve:")) {
                std::printf("UI TEST FAIL: Extended Settings walk found no MIDI tab controls\n");
                return 1;
            }
            if (texts.contains("Save CC Profile") || texts.contains("Load CC Profile")) {
                std::printf("UI TEST FAIL: Extended Settings shows CC profile buttons that have no callback\n");
                return 1;
            }
            // The editor accepts every file type that the Guide tells the user to drop.
            int dropTypes = 0;
            for (const auto& text : texts) {
                const auto dropLine = text.fromFirstOccurrenceOf("- Drag & Drop", false, false).upToFirstOccurrenceOf("\n", false, false);
                for (const auto& token : juce::StringArray::fromTokens(dropLine, " ,()", "")) {
                    if (!token.startsWithChar('.'))
                        continue;
                    ++dropTypes;
                    if (!ed2->isInterestedInFileDrag({ "file" + token })) {
                        std::printf("UI TEST FAIL: the Guide lists %s for drag and drop, but the editor rejects it\n", token.toRawUTF8());
                        return 1;
                    }
                }
            }
            if (dropTypes == 0) {
                std::printf("UI TEST FAIL: the Guide lists no drag-and-drop file types\n");
                return 1;
            }
        }
        ed2->setSettingsOverlayVisible(false);
        ed2->setFmEditorOverlayVisible(true);
        ed2->setFmEditorOverlayVisible(false);
        // 6g. Regression (PSS480-002): 64-sample PDC latency alignment across Main, FM, and Drum buses in Lookahead mode
        {
            const auto tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory);
            const auto tmpPgm = tmpDir.getChildFile("pss480_pdc_test_pgm.bin");
            const auto tmpWave = tmpDir.getChildFile("pss480_pdc_test_wave.bin");
            struct TempCleanup {
                juce::File a, b;
                ~TempCleanup() { a.deleteFile(); b.deleteFile(); }
            } cleanup{ tmpPgm, tmpWave };

            std::vector<uint8_t> pgm(pss480::PSS480Board::kPgmRomSize, 0xEA);
            size_t pc = 0;
            auto emitSta = [&](uint16_t addr, uint8_t val) {
                pgm[pc++] = 0xA9; pgm[pc++] = val;
                pgm[pc++] = 0x8D; pgm[pc++] = static_cast<uint8_t>(addr & 0xFF); pgm[pc++] = static_cast<uint8_t>(addr >> 8);
            };
            // Init FM voice 0 (instant AR=63 wave 0 carrier) & RYP7 wave 0 latch
            emitSta(0x0220, 0x40);
            emitSta(0x0240, 0x01); emitSta(0x0260, 0x7F); emitSta(0x0280, 0x3F);
            emitSta(0x0248, 0x01); emitSta(0x0268, 0x00); emitSta(0x0288, 0x3F);
            emitSta(0x02A8, 0x00); emitSta(0x02C8, 0x00); emitSta(0x02E8, 0x0F);
            emitSta(0x0228, (4027 >> 6) & 0x1F); emitSta(0x0230, 4027 & 0x3F);
            emitSta(0x0238, (((4027 >> 11) & 3) << 5) | (4 << 2));
            emitSta(0x1001, 0x60); emitSta(0x1002, 0x00);
            // Poll UART RX ($0321 bit 7): on 0x90 trigger both FM voice 0 and RYP7 ch 0; on 0x80 release FM
            const uint16_t loopAddr = static_cast<uint16_t>(0x8000 + pc);
            pgm[pc++] = 0xAD; pgm[pc++] = 0x21; pgm[pc++] = 0x03; // LDA $0321
            pgm[pc++] = 0x10; pgm[pc++] = 0xFB;                   // BPL loopAddr
            pgm[pc++] = 0xAD; pgm[pc++] = 0x20; pgm[pc++] = 0x03; // LDA $0320
            pgm[pc++] = 0xC9; pgm[pc++] = 0x90;                   // CMP #$90
            pgm[pc++] = 0xD0;
            const size_t skipNoteOn = pc++;
            emitSta(0x0208, 0x18);                                // 5 bytes
            emitSta(0x1000, 0x00);                                // 5 bytes
            // Return the played C and a local G, including running-status releases.
            for (int byte : {0x90, 60, 90, 67, 90, 60, 0, 67, 0})
                emitSta(0x0328, static_cast<uint8_t>(byte));
            pgm[skipNoteOn] = static_cast<uint8_t>(pc - skipNoteOn - 1);
            pgm[pc++] = 0xC9; pgm[pc++] = 0x80;                   // CMP #$80
            pgm[pc++] = 0xD0; pgm[pc++] = 0x05;                   // BNE +5 (to JMP loopAddr)
            emitSta(0x0208, 0x00);                                // 5 bytes
            pgm[pc++] = 0x4C; pgm[pc++] = static_cast<uint8_t>(loopAddr & 0xFF); pgm[pc++] = static_cast<uint8_t>(loopAddr >> 8);
            pgm[0x7FFC] = 0x00; pgm[0x7FFD] = 0x80;

            std::vector<uint8_t> wave(pss480::PSS480Board::kWaveRomSize, 0x00);
            wave[0] = 0x21; wave[1] = 0x00;
            wave[2] = 0x00; wave[3] = 0x02;
            for (int k = 0; k < 4; ++k) wave[0x0101 + k] = 127; // sharp impulse at sample 0

            tmpPgm.replaceWithData(pgm.data(), pgm.size());
            tmpWave.replaceWithData(wave.data(), wave.size());

            auto measurePeaks = [&](int limiterMode, float masterDb, std::array<int, 3>& outIdx, std::array<float, 3>& outPk) {
                OpenPSS480AudioProcessor p;
                p.enableAllBuses();
                juce::String msg;
                if (!p.loadRomFile(tmpPgm, msg) || !p.loadRomFile(tmpWave, msg)) {
                    std::printf("UI TEST FAIL: PSS480-002 synthetic ROM load failed: %s\n", msg.toRawUTF8());
                    return false;
                }
                auto e = p.getExtendedSettings();
                e.rt.turboMidi = true;
                e.rt.limiterMode = limiterMode;
                e.rt.zeroLatencyMode = false;
                e.rt.masterVolumeDb = masterDb;
                p.applyExtendedSettings(e);
                p.prepareToPlay(48000.0, 512);
                const int expectedLat = (limiterMode == static_cast<int>(suite::SafetyLimiter::Mode::Lookahead)) ? 64 : 0;
                if (p.getLatencySamples() != expectedLat) {
                    std::printf("UI TEST FAIL: PSS480-002 expected latency %d, got %d\n", expectedLat, p.getLatencySamples());
                    return false;
                }
                juce::AudioBuffer<float> multi(6, 512);
                outIdx = { -1, -1, -1 };
                outPk = { 0.0f, 0.0f, 0.0f };
                for (int b = 0; b < 2; ++b) {
                    multi.clear();
                    juce::MidiBuffer m;
                    if (b == 0) m.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
                    p.processBlock(multi, m);
                    const int chs[3] = { 0, 2, 4 };
                    for (int bus = 0; bus < 3; ++bus) {
                        const float* ptr = multi.getReadPointer(chs[bus]);
                        for (int i = 0; i < 512; ++i) {
                            const float v = std::fabs(ptr[i]);
                            if (v > outPk[bus]) {
                                outPk[bus] = v;
                                outIdx[bus] = b * 512 + i;
                            }
                        }
                    }
                }
                // A late note can reach the UART in the next block, even with Turbo MIDI.
                juce::AudioBuffer<float> large(6, 8192);
                juce::MidiBuffer notes;
                notes.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 8191);
                p.processBlock(large, notes);
                juce::MidiBuffer reply;
                p.processBlock(multi, reply);
                notes.addEvents(reply, 0, -1, 8192);
                if (notes.getNumEvents() != 2 || (*notes.begin()).getMessage().getNoteNumber() != 67) {
                    std::printf("UI TEST FAIL: MIDI OUT should contain only the local G and its release\n");
                    return false;
                }
                // Verify reset() clears the 64-sample Lookahead delay ring so a buffered drum impulse does not leak
                if (expectedLat == 64) {
                    OpenPSS480AudioProcessor p2;
                    p2.enableAllBuses();
                    juce::String m2;
                    if (!p2.loadRomFile(tmpPgm, m2) || !p2.loadRomFile(tmpWave, m2)) return false;
                    p2.applyExtendedSettings(e);
                    p2.prepareToPlay(48000.0, 512);
                    juce::MidiBuffer lateNote;
                    lateNote.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 480);
                    multi.clear();
                    p2.processBlock(multi, lateNote);
                    p2.reset();
                    multi.clear();
                    juce::MidiBuffer empty;
                    p2.processBlock(multi, empty);
                    float leakedDr = 0.0f;
                    const float* drPtr = multi.getReadPointer(4);
                    for (int i = 0; i < 512; ++i) leakedDr = std::max(leakedDr, std::fabs(drPtr[i]));
                    if (leakedDr > outPk[2] * 0.05f) {
                        std::printf("UI TEST FAIL: PSS480-002 reset() leaked buffered Lookahead drum impulse (%.5f vs peak %.5f)\n",
                                    leakedDr, outPk[2]);
                        return false;
                    }
                    // Also verify switching back to Off clears latency cleanly
                    e.rt.limiterMode = 0;
                    p2.applyExtendedSettings(e);
                    if (p2.getLatencySamples() != 0) {
                        std::printf("UI TEST FAIL: PSS480-002 switching to Off kept non-zero latency %d\n", p2.getLatencySamples());
                        return false;
                    }
                }
                return true;
            };

            std::array<int, 3> idxOff{}, idxLa{};
            std::array<float, 3> pkOff{}, pkLa{};
            if (!measurePeaks(0, 0.0f, idxOff, pkOff) || !measurePeaks(3, -6.0f, idxLa, pkLa))
                return 1;
            if (pkOff[1] < 0.05f || pkOff[2] < 0.05f || pkLa[1] < 0.05f || pkLa[2] < 0.05f) {
                std::printf("UI TEST FAIL: PSS480-002 missing FM/Drum signal (off=%.3f/%.3f la=%.3f/%.3f)\n",
                            pkOff[1], pkOff[2], pkLa[1], pkLa[2]);
                return 1;
            }
            if (idxLa[0] != idxOff[0] + 64 || idxLa[1] != idxOff[1] + 64 || idxLa[2] != idxOff[2] + 64) {
                std::printf("UI TEST FAIL: PSS480-002 PDC mismatch off=(%d,%d,%d) la=(%d,%d,%d)\n",
                            idxOff[0], idxOff[1], idxOff[2], idxLa[0], idxLa[1], idxLa[2]);
                return 1;
            }
            // Verify masterVolumeDb (-6 dB) scales Main without altering aux stems
            if (std::fabs(pkLa[1] - pkOff[1]) > 1e-4f || std::fabs(pkLa[2] - pkOff[2]) > 1e-4f || pkLa[0] >= pkOff[0] * 0.65f) {
                std::printf("UI TEST FAIL: PSS480-002 aux stems must stay unattenuated (off=%.3f/%.3f/%.3f la=%.3f/%.3f/%.3f)\n",
                            pkOff[0], pkOff[1], pkOff[2], pkLa[0], pkLa[1], pkLa[2]);
                return 1;
            }

            // A held note must go silent once its note-off reaches the processor in a block it skips.
            auto tailAfterRelease = [&](const char* name, auto&& sendNoteOff) {
                OpenPSS480AudioProcessor p;
                juce::String msg;
                p.loadRomFile(tmpPgm, msg);
                p.loadRomFile(tmpWave, msg);
                p.prepareToPlay(48000.0, 512);
                juce::AudioBuffer<float> block(2, 512);
                juce::MidiBuffer noteOn;
                noteOn.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
                p.processBlock(block, noteOn);
                for (int i = 0; i < 4; ++i) {
                    juce::MidiBuffer none;
                    p.processBlock(block, none);
                }
                const float held = block.getMagnitude(0, 512);
                juce::MidiBuffer noteOff;
                noteOff.addEvent(juce::MidiMessage::noteOff(1, 60), 100);
                sendNoteOff(p, block, noteOff);
                for (int i = 0; i < 20; ++i) {
                    juce::MidiBuffer none;
                    p.processBlock(block, none);
                }
                const float tail = block.getMagnitude(0, 512);
                std::printf("  %s: held=%.4f tail=%.6f\n", name, held, tail);
                return held > 0.05f && tail < 1e-4f;
            };
            const bool lockMissOk = tailAfterRelease("note-off in a lock-miss block",
                [](OpenPSS480AudioProcessor& p, juce::AudioBuffer<float>& block, juce::MidiBuffer& midi) {
                    auto heldLock = p.lockBoardForTest();
                    p.processBlock(block, midi);
                });
            if (!lockMissOk) {
                std::printf("UI TEST FAIL: note-off in a lock-miss block left the note stuck\n");
                return 1;
            }
            const bool bypassOk = tailAfterRelease("note-off while bypassed",
                [](OpenPSS480AudioProcessor& p, juce::AudioBuffer<float>& block, juce::MidiBuffer& midi) {
                    p.processBlockBypassed(block, midi);
                });
            if (!bypassOk) {
                std::printf("UI TEST FAIL: note-off sent while bypassed left the note stuck\n");
                return 1;
            }
            const bool zeroSampleOk = tailAfterRelease("note-off in a zero-sample block",
                [](OpenPSS480AudioProcessor& p, juce::AudioBuffer<float>&, juce::MidiBuffer& midi) {
                    juce::AudioBuffer<float> empty(2, 0);
                    p.processBlock(empty, midi);
                });
            if (!zeroSampleOk) {
                std::printf("UI TEST FAIL: note-off in a zero-sample block left the note stuck\n");
                return 1;
            }
        }
        // A host CC 1 lane: a 0-127-0 ramp every 1 ms for 1 s at 48 kHz, then CC 1 = 100.
        auto addCc1Lane = [](juce::MidiBuffer& m, int blockStart, int blockSize) {
            for (int t = (blockStart + 47) / 48 * 48; t < blockStart + blockSize && t <= 48000; t += 48) {
                const int v = t == 48000 ? 100 : juce::roundToInt(127.0 * (t < 24000 ? t / 24000.0 : 2.0 - t / 24000.0));
                m.addEvent(juce::MidiMessage::controllerEvent(1, 1, v), t - blockStart);
            }
        };
        // 6o. A held note sounds at the same level after the host CC 1 lane.
        if (proc.hasProgramRom()) {
            OpenPSS480AudioProcessor q;
            q.prepareToPlay(48000.0, 512);
            juce::AudioBuffer<float> qBlock(2, 512);
            auto levelDb = [&](int blocks, const juce::MidiBuffer& first, bool lane) {
                double e = 0.0;
                for (int b = 0; b < blocks; ++b) {
                    juce::MidiBuffer m;
                    if (b == 0) m = first;
                    if (lane) addCc1Lane(m, b * 512, 512);
                    q.processBlock(qBlock, m);
                    for (int i = 0; i < 512; ++i) e += double(qBlock.getSample(0, i)) * qBlock.getSample(0, i);
                }
                return 10.0 * std::log10(e / (blocks * 512) + 1e-30);
            };
            juce::MidiBuffer pc, on;
            pc.addEvent(juce::MidiMessage::programChange(1, 0), 0);
            on.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(127)), 0);
            levelDb(150, {}, false);
            levelDb(30, pc, false);
            levelDb(47, on, false);
            const double held = levelDb(19, {}, false);
            levelDb(95, {}, true);
            levelDb(28, {}, false);
            const double after = levelDb(19, {}, false);
            std::printf("  held note: %.1f dB before a host CC 1 lane, %.1f dB after\n", held, after);
            if (std::abs(after - held) > 1.0) {
                std::printf("UI TEST FAIL: a host CC 1 lane every 1 ms silenced the held note\n");
                return 1;
            }
        }
        // 6h. Four bundled banks (28,800 bytes) reach the UART whole, and a fifth bank is refused.
        {
            const auto tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory);
            const auto tmpPgm = tmpDir.getChildFile("pss480_rx_count_pgm.bin");
            const auto tmpBank = tmpDir.getChildFile("pss480_rx_count_bank.syx");
            const auto tmpSram = tmpDir.getChildFile("pss480_rx_count.sram");
            // The program counts UART RX bytes in $2000-$2001 and keeps the last byte in $2002.
            std::vector<uint8_t> pgm(pss480::PSS480Board::kPgmRomSize, 0xEA);
            const uint8_t countLoop[] = { 0xAD, 0x21, 0x03, 0x10, 0xFB, 0xAD, 0x20, 0x03, 0x8D, 0x02, 0x20,
                                          0xEE, 0x00, 0x20, 0xD0, 0xF0, 0xEE, 0x01, 0x20, 0x4C, 0x00, 0x80 };
            std::copy(std::begin(countLoop), std::end(countLoop), pgm.begin());
            pgm[0x7FFC] = 0x00; pgm[0x7FFD] = 0x80;
            tmpPgm.replaceWithData(pgm.data(), pgm.size());
            tmpBank.replaceWithData(BinaryData::Alan_M_PSS480_Bank_A_syx,
                                    static_cast<size_t>(BinaryData::Alan_M_PSS480_Bank_A_syxSize));
            OpenPSS480AudioProcessor p;
            juce::String msg;
            p.loadRomFile(tmpPgm, msg);
            p.prepareToPlay(48000.0, 512);
            int lastRx = 0;
            auto rxCount = [&] {
                juce::MemoryBlock sram;
                p.exportNvramBackup(tmpSram);
                tmpSram.loadFileAsData(sram);
                const auto* ram = static_cast<const uint8_t*>(sram.getData());
                lastRx = ram[2];
                return ram[0] | (ram[1] << 8);
            };
            const int before = rxCount();
            int accepted = 0;
            for (int i = 0; i < 5; ++i)
                accepted += p.loadSysExFile(tmpBank, msg) ? 1 : 0;
            juce::AudioBuffer<float> block(2, 512);
            for (int i = 0; i < 1000; ++i) {
                juce::MidiBuffer none;
                p.processBlock(block, none);
            }
            const int received = rxCount() - before;
            tmpPgm.deleteFile();
            tmpBank.deleteFile();
            tmpSram.deleteFile();
            std::printf("  bank .syx loads: %d of 5 accepted, %d bytes received\n", accepted, received);
            if (accepted != 4 || received != 4 * 7200) {
                std::printf("UI TEST FAIL: .syx bytes were dropped, or the queue overflow was not refused\n");
                return 1;
            }

            // 6l. A mod wheel sweep sends CC 1 only for a new 7-bit value, at most once per 10 ms.
            auto sweepCc1 = [&](float from, float to, int steps, int blockSize) {
                const int start = rxCount();
                juce::AudioBuffer<float> sweepBlock(2, blockSize);
                for (int i = 0; i <= steps + 100; ++i) {
                    p.setModWheel(from + (to - from) * float(std::min(i, steps)) / float(steps));
                    juce::MidiBuffer none;
                    p.processBlock(sweepBlock, none);
                }
                return (rxCount() - start) / 3;
            };
            const int slowSweep = sweepCc1(0.0f, 1.0f, 1000, 512);
            const int fastSweep = sweepCc1(1.0f, 0.0f, 750, 32);
            const int laneStart = rxCount();
            juce::AudioBuffer<float> laneBlock(2, 512);
            for (int b = 0; b < 100; ++b) {
                juce::MidiBuffer lane;
                addCc1Lane(lane, b * 512, 512);
                p.processBlock(laneBlock, lane);
            }
            const int hostLane = (rxCount() - laneStart) / 3;
            tmpSram.deleteFile();
            std::printf("  mod wheel sweeps: %d CC 1 messages over 10.7 s, %d over 0.5 s; host lane: %d, last value %d\n",
                        slowSweep, fastSweep, hostLane, lastRx);
            if (slowSweep > 128 || fastSweep > 1 + 750 * 32 / 480 + 100 * 32 / 480 || hostLane > 1 + 100 * 512 / 480 || lastRx != 100) {
                std::printf("UI TEST FAIL: the mod wheel sends CC 1 too often, or the last host value was lost\n");
                return 1;
            }
        }
    }

    // 6i. Validators and Python harnesses must not write the last-session file.
    for (const char* exe : { "auval", "auvaltool", "pluginval", "vst3plugintesthost", "python", "python3", "python3.12", "pythonw" }) {
        if (!suite::LastSessionState::isPluginHelperProcessName(exe)) {
            std::printf("UI TEST FAIL: LastSessionState runs inside %s\n", exe);
            return 1;
        }
    }
    if (suite::LastSessionState::isPluginHelperProcessName("reaper")) {
        std::printf("UI TEST FAIL: LastSessionState incorrectly excluded normal DAW host\n");
        return 1;
    }

    // 6j. The LIM button is lit only while the limiter is on.
    {
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed3(static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        suite::SuiteToolbar* toolbar = nullptr;
        juce::TextButton* lim = nullptr;
        for (auto* child : ed3->getChildren())
            if (auto* tb = dynamic_cast<suite::SuiteToolbar*>(child)) toolbar = tb;
        const juce::StringArray limLabels{ "LIM:-", "SOFT", "BRKW", "LOOK" };
        if (toolbar != nullptr)
            for (auto* child : toolbar->getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*>(child); b != nullptr && limLabels.contains(b->getButtonText())) lim = b;
        if (lim == nullptr) {
            std::printf("UI TEST FAIL: toolbar LIM button not found\n");
            return 1;
        }
        std::map<juce::String, juce::uint32> colourByLabel;
        for (int i = 0; i < 4; ++i) {
            lim->onClick();
            colourByLabel[lim->getButtonText()] = lim->findColour(juce::TextButton::buttonColourId).getARGB();
        }
        const auto off = colourByLabel["LIM:-"];
        const auto on = colourByLabel["SOFT"];
        toolbar->setMasterState(0.0f, 0, false);
        const auto restoredOff = lim->findColour(juce::TextButton::buttonColourId).getARGB();
        if (off == on || colourByLabel["BRKW"] != on || colourByLabel["LOOK"] != on || restoredOff != off) {
            std::printf("UI TEST FAIL: LIM button colour does not follow the limiter mode (off=%08X soft=%08X brkw=%08X look=%08X restored off=%08X)\n",
                        off, on, colourByLabel["BRKW"], colourByLabel["LOOK"], restoredOff);
            return 1;
        }
    }

    // 6k. A new editor shows the current patch in the toolbar before the first timer tick.
    {
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed4(static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        juce::String patchText;
        for (auto* child : ed4->getChildren())
            if (auto* tb = dynamic_cast<suite::SuiteToolbar*>(child))
                for (auto* c : tb->getChildren())
                    if (auto* b = dynamic_cast<juce::TextButton*>(c); b != nullptr && b->getButtonText().endsWith("  v")) patchText = b->getButtonText();
        if (patchText.isEmpty() || patchText == "Init  v") {
            std::printf("UI TEST FAIL: a new editor shows \"%s\" in the toolbar, not the current patch\n", patchText.toRawUTF8());
            return 1;
        }
    }

    // 6p. PSS480-c12 / PSS480-c16 / ATC1-c11 / overlay scaling & menu-click guards.
    {
        if (!proc.midiCc().setParamFromText("masterGain", "50")
            || std::fabs(proc.apvts.getRawParameterValue("masterGain")->load() - 0.50f) > 0.01f
            || !proc.midiCc().setParamFromText("pitchWheel", "-50%")
            || std::fabs(proc.apvts.getRawParameterValue("pitchWheel")->load() - (-0.50f)) > 0.01f
            || !proc.midiCc().setParamFromText("pitchWheel", "0")
            || std::fabs(proc.apvts.getRawParameterValue("pitchWheel")->load()) > 0.01f) {
            std::printf("UI TEST FAIL: ATC1-c11 setParamFromText failed on %% / bipolar parameters\n");
            return 1;
        }
        proc.midiCc().resetParamToDefault("masterGain");

        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed5(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        auto& p5 = ed5->panel();
        auto pumpN = [&](int n) {
            for (int i = 0; i < n; ++i) {
                emptyMidi.clear();
                proc.processBlock(buf, emptyMidi);
            }
        };
        auto mkEv = [&](juce::Point<float> pos, int mods) {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos,
                                    juce::ModifierKeys(mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    &p5, &p5, now, pos, now, 1, false);
        };

        // Hold INTRO/FILL 1 (row 8, col 2 at ~744, 480) continuously across 20 blocks (>200 ms > old 60 ms pulse).
        const juce::Point<float> introFill1Pos(744.0f, 480.0f);
        p5.mouseDown(mkEv(introFill1Pos, juce::ModifierKeys::leftButtonModifier));
        pumpN(20);
        if (!proc.isPanelButtonDownForTest(8, 2)) {
            std::printf("UI TEST FAIL: PSS480-c12 INTRO/FILL 1 did not stay held while mouse remained down\n");
            return 1;
        }
        p5.mouseUp(mkEv(introFill1Pos, juce::ModifierKeys::leftButtonModifier));
        pumpN(2);
        if (proc.isPanelButtonDownForTest(8, 2)) {
            std::printf("UI TEST FAIL: PSS480-c12 INTRO/FILL 1 did not release on mouseUp\n");
            return 1;
        }

        // Shift-click PORTA (row 6, col 3 at ~1049, 333) to latch while pressing VALUE + (UP at ~650, 215).
        const juce::Point<float> portaPos(1049.0f, 333.0f);
        const juce::Point<float> upPos(650.0f, 215.0f);
        p5.mouseDown(mkEv(portaPos, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier));
        p5.mouseUp(mkEv(portaPos, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier));
        pumpN(6);
        p5.mouseDown(mkEv(upPos, juce::ModifierKeys::leftButtonModifier));
        pumpN(4);
        const bool portaHeldWithUp = p5.isPortamentoHeld() && proc.isPanelButtonDownForTest(6, 3);
        p5.mouseUp(mkEv(upPos, juce::ModifierKeys::leftButtonModifier));
        p5.mouseDown(mkEv(portaPos, juce::ModifierKeys::leftButtonModifier));
        p5.mouseUp(mkEv(portaPos, juce::ModifierKeys::leftButtonModifier));
        pumpN(2);
        if (!portaHeldWithUp || p5.isPortamentoHeld() || proc.isPanelButtonDownForTest(6, 3)) {
            std::printf("UI TEST FAIL: PSS480-c12 PORTAMENTO Shift-latch + VALUE + hold/release failed\n");
            return 1;
        }

        // Right-click on modWheelRect_ (100, 614) opens parameter menu without moving modWheel.
        proc.setModWheel(0.42f);
        pumpN(2);
        p5.mouseDown(mkEv({ 100.0f, 614.0f }, juce::ModifierKeys::rightButtonModifier));
        p5.mouseUp(mkEv({ 100.0f, 614.0f }, juce::ModifierKeys::rightButtonModifier));
        const bool modMenuOpened = juce::PopupMenu::dismissAllActiveMenus();
        if (!modMenuOpened || std::fabs(proc.apvts.getRawParameterValue("modWheel")->load() - 0.42f) > 0.01f) {
            std::printf("UI TEST FAIL: PSS480-c16 right-clicking Mod Wheel did not open parameter menu cleanly\n");
            return 1;
        }
        proc.setModWheel(0.0f);

        // Minimum size (660x384) scales overlays to fit & guards right-click/Alt-click on overlay buttons.
        ed5->setSize(660, 384);
        ed5->setSettingsOverlayVisible(true);
        bool settingsFitsMin = false;
        int menuPresses = 0;
        for (auto* ch : ed5->getChildren()) {
            if (auto* sd = dynamic_cast<suite::ExtendedSettingsDialog*>(ch); sd != nullptr && sd->isVisible()) {
                const auto shown = ed5->getLocalArea(sd, sd->getLocalBounds());
                settingsFitsMin = ed5->getLocalBounds().withTrimmedTop(OpenPSS480AudioProcessorEditor::kToolbarH).contains(shown);
                std::function<void(juce::Component&)> walk = [&](juce::Component& root) {
                    if (auto* b = dynamic_cast<juce::Button*>(&root)) {
                        const auto saved = b->onClick;
                        b->onClick = [&menuPresses] { ++menuPresses; };
                        const auto at = b->getLocalBounds().getCentre().toFloat();
                        const auto now = juce::Time::getCurrentTime();
                        for (int mods : { int(juce::ModifierKeys::rightButtonModifier),
                                          juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier }) {
                            const juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), at,
                                                      juce::ModifierKeys(mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                      b, b, now, at, now, 1, false);
                            static_cast<juce::Component*>(b)->mouseDown(ev);
                            static_cast<juce::Component*>(b)->mouseUp(ev);
                        }
                        b->onClick = saved;
                    }
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&root)) {
                        for (int i = 0; i < tabs->getNumTabs(); ++i)
                            if (auto* pg = tabs->getTabContentComponent(i)) walk(*pg);
                    }
                    for (auto* sub : root.getChildren()) walk(*sub);
                };
                walk(*sd);
            }
        }
        const bool escClosed = ed5->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        if (!settingsFitsMin || menuPresses != 0 || !escClosed) {
            std::printf("UI TEST FAIL: min-size overlay fit (%d), button menu guards (%d), or Esc close (%d) failed\n",
                        settingsFitsMin ? 1 : 0, menuPresses, escClosed ? 1 : 0);
            return 1;
        }
    }

    // 6o. Wave 2: All parameters round-trip getText <-> getValueForText & bare "0", CC overrides clear on reset at default,
    //     and PSS480Panel ignores secondary right-button mouseUp while releasing active key on off-keybed drag.
    {
        for (auto* baseParam : proc.getParameters()) {
            auto* rp = dynamic_cast<juce::RangedAudioParameter*>(baseParam);
            if (rp == nullptr) continue;
            for (const float step : { 0.0f, 0.5f, 1.0f }) {
                const auto txt = rp->getText(step, 64).trim();
                const float parsed = rp->getValueForText(txt);
                if (!std::isfinite(parsed) || rp->getText(std::clamp(parsed, 0.0f, 1.0f), 64).trim() != txt) {
                    std::printf("UI TEST FAIL: parameter round-trip failed on %s (%s)\n",
                                rp->paramID.toRawUTF8(), txt.toRawUTF8());
                    return 1;
                }
            }
            if (!std::isfinite(rp->getValueForText("0"))) {
                std::printf("UI TEST FAIL: bare '0' failed on %s\n", rp->paramID.toRawUTF8());
                return 1;
            }
        }
        auto* pw = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts.getParameter("pitchWheel"));
        if (pw == nullptr || std::fabs(pw->convertFrom0to1(pw->getValueForText("0"))) > 0.01f) {
            std::printf("UI TEST FAIL: bare '0' on pitchWheel did not center at 0%%\n");
            return 1;
        }

        proc.midiCc().resetParamToDefault("masterGain");
        proc.midiCc().assignCc("masterGain", 7);
        proc.midiCc().applyCc(7, 0);
        if (proc.midiCc().valueFor("masterGain") > 0.05f) {
            std::printf("UI TEST FAIL: CC7=0 did not override masterGain\n");
            return 1;
        }
        proc.midiCc().resetParamToDefault("masterGain");
        if (std::fabs(proc.midiCc().valueFor("masterGain") - 0.95f) > 0.02f) {
            std::printf("UI TEST FAIL: resetParamToDefault did not clear CC override at default\n");
            return 1;
        }
        proc.midiCc().assignCc("masterGain", -1);

        std::unique_ptr<OpenPSS480AudioProcessorEditor> edW(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        auto& pnl = edW->panel();
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        auto mk = [&](juce::Point<float> pt, int m) {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent(src, pt, juce::ModifierKeys(m), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &pnl, &pnl, now, pt, now, 1, false);
        };
        const juce::Point<float> keyPt(360.0f, 650.0f);
        pnl.mouseDown(mk(keyPt, juce::ModifierKeys::leftButtonModifier));
        emptyMidi.clear();
        proc.processBlock(buf, emptyMidi);
        bool anyHeld = false;
        for (bool k : proc.getTelemetry().activeKeys) if (k) anyHeld = true;
        pnl.mouseUp(mk(keyPt, juce::ModifierKeys::rightButtonModifier));
        emptyMidi.clear();
        proc.processBlock(buf, emptyMidi);
        bool stillHeldAfterRightUp = false;
        for (bool k : proc.getTelemetry().activeKeys) if (k) stillHeldAfterRightUp = true;
        pnl.mouseDrag(mk({ -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
        emptyMidi.clear();
        proc.processBlock(buf, emptyMidi);
        bool heldAfterOffBed = false;
        for (bool k : proc.getTelemetry().activeKeys) if (k) heldAfterOffBed = true;
        pnl.mouseUp(mk({ -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
        if (!anyHeld || !stillHeldAfterRightUp || heldAfterOffBed) {
            std::printf("UI TEST FAIL: keybed right-button mouseUp or off-keybed drag release failed (%d/%d/%d)\n",
                        anyHeld ? 1 : 0, stillHeldAfterRightUp ? 1 : 0, heldAfterOffBed ? 1 : 0);
            return 1;
        }
    }

    // 6m. The tail lasts until a release-rate-0 note falls 60 dB.
    {
        pss480::YM3420Fm fm;
        fm.writeReg(0x20, 0x40);
        fm.writeReg(0x40, 0x01); fm.writeReg(0x60, 0x7F); fm.writeReg(0x80, 0x3F);
        fm.writeReg(0x48, 0x01); fm.writeReg(0x68, 0x00); fm.writeReg(0x88, 0x3F);
        fm.writeReg(0xA8, 0x00); fm.writeReg(0xC8, 0x00); fm.writeReg(0xE8, 0x00); // D1R 0, D2R 0, D1L 0, RR 0
        fm.writeReg(0x28, 0x00);
        fm.writeReg(0x30, 0x00);
        fm.writeReg(0x38, 0x44); // F-number 4096, block 1: key code 6, no rate key scaling, period 1024 samples
        fm.writeReg(0x08, 0x18);
        constexpr int win = 5 * 1024;
        const double winSecs = win / pss480::YM3420Fm::kSampleRateHz;
        auto windowRms = [&] {
            double e = 0.0;
            for (int i = 0; i < win; ++i) {
                float l = 0.0f, r = 0.0f;
                fm.stepSample(l, r);
                e += double(l) * l;
            }
            return std::sqrt(e / win);
        };
        windowRms();
        const double held = windowRms();
        fm.writeReg(0x08, 0x00);
        double t60 = 0.0;
        while (t60 < 300.0 && windowRms() > held * 1e-3) t60 += winSecs;
        std::printf("  release rate 0 falls 60 dB after %.1f s; tail %.1f s\n", t60, proc.getTailLengthSeconds());
        if (held <= 0.0 || t60 < 130.0 || t60 > proc.getTailLengthSeconds()) {
            std::printf("UI TEST FAIL: the tail does not cover the slowest release\n");
            return 1;
        }
    }

    // 6n. A ROM loads from each folder that the README lists, but not from a subfolder.
    if (!proc.hasProgramRom()) {
        const auto docs = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        const auto cwd = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("pss480_rom_search");
        const auto oldCwd = juce::File::getCurrentWorkingDirectory();
        const juce::File folders[] = { cwd.getChildFile("sub"),
                                       docs.getChildFile("OpenAM-PSS480").getChildFile("ROMs"),
                                       docs.getChildFile("OpenPSS480").getChildFile("ROMs"),
                                       juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
                                       juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory(),
                                       cwd };
        std::vector<uint8_t> pgm(pss480::PSS480Board::kPgmRomSize, 0xEA);
        pgm[0] = 0x4C; pgm[1] = 0x00; pgm[2] = 0x80; // JMP $8000
        pgm[0x7FFC] = 0x00; pgm[0x7FFD] = 0x80;
        cwd.createDirectory();
        cwd.setAsCurrentWorkingDirectory();
        juce::String loaded;
        for (const auto& dir : folders) {
            juce::Array<juce::File> made;
            for (auto d = dir; !d.isDirectory(); d = d.getParentDirectory()) made.add(d);
            dir.createDirectory();
            const auto rom = dir.getChildFile("pss480_pss580_pgm_xe418c00.bin");
            rom.replaceWithData(pgm.data(), pgm.size());
            loaded << (OpenPSS480AudioProcessor().hasProgramRom() ? "1" : "0");
            rom.deleteFile();
            for (const auto& d : made) d.deleteFile();
        }
        oldCwd.setAsCurrentWorkingDirectory();
        cwd.deleteRecursively();
        std::printf("  ROM search, a working-directory subfolder and then the five listed folders: %s\n", loaded.toRawUTF8());
        if (loaded != "011111") {
            std::printf("UI TEST FAIL: the ROM search must read the listed folders and skip their subfolders\n");
            return 1;
        }
    }

    // 6q. Stacked 2-board (24-voice) FM routing, exact per-note Note Off ownership, and idle board-1 gating.
    {
        const auto tmpPgm = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                .getChildFile("pss480_24v_poly_pgm.bin");
        struct Cleanup {
            juce::File f;
            ~Cleanup() { f.deleteFile(); }
        } cleanup{ tmpPgm };

        std::vector<uint8_t> pgm(pss480::PSS480Board::kPgmRomSize, 0xEA);
        size_t pc = 0;
        auto emit = [&](std::initializer_list<uint8_t> bytes) {
            std::for_each(bytes.begin(), bytes.end(), [&](uint8_t b) { pgm[pc++] = b; });
        };
        auto emitSta = [&](uint16_t addr, uint8_t val) {
            emit({ 0xA9, val, 0x8D, static_cast<uint8_t>(addr & 0xFF), static_cast<uint8_t>(addr >> 8) });
        };
        auto emitJmp = [&](uint16_t target) {
            emit({ 0x4C, static_cast<uint8_t>(target & 0xFF), static_cast<uint8_t>(target >> 8) });
        };
        auto patchRel = [&](size_t branchOpIdx) {
            const int delta = static_cast<int>(pc) - static_cast<int>(branchOpIdx + 2);
            pgm[branchOpIdx + 1] = static_cast<uint8_t>(delta & 0xFF);
        };

        const std::array<int, 12> voiceIndices{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        std::for_each(voiceIndices.begin(), voiceIndices.end(), [&](int v) {
            const uint8_t pair = static_cast<uint8_t>(v >> 1);
            const uint8_t oddBit = (v & 1) ? 0x80u : 0x00u;
            const uint8_t opOff = static_cast<uint8_t>(((v & 1) ? 0x10u : 0x00u) + pair);
            emitSta(static_cast<uint16_t>(0x0220u + pair), static_cast<uint8_t>(oddBit | 0x40u));
            emitSta(static_cast<uint16_t>(0x0228u + pair), static_cast<uint8_t>(oddBit | ((4027 >> 6) & 0x1F)));
            emitSta(static_cast<uint16_t>(0x0230u + pair), static_cast<uint8_t>(oddBit | (4027 & 0x3F)));
            emitSta(static_cast<uint16_t>(0x0238u + pair), static_cast<uint8_t>(oddBit | (((4027 >> 11) & 3) << 5) | (4 << 2)));
            emitSta(static_cast<uint16_t>(0x0240u + opOff), 0x01u);
            emitSta(static_cast<uint16_t>(0x0260u + opOff), 0x7Fu);
            emitSta(static_cast<uint16_t>(0x0280u + opOff), 0x3Fu);
            emitSta(static_cast<uint16_t>(0x0248u + opOff), 0x01u);
            emitSta(static_cast<uint16_t>(0x0268u + opOff), 0x18u);
            emitSta(static_cast<uint16_t>(0x0288u + opOff), 0x3Fu);
            emitSta(static_cast<uint16_t>(0x02A8u + opOff), 0x00u);
            emitSta(static_cast<uint16_t>(0x02C8u + opOff), 0x00u);
            emitSta(static_cast<uint16_t>(0x02E8u + opOff), 0x0Fu);
            emit({ 0xA9, 0xFF, 0x85, static_cast<uint8_t>(0x30 + v) });
        });
        const std::array<uint8_t, 10> clrZp{ 0x00, 0x01, 0x02, 0x03, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25 };
        std::for_each(clrZp.begin(), clrZp.end(), [&](uint8_t zp) { emit({ 0x64, zp }); });

        const uint16_t loopAddr = static_cast<uint16_t>(0x8000u + pc);
        emit({ 0xAD, 0x21, 0x03, 0x10, 0xFB });
        emit({ 0xAD, 0x20, 0x03 });
        const size_t brData = pc;
        emit({ 0x10, 0x00 });
        emit({ 0x85, 0x00, 0xA9, 0x01, 0x85, 0x03 });
        emitJmp(loopAddr);

        patchRel(brData);
        emit({ 0xA6, 0x03, 0xE0, 0x01 });
        const size_t brNotD1 = pc;
        emit({ 0xD0, 0x00 });
        emit({ 0x85, 0x01, 0xE6, 0x03 });
        emitJmp(loopAddr);

        patchRel(brNotD1);
        emit({ 0xE0, 0x02, 0xF0, 0x03 });
        emitJmp(loopAddr);
        emit({ 0x85, 0x02, 0xC6, 0x03 });

        emit({ 0xA5, 0x00, 0xC9, 0x90 });
        const size_t brCheckOff = pc;
        emit({ 0xD0, 0x00 });
        emit({ 0xA5, 0x02 });
        const size_t brVelZero = pc;
        emit({ 0xF0, 0x00 });

        emit({ 0xA2, 0x00 });
        const uint16_t findFreeAddr = static_cast<uint16_t>(0x8000u + pc);
        emit({ 0xB5, 0x30, 0xC9, 0xFF });
        const size_t brFoundFree = pc;
        emit({ 0xF0, 0x00 });
        emit({ 0xE8, 0xE0, 0x0C });
        const size_t brNextFree = pc;
        emit({ 0xD0, 0x00 });
        pgm[brNextFree + 1] = static_cast<uint8_t>((static_cast<int>(findFreeAddr - 0x8000u) - static_cast<int>(brNextFree + 2)) & 0xFF);
        emitJmp(loopAddr);

        patchRel(brFoundFree);
        emit({ 0xA5, 0x01, 0x95, 0x30, 0x8A, 0xA8, 0x4A, 0xAA, 0x98, 0x29, 0x01 });
        const size_t brOddOn = pc;
        emit({ 0xD0, 0x00 });
        emit({ 0xA9, 0x18 });
        const size_t brApplyOn = pc;
        emit({ 0x80, 0x00 });
        patchRel(brOddOn);
        emit({ 0xA9, 0x60 });
        patchRel(brApplyOn);
        emit({ 0x15, 0x20, 0x95, 0x20, 0x85, 0x04, 0x8A, 0x05, 0x04, 0x8D, 0x08, 0x02 });
        emitJmp(loopAddr);

        patchRel(brCheckOff);
        emit({ 0xC9, 0x80, 0xF0, 0x03 });
        emitJmp(loopAddr);
        patchRel(brVelZero);
        emit({ 0xA2, 0x00 });
        const uint16_t findNoteAddr = static_cast<uint16_t>(0x8000u + pc);
        emit({ 0xB5, 0x30, 0xC5, 0x01 });
        const size_t brFoundNote = pc;
        emit({ 0xF0, 0x00 });
        emit({ 0xE8, 0xE0, 0x0C });
        const size_t brNextNote = pc;
        emit({ 0xD0, 0x00 });
        pgm[brNextNote + 1] = static_cast<uint8_t>((static_cast<int>(findNoteAddr - 0x8000u) - static_cast<int>(brNextNote + 2)) & 0xFF);
        emitJmp(loopAddr);

        patchRel(brFoundNote);
        emit({ 0xA9, 0xFF, 0x95, 0x30, 0x8A, 0xA8, 0x4A, 0xAA, 0x98, 0x29, 0x01 });
        const size_t brOddOff = pc;
        emit({ 0xD0, 0x00 });
        emit({ 0xA9, 0xE7 });
        const size_t brApplyOff = pc;
        emit({ 0x80, 0x00 });
        patchRel(brOddOff);
        emit({ 0xA9, 0x9F });
        patchRel(brApplyOff);
        emit({ 0x35, 0x20, 0x95, 0x20, 0x85, 0x04, 0x8A, 0x05, 0x04, 0x8D, 0x08, 0x02 });
        emitJmp(loopAddr);
        pgm[0x7FFC] = 0x00; pgm[0x7FFD] = 0x80;
        tmpPgm.replaceWithData(pgm.data(), pgm.size());

        OpenPSS480AudioProcessor p24;
        juce::String loadMsg;
        if (!p24.loadRomFile(tmpPgm, loadMsg)) {
            std::printf("UI TEST FAIL: 24-voice synthetic ROM load failed: %s\n", loadMsg.toRawUTF8());
            return 1;
        }
        auto ext24 = p24.getExtendedSettings();
        ext24.rt.turboMidi = true;
        p24.applyExtendedSettings(ext24);
        p24.prepareToPlay(48000.0, 512);
        juce::AudioBuffer<float> block24(2, 512);

        auto pumpBlocks24 = [&](int count, juce::MidiBuffer firstMidi) {
            int i = 0;
            while (i < count) {
                juce::MidiBuffer m;
                if (i == 0) m.swapWith(firstMidi);
                p24.processBlock(block24, m);
                ++i;
            }
        };

        // 1. Single note must stay on primary board 0 while board 1 remains idle.
        juce::MidiBuffer oneNoteOn;
        oneNoteOn.addEvent(juce::MidiMessage::noteOn(1, 48, uint8_t(100)), 0);
        pumpBlocks24(4, std::move(oneNoteOn));
        const auto singleCounts = p24.boardActiveVoiceCountsForTest();
        const float singlePeak = block24.getMagnitude(0, 512);
        if (singleCounts[0] != 1 || singleCounts[1] != 0 || p24.isSecondaryBoardActiveForTest()
            || !std::isfinite(singlePeak) || singlePeak < 0.02f) {
            std::printf("UI TEST FAIL: single note woke secondary board or misrouted (%d/%d active2=%d peak=%.4f)\n",
                        singleCounts[0], singleCounts[1], p24.isSecondaryBoardActiveForTest() ? 1 : 0, singlePeak);
            return 1;
        }

        // 2. Add 23 more simultaneous notes -> 12 voices on board 0 + 12 voices on board 1 = 24 total.
        juce::MidiBuffer rest23;
        int n = 49;
        while (n < 72) {
            rest23.addEvent(juce::MidiMessage::noteOn(1, n, uint8_t(100)), 0);
            ++n;
        }
        pumpBlocks24(8, std::move(rest23));
        const auto fullCounts = p24.boardActiveVoiceCountsForTest();
        const int fullTelVoices = p24.getTelemetry().activeFmVoices;
        const float chordPeak = block24.getMagnitude(0, 512);
        if (fullCounts[0] != 12 || fullCounts[1] != 12 || fullTelVoices != 24
            || !p24.isSecondaryBoardActiveForTest() || !std::isfinite(chordPeak) || chordPeak <= singlePeak) {
            std::printf("UI TEST FAIL: 24-voice chord expected 12+12=24, got %d+%d (tel=%d active2=%d peak=%.4f)\n",
                        fullCounts[0], fullCounts[1], fullTelVoices, p24.isSecondaryBoardActiveForTest() ? 1 : 0, chordPeak);
            return 1;
        }

        // 3. Release only odd-indexed notes (49, 51, ..., 71 -> owned by board 1) and confirm board 1 returns to idle
        //    while board 0 keeps all 12 of its notes sounding.
        juce::MidiBuffer releaseBoard1;
        int oddNote = 49;
        while (oddNote < 72) {
            releaseBoard1.addEvent(juce::MidiMessage::noteOff(1, oddNote), 0);
            oddNote += 2;
        }
        pumpBlocks24(24, std::move(releaseBoard1));
        const auto halfCounts = p24.boardActiveVoiceCountsForTest();
        if (halfCounts[0] != 12 || halfCounts[1] != 0 || p24.isSecondaryBoardActiveForTest()) {
            std::printf("UI TEST FAIL: releasing board 1 notes expected 12+0 idle, got %d+%d (active2=%d)\n",
                        halfCounts[0], halfCounts[1], p24.isSecondaryBoardActiveForTest() ? 1 : 0);
            return 1;
        }

        // 4. Release remaining board 0 notes -> 0 + 0 voices.
        juce::MidiBuffer releaseBoard0;
        int evenNote = 48;
        while (evenNote < 72) {
            releaseBoard0.addEvent(juce::MidiMessage::noteOff(1, evenNote), 0);
            evenNote += 2;
        }
        pumpBlocks24(16, std::move(releaseBoard0));
        const auto endCounts = p24.boardActiveVoiceCountsForTest();
        if (endCounts[0] != 0 || endCounts[1] != 0) {
            std::printf("UI TEST FAIL: final release left voices active (%d+%d)\n", endCounts[0], endCounts[1]);
            return 1;
        }
        std::printf("  24-voice 2-board routing & idle gating OK (1+0 -> 12+12 -> 12+0 idle -> 0+0).\n");
    }

    // 6r. Interactive MIDI Learn: arm, ignore CC 120/121/123, capture CC 64 even with sustainInverted,
    //     capture normal CC with immediate apply, flushHostNotification, unlearn, and banner + Esc cancel.
    {
        auto* fmParam = proc.apvts.getParameter("fmMix");
        if (fmParam != nullptr)
            fmParam->setValueNotifyingHost(fmParam->convertTo0to1(0.60f));
        auto savedExt = proc.getExtendedSettings();
        auto invExt = savedExt;
        invExt.rt.sustainInverted = true;
        proc.applyExtendedSettings(invExt);

        std::unique_ptr<OpenPSS480AudioProcessorEditor> edLearn(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        const int baseChildren = edLearn->getNumChildComponents();
        proc.midiCc().startLearn("fmMix", edLearn.get());
        const bool armedOk = proc.midiCc().isLearning("fmMix")
                             && fmParam != nullptr
                             && proc.midiCc().learningDisplayName() == fmParam->getName(64)
                             && edLearn->getNumChildComponents() == baseChildren + 1;

        juce::MidiBuffer modeMsgs;
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 1);
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 2);
        proc.processBlock(buf, modeMsgs);
        const bool ignoredModeMsgs = proc.midiCc().isLearning("fmMix")
                                     && proc.midiCc().assignment("fmMix") == -1;

        juce::MidiBuffer learnCc64;
        learnCc64.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
        proc.processBlock(buf, learnCc64);
        const bool learnedCc64 = !proc.midiCc().isLearning()
                                 && proc.midiCc().assignment("fmMix") == 64
                                 && proc.midiCc().hasMapping(64)
                                 && proc.midiCc().valueFor("fmMix") < 0.05f
                                 && proc.midiCc().flushHostNotification()
                                 && !proc.midiCc().flushHostNotification();

        proc.midiCc().startLearn("fmMix", edLearn.get());
        juce::MidiBuffer learnCc102;
        learnCc102.addEvent(juce::MidiMessage::controllerEvent(1, 102, 127), 0);
        proc.processBlock(buf, learnCc102);
        const bool learnedCc102 = !proc.midiCc().isLearning()
                                  && proc.midiCc().assignment("fmMix") == 102
                                  && proc.midiCc().hasMapping(102)
                                  && proc.midiCc().valueFor("fmMix") > 1.45f
                                  && proc.midiCc().flushHostNotification()
                                  && !proc.midiCc().hasMapping(64);

        proc.midiCc().assignCc("fmMix", -1);
        const bool unlearnedOk = proc.midiCc().assignment("fmMix") == -1
                                 && !proc.midiCc().hasMapping(102)
                                 && std::fabs(proc.midiCc().valueFor("fmMix") - 0.60f) < 0.02f;

        proc.midiCc().startLearn("fmMix", edLearn.get());
        const bool escHandled = edLearn->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        const bool cancelledOk = escHandled
                                 && !proc.midiCc().isLearning()
                                 && edLearn->getNumChildComponents() == baseChildren;

        proc.applyExtendedSettings(savedExt);
        proc.midiCc().resetParamToDefault("fmMix");
        if (!armedOk || !ignoredModeMsgs || !learnedCc64 || !learnedCc102 || !unlearnedOk || !cancelledOk) {
            std::printf("UI TEST FAIL: MIDI Learn check failed (arm=%d mode=%d cc64=%d cc102=%d unlearn=%d esc=%d)\n",
                        static_cast<int>(armedOk), static_cast<int>(ignoredModeMsgs), static_cast<int>(learnedCc64),
                        static_cast<int>(learnedCc102), static_cast<int>(unlearnedOk), static_cast<int>(cancelledOk));
            return 1;
        }
    }

    std::printf("UI & Wheel Self-Tests + Phase 0-3 Suite Checks OK.\n");
    return 0;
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

    // 1. Test real-time stereo rendering at 44.1 kHz
    inst->prepareToPlay(44100.0, 512);
    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer chord;
    chord.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(115)), 0);
    chord.addEvent(juce::MidiMessage::noteOn(1, 64, uint8_t(110)), 0);
    chord.addEvent(juce::MidiMessage::noteOn(1, 67, uint8_t(105)), 0);
    chord.addEvent(juce::MidiMessage::pitchWheel(1, 10240), 16);
    chord.addEvent(juce::MidiMessage::controllerEvent(1, 1, 64), 32);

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
#if JUCE_LINUX
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return nullptr; };
#endif
    juce::ScopedJuceInitialiser_GUI gui;

    if (argc >= 3 && juce::String(argv[1]) == "--validate-vst3") {
        return validateVst3Bundle(argv[2]);
    }
    if (argc >= 2 && juce::String(argv[1]) == "--test-ui") {
        return runUiAndWheelSelfTests();
    }
    if (argc >= 2 && juce::String(argv[1]) == "--demo-ui") {
        return renderDemoUiSnapshots();
    }
    if (argc >= 3 && juce::String(argv[1]) == "--demo-single") {
        OpenPSS480AudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc.prepareToPlay(48000.0, 512);
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        ed->setSize(OpenPSS480AudioProcessorEditor::kWidth, OpenPSS480AudioProcessorEditor::kHeight);
        OpenPSS480AudioProcessor::Telemetry hero{};
        hero.pgmLoaded = true;
        hero.waveLoaded = true;
        hero.voiceNumber = 0;
        hero.rhythmNumber = 0;
        hero.tempoBpm = 120;
        hero.stereoSymphonic = true;
        hero.activeFmVoices = 5;
        hero.meterL = 0.62f;
        hero.meterR = 0.58f;
        hero.modWheel = 0.28f;
        hero.latches[1] = static_cast<uint8_t>(kSegDigit[0] | 0x80);
        hero.latches[0] = kSegDigit[0];
        hero.latches[6] = kSegDigit[1];
        hero.latches[5] = kSegDigit[2];
        hero.latches[4] = kSegDigit[0];
        hero.latches[8] = 0x20;
        hero.latches[10] = 0x10;
        hero.latches[11] = 0x04;
        const int heroNotes[5] = { 48, 60, 64, 67, 71 };
        for (int i = 0; i < 5; ++i) {
            hero.activeKeys[heroNotes[i] - 36] = true;
            setMidiNoteFmVoice(hero.fmVoices[i], heroNotes[i], 0, 0, 1, 1, 27, 24, 7, 0.72f, 0.88f);
        }
        fillSynthScope(hero.scope, 3.0f, 1.35f, 2.0f, 0.4f);
        ed->panel().setPreviewTelemetry(hero, true);
        const bool ok = saveComponentPng(*ed, argv[2]);
        ed.reset();
        return ok ? 0 : 1;
    }
    if (argc >= 3 && juce::String(argv[1]) == "--dump-empty") {
        OpenPSS480AudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc.prepareToPlay(48000.0, 512);
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        ed->setSize(OpenPSS480AudioProcessorEditor::kWidth, OpenPSS480AudioProcessorEditor::kHeight);
        ed->refreshUiNow();
        const bool ok = saveComponentPng(*ed, argv[2]);
        ed.reset();
        return ok ? 0 : 1;
    }
    if (argc >= 5 && juce::String(argv[1]) == "--render-view") {
        const float zoom = std::clamp(float(std::atof(argv[3])), 0.5f, 2.0f);
        const int ov = std::atoi(argv[4]);
        OpenPSS480AudioProcessor proc;
        proc.setPlayConfigDetails(0, 2, 48000.0, 512);
        proc.prepareToPlay(48000.0, 512);
        if (proc.hasProgramRom()) {
            juce::AudioBuffer<float> b(2, 512);
            juce::MidiBuffer m;
            proc.selectVoiceByNumber(0);
            for (int i = 0; i < 16; ++i) proc.processBlock(b, m);
        }
        std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
            static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
        ed->setSize(juce::roundToInt(OpenPSS480AudioProcessorEditor::kWidth * zoom),
                    juce::roundToInt(OpenPSS480AudioProcessorEditor::kHeight * zoom));
        if (ov == 1) ed->setBrowserOverlayVisible(true);
        if (ov == 2) ed->setSettingsOverlayVisible(true);
        if (ov == 3) ed->setFmEditorOverlayVisible(true);
        ed->refreshUiNow();
        const bool ok = saveComponentPng(*ed, argv[2]);
        ed.reset();
        return ok ? 0 : 1;
    }

    OpenPSS480AudioProcessor proc;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);

    if (!proc.hasProgramRom()) {
        std::printf("ERROR: No PSS-480 ROM auto-discovered for screenshots! (Pass --demo-ui for ROM-less UI preview render)\n");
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
        pumpBlocks(7);
        proc.setPanelButton(row, col, false);
        pumpBlocks(12);
    };

    // Run the editor timer, which refreshes the panel and the toolbar.
    auto runEditorTimer = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil(100); };

    std::unique_ptr<OpenPSS480AudioProcessorEditor> ed(
        static_cast<OpenPSS480AudioProcessorEditor*>(proc.createEditor()));
    ed->setSize(OpenPSS480AudioProcessorEditor::kWidth, OpenPSS480AudioProcessorEditor::kHeight);

    // 1. Hero & Preview Shot: Voice 00 (Synth Brass) + Stereo Symphonic ON + live Cmaj9 chord
    proc.selectVoiceByNumber(0);
    pumpBlocks(10);
    pressBtn(6, 4);
    proc.setKeyboardNote(48, true);
    proc.setKeyboardNote(60, true);
    proc.setKeyboardNote(64, true);
    proc.setKeyboardNote(67, true);
    proc.setKeyboardNote(71, true);
    pumpBlocks(14);
    runEditorTimer();
    const bool ok1 = saveComponentPng(*ed, "docs/screenshots/pss480-hero.png")
                  && saveComponentPng(*ed, "docs/screenshots/preview.png");

    // 2. Digital Synthesizer Edit Shot: Voice 73 (Classic Guitar) + F.B. LEVEL parameter (6.0x) + Vibrato + Sustain
    proc.setKeyboardNote(48, false);
    proc.setKeyboardNote(60, false);
    proc.setKeyboardNote(64, false);
    proc.setKeyboardNote(67, false);
    proc.setKeyboardNote(71, false);
    pumpBlocks(20);

    proc.selectVoiceByNumber(73);
    pumpBlocks(10);
    pressBtn(6, 0);
    pressBtn(6, 1);
    pressBtn(5, 4);
    proc.setKeyboardNote(53, true);
    proc.setKeyboardNote(65, true);
    proc.setKeyboardNote(69, true);
    proc.setKeyboardNote(72, true);
    pumpBlocks(12);
    runEditorTimer();
    const bool ok2 = saveComponentPng(*ed, "docs/screenshots/pss480-synth-edit.png");

    // 3. Rhythm & Demo Live Shot: Built-in 1988 Demo Song running with Tempo LED + RYP7 PCM drums
    proc.setKeyboardNote(53, false);
    proc.setKeyboardNote(65, false);
    proc.setKeyboardNote(69, false);
    proc.setKeyboardNote(72, false);
    pumpBlocks(10);

    pressBtn(7, 0);
    pressBtn(4, 6);
    pressBtn(1, 5);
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
    runEditorTimer();
    const bool ok3 = saveComponentPng(*ed, "docs/screenshots/pss480-rhythm-live.png");

    ed.reset();
    return (ok1 && ok2 && ok3) ? 0 : 1;
}
