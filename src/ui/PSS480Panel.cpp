#include "ui/PSS480Panel.h"
#include "BinaryData.h"
#include "hw/PSS480Catalog.h"

#include <algorithm>
#include <cmath>

namespace pss480ui {

namespace {

// Authentic 1988 PSS-480 "Music Station" Hardware Palette
const juce::Colour kAbsTop          (0xFF2B2E32);
const juce::Colour kAbsMid          (0xFF212427);
const juce::Colour kAbsBot          (0xFF181A1D);
const juce::Colour kHeaderTop       (0xFF1E2124);
const juce::Colour kHeaderBot       (0xFF131518);
const juce::Colour kSubPanelTop     (0xFF222529);
const juce::Colour kSubPanelBot     (0xFF1A1D20);
const juce::Colour kGlassTop        (0xFF0C0E10);
const juce::Colour kGlassBot        (0xFF050608);

const juce::Colour kSilkWhite       (0xFFECEFF2);
const juce::Colour kSilkSilver      (0xFFB5BBC2);
const juce::Colour kSilkMuted       (0xFF7D848D);
const juce::Colour kSilkRule        (0xFF565D66);

// Signature 1988 PSS-480 silkscreen & molded keycap accent colors
const juce::Colour kPssMint         (0xFF4ECBB8);
const juce::Colour kPssGold         (0xFFE6BA3C);
const juce::Colour kPssCoral        (0xFFE04264);
const juce::Colour kPssEmerald      (0xFF36D983);
const juce::Colour kLedRedCore      (0xFFFF2C1F);
const juce::Colour kLedRedHot       (0xFFFFA894);
const juce::Colour kLedRedDim       (0xFF2B1013);

// Shared layout rectangles across static chassis cache and dynamic renderers
constexpr float kHeaderH = 36.0f;
const juce::Rectangle<float> kLeftSpeakerRect   (14.0f,   44.0f, 200.0f, 350.0f);
const juce::Rectangle<float> kRightSpeakerRect  (1106.0f, 44.0f, 200.0f, 350.0f);
const juce::Rectangle<float> kGlassBezelRect    (226.0f,  44.0f, 868.0f, 206.0f);
const juce::Rectangle<float> kSubPanelRect      (226.0f, 256.0f, 868.0f, 138.0f);
const juce::Rectangle<float> kLowerDeckRect     (14.0f,  406.0f, 1292.0f, 106.0f);
constexpr float kBottomBayTopY = 519.0f;
constexpr float kBottomBayH    = 190.0f;
const juce::Rectangle<float> kWheelBayRect      (18.0f,  kBottomBayTopY, 128.0f,  kBottomBayH);
const juce::Rectangle<float> kKeyboardWellRect  (158.0f, kBottomBayTopY, 1146.0f, kBottomBayH);

inline juce::String pad2(int value) {
    return juce::String(value).paddedLeft('0', 2);
}

inline juce::String pad3(int value) {
    return juce::String(value).paddedLeft('0', 3);
}

inline bool isBlackMidiNote(int note) {
    const int n = note % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

inline int fmVoiceToMidiNote(const pss480::YM3420Fm::VoiceTelemetry& v) {
    if (!v.keyOn && v.carEnvLevel < 0.04f) return -1;
    if (v.fnum == 0) return -1;
    const double inc = static_cast<double>(static_cast<uint32_t>(v.fnum) << v.block);
    const double freq = inc * pss480::YM3420Fm::kSampleRateHz / static_cast<double>(1u << 23);
    if (freq < 30.0 || freq > 4500.0) return -1;
    const int midi = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(freq / 440.0)));
    return (midi >= 36 && midi <= 84) ? midi : -1;
}

inline char decode7SegChar(uint8_t seg) {
    switch (seg & 0x7F) {
    case 0x00: return ' ';
    case 0x3F: return '0';
    case 0x06: return '1';
    case 0x5B: return '2';
    case 0x4F: return '3';
    case 0x66: return '4';
    case 0x6D: return '5';
    case 0x7D: return '6';
    case 0x27: case 0x07: return '7';
    case 0x7F: return '8';
    case 0x6F: case 0x67: return '9';
    case 0x40: return '-';
    case 0x77: case 0x5F: return 'A';
    case 0x7C: return 'b';
    case 0x39: case 0x58: return 'C';
    case 0x5E: return 'd';
    case 0x79: case 0x7B: return 'E';
    case 0x71: return 'F';
    default:   return '?';
    }
}

inline const char* waveShortName(uint8_t w) {
    static constexpr const char* kWaves[4] = { "SIN", "SQS", "HLF", "SHF" };
    return kWaves[w & 3];
}

inline juce::String formatOpMul(uint8_t mul) {
    if (mul == 0) return "x0.5";
    return "x" + juce::String(static_cast<int>(mul));
}

// Active parameter selector code for ledLatchIdx == -6 (bit mask encodes which 7-seg param char lights this LED)
enum ParamLedId : uint8_t {
    kParamTempo = 0,
    kParamAttack,
    kParamDecay,
    kParamFreq,
    kParamFb,
    kParamModul,
    kParamLevel,
    kParamTransp,
    kParamTuning,
    kParamMidiMode,
    kParamTxCh
};

bool isParamLedActive(uint8_t latch6, bool pgmLoaded, uint8_t paramId) {
    if (!pgmLoaded) return false;
    const bool inParamEdit = (latch6 & 0x80) != 0;
    if (!inParamEdit) {
        return paramId == kParamTempo;
    }
    const char ch = decode7SegChar(latch6);
    switch (paramId) {
    case kParamAttack:   return ch == '0' || ch == '1';
    case kParamDecay:    return ch == '2' || ch == '3';
    case kParamFreq:     return ch == '4' || ch == '5';
    case kParamFb:       return ch == '6';
    case kParamModul:    return ch == '7';
    case kParamLevel:    return ch == '8';
    case kParamTransp:   return ch == '9';
    case kParamTuning:   return ch == 'A';
    case kParamMidiMode: return ch == 'C';
    case kParamTxCh:     return ch == 'E';
    default:             return false;
    }
}

void drawSectionRule(juce::Graphics& g, float x, float y, float w, juce::Colour col) {
    g.setColour(col.withAlpha(0.75f));
    g.fillRect(x, y, w, 1.5f);
}

juce::String resolveSynthParamLabel(uint8_t latch6) {
    const char ch = decode7SegChar(latch6);
    if (ch >= '0' && ch <= '8') return "SYNTH " + juce::String(pss480::kSynthParamNames[ch - '0']);
    switch (ch) {
    case '9': return "SYS 9: KEY TRANSPOSE";
    case 'A': return "SYS A: MASTER TUNING";
    case 'b': return "SYS b: MELODY VOLUME";
    case 'C': return "SYS C: MIDI MODE";
    case 'd': return "SYS d: RECEIVE CH FILTER";
    case 'E': return "SYS E: TRANSMIT CHANNEL";
    default:  return "DIGITAL SYNTH EDIT";
    }
}

void drawRoundJewelLed(juce::Graphics& g, float cx, float cy, float radius, bool on, juce::Colour col) {
    g.setColour(juce::Colour(0xFF08090B));
    g.fillEllipse(cx - radius - 1.3f, cy - radius - 1.3f, (radius + 1.3f) * 2.0f, (radius + 1.3f) * 2.0f);

    if (on) {
        g.setColour(col.withAlpha(0.36f));
        g.fillEllipse(cx - radius * 2.25f, cy - radius * 2.25f, radius * 4.5f, radius * 4.5f);
        g.setColour(col);
        g.fillEllipse(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.78f));
        g.fillEllipse(cx - radius * 0.45f, cy - radius * 0.55f, radius * 0.72f, radius * 0.72f);
        return;
    }

    juce::ColourGradient offGrad(juce::Colour(0xFF3A2426), cx - radius * 0.4f, cy - radius * 0.4f,
                                 juce::Colour(0xFF171012), cx + radius, cy + radius, false);
    g.setGradientFill(offGrad);
    g.fillEllipse(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
}

void drawStaticSpeakerLouvers(juce::Graphics& g, juce::Rectangle<float> r) {
    // Injection-molded ABS speaker wing with continuous recessed surround
    g.setColour(juce::Colour(0xFF0D0F11));
    g.fillRoundedRectangle(r.translated(0.0f, 1.5f), 5.0f);

    juce::ColourGradient frameGrad(juce::Colour(0xFF2D3136), r.getX(), r.getY(),
                                   juce::Colour(0xFF1C1F23), r.getX(), r.getBottom(), false);
    g.setGradientFill(frameGrad);
    g.fillRoundedRectangle(r, 5.0f);

    // Acoustic slot bay inset inside molded ABS bezel
    const auto bay = r.reduced(7.0f, 6.0f);
    g.setColour(juce::Colour(0xFF090B0D));
    g.fillRoundedRectangle(bay, 3.0f);

    // Circular metallic-graphite speaker driver cone & ribbed surround visible through the louver slots
    const auto coneC = bay.getCentre().translated(0.0f, -8.0f);
    const float coneR = bay.getWidth() * 0.46f;
    juce::ColourGradient coneGrad(juce::Colour(0xFF2B3036), coneC.x - coneR * 0.35f, coneC.y - coneR * 0.35f,
                                  juce::Colour(0xFF0A0C0E), coneC.x + coneR * 0.95f, coneC.y + coneR * 0.95f, true);
    g.setGradientFill(coneGrad);
    g.fillEllipse(coneC.x - coneR, coneC.y - coneR, coneR * 2.0f, coneR * 2.0f);

    g.setColour(juce::Colour(0xFF3A4047).withAlpha(0.72f));
    g.drawEllipse(coneC.x - coneR, coneC.y - coneR, coneR * 2.0f, coneR * 2.0f, 2.5f);
    g.setColour(juce::Colour(0xFF252A30).withAlpha(0.70f));
    g.drawEllipse(coneC.x - coneR * 0.74f, coneC.y - coneR * 0.74f, coneR * 1.48f, coneR * 1.48f, 1.5f);
    g.drawEllipse(coneC.x - coneR * 0.50f, coneC.y - coneR * 0.50f, coneR * 1.00f, coneR * 1.00f, 1.2f);

    // Center acoustic dust-cap dome catching overhead studio light
    const float domeR = coneR * 0.30f;
    juce::ColourGradient dome(juce::Colour(0xFF4F555E), coneC.x - domeR * 0.35f, coneC.y - domeR * 0.45f,
                              juce::Colour(0xFF131519), coneC.x + domeR * 0.8f, coneC.y + domeR * 0.8f, true);
    g.setGradientFill(dome);
    g.fillEllipse(coneC.x - domeR, coneC.y - domeR, domeR * 2.0f, domeR * 2.0f);

    // Horizontal molded ABS louver slats with rounded acoustic slot ends (authentic 1988 PSS-480 housing)
    g.saveState();
    g.reduceClipRegion(bay.toNearestInt());

    // Two rear vertical structural spines behind the slots
    for (int i = 1; i <= 2; ++i) {
        const float rx = bay.getX() + bay.getWidth() * (static_cast<float>(i) / 3.0f);
        g.setColour(juce::Colour(0xFF15181B).withAlpha(0.78f));
        g.fillRect(rx - 2.0f, bay.getY(), 4.0f, bay.getHeight());
    }

    constexpr int kLouvers = 19;
    const float pitch = bay.getHeight() / static_cast<float>(kLouvers);
    for (int i = 0; i < kLouvers; ++i) {
        const float y = bay.getY() + i * pitch;
        const float slotH = pitch * 0.43f;
        const float barY = y + slotH;
        const float barH = pitch - slotH;

        // Molded ABS slat body
        juce::ColourGradient barGrad(juce::Colour(0xFF33373D), bay.getX(), barY,
                                     juce::Colour(0xFF1D2024), bay.getX(), barY + barH, false);
        g.setGradientFill(barGrad);
        g.fillRect(bay.getX(), barY, bay.getWidth(), barH);

        // Crisp studio catchlight along top chamfer and dark underside shadow
        g.setColour(juce::Colours::white.withAlpha(0.13f));
        g.fillRect(bay.getX(), barY, bay.getWidth(), 1.3f);
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.fillRect(bay.getX(), barY + barH - 1.2f, bay.getWidth(), 1.2f);
    }
    g.restoreState();

    // Inner recessed bevel shadow framing the slotted grille
    g.setColour(juce::Colours::black.withAlpha(0.50f));
    g.drawRoundedRectangle(bay, 3.0f, 1.5f);
    g.setColour(juce::Colour(0xFF3E444C).withAlpha(0.60f));
    g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, 1.0f);
}

void drawHairlineDivider(juce::Graphics& g, float x, float yTop, float yBot) {
    g.setColour(kSilkRule.withAlpha(0.58f));
    g.fillRect(x, yTop, 1.0f, yBot - yTop);
}

} // namespace

void PSS480Panel::HardwareSliderLookAndFeel::drawLinearSlider(
    juce::Graphics& g, int x, int y, int width, int height,
    float sliderPos, float /*minPos*/, float /*maxPos*/,
    juce::Slider::SliderStyle, juce::Slider& slider) {

    const auto r = juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                          static_cast<float>(width), static_cast<float>(height));
    const float trackY = r.getY() + 16.5f;
    const float trackX = r.getX() + 10.0f;
    const float trackW = r.getWidth() - 20.0f;
    const auto accent = slider.findColour(juce::Slider::thumbColourId);

    // Authentic 1988 PSS-480 MIN 1 2 3 4 MAX printed scale above the horizontal slide slot
    static constexpr const char* kScaleLabels[6] = { "MIN", "1", "2", "3", "4", "MAX" };
    const juce::Font scaleFont = condensedFace_
                                     ? juce::Font(juce::FontOptions(condensedFace_).withHeight(7.0f))
                                     : juce::Font(juce::FontOptions(7.0f).withStyle("Bold"));
    g.setFont(scaleFont);
    for (int i = 0; i < 6; ++i) {
        const float tx = trackX + trackW * (static_cast<float>(i) / 5.0f);
        const bool endPt = (i == 0 || i == 5);
        g.setColour(endPt ? kSilkSilver.withAlpha(0.78f) : kSilkMuted.withAlpha(0.62f));
        if (i == 0) {
            g.drawText(kScaleLabels[i], static_cast<int>(r.getX()), static_cast<int>(r.getY()), 22, 8,
                       juce::Justification::centredLeft);
        } else if (i == 5) {
            g.drawText(kScaleLabels[i], static_cast<int>(r.getRight() - 22.0f), static_cast<int>(r.getY()), 22, 8,
                       juce::Justification::centredRight);
        } else {
            g.drawText(kScaleLabels[i], static_cast<int>(tx - 7.0f), static_cast<int>(r.getY()), 14, 8,
                       juce::Justification::centred);
        }
        g.fillRect(tx - 0.5f, trackY - 7.5f, 1.0f, endPt ? 3.2f : 2.2f);
    }

    // Recessed dark horizontal slider slot
    const juce::Rectangle<float> slot(trackX - 2.0f, trackY - 2.8f, trackW + 4.0f, 5.6f);
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRoundedRectangle(slot, 2.5f);
    g.setColour(juce::Colour(0xFF3A3F45));
    g.drawRoundedRectangle(slot, 2.5f, 0.8f);

    const float thumbX = std::clamp(sliderPos, trackX, trackX + trackW);
    if (thumbX > trackX + 1.0f) {
        g.setColour(accent.withAlpha(0.72f));
        g.fillRoundedRectangle(trackX, trackY - 1.2f, thumbX - trackX, 2.4f, 1.0f);
    }

    // Authentic 1988 PSS-480 grooved matte-black plastic horizontal slide thumb
    const juce::Rectangle<float> thumb(thumbX - 7.0f, trackY - 6.8f, 14.0f, 13.6f);
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.fillRoundedRectangle(thumb.translated(0.0f, 1.4f), 2.3f);

    juce::ColourGradient capGrad(juce::Colour(0xFF4B5159), thumb.getX(), thumb.getY(),
                                 juce::Colour(0xFF1F2226), thumb.getX(), thumb.getBottom(), false);
    g.setGradientFill(capGrad);
    g.fillRoundedRectangle(thumb, 2.3f);

    g.setColour(juce::Colour(0xFF626A73));
    g.drawRoundedRectangle(thumb, 2.3f, 0.85f);

    g.setColour(juce::Colour(0xFF141619));
    g.fillRect(thumb.getCentreX() - 3.8f, thumb.getY() + 2.2f, 1.2f, thumb.getHeight() - 4.4f);
    g.fillRect(thumb.getCentreX() + 2.6f, thumb.getY() + 2.2f, 1.2f, thumb.getHeight() - 4.4f);
    g.setColour(kSilkWhite);
    g.fillRect(thumb.getCentreX() - 0.8f, thumb.getY() + 1.8f, 1.6f, thumb.getHeight() - 3.6f);
}

void PSS480Panel::HardwareSliderLookAndFeel::drawToggleButton(
    juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool /*down*/) {

    const auto r = button.getLocalBounds().toFloat();
    const bool on = button.getToggleState();
    const float trackY = r.getY() + 14.5f;
    // Inline OFF [===|] ON layout prevents any label/thumb collision and mirrors the real PSS-480 POWER switch
    const float trackX = r.getX() + 26.0f;
    const float trackW = r.getWidth() - 48.0f;

    const juce::Font lblFont = condensedFace_
                                   ? juce::Font(juce::FontOptions(condensedFace_).withHeight(9.5f))
                                   : juce::Font(juce::FontOptions(9.0f).withStyle("Bold"));
    g.setFont(lblFont);
    g.setColour(on ? kSilkMuted : kSilkWhite);
    g.drawText("OFF", static_cast<int>(r.getX()), static_cast<int>(trackY - 6.0f), 23, 12, juce::Justification::centredRight);
    g.setColour(on ? kPssMint : kSilkMuted);
    g.drawText("ON", static_cast<int>(trackX + trackW + 3.0f), static_cast<int>(trackY - 6.0f), 19, 12, juce::Justification::centredLeft);

    const juce::Rectangle<float> slot(trackX, trackY - 4.0f, trackW, 8.0f);
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRoundedRectangle(slot, 3.0f);
    g.setColour(on ? kPssMint.withAlpha(0.55f) : juce::Colour(0xFF3A3F45));
    g.drawRoundedRectangle(slot, 3.0f, 0.9f);

    if (on) {
        g.setColour(kPssMint.withAlpha(0.32f));
        g.fillRoundedRectangle(slot.reduced(1.5f), 2.0f);
    }

    const float thumbW = trackW * 0.46f;
    const float thumbX = on ? (trackX + trackW - thumbW) : trackX;
    const juce::Rectangle<float> thumb(thumbX, trackY - 6.8f, thumbW, 13.6f);
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.fillRoundedRectangle(thumb.translated(0.0f, 1.4f), 2.5f);

    const juce::Colour topC = highlighted ? juce::Colour(0xFF565C63) : juce::Colour(0xFF474C52);
    juce::ColourGradient capGrad(topC, thumb.getX(), thumb.getY(),
                                 juce::Colour(0xFF1F2226), thumb.getX(), thumb.getBottom(), false);
    g.setGradientFill(capGrad);
    g.fillRoundedRectangle(thumb, 2.5f);
    g.setColour(on ? kPssMint.withAlpha(0.85f) : juce::Colour(0xFF5C626A));
    g.drawRoundedRectangle(thumb, 2.5f, 0.9f);

    const float cx = thumb.getCentreX();
    g.setColour(juce::Colour(0xFF141619));
    for (int i = -1; i <= 1; ++i) {
        g.fillRect(cx + i * 3.5f - 0.6f, thumb.getY() + 2.4f, 1.2f, thumb.getHeight() - 4.8f);
    }
}

PSS480Panel::PSS480Panel(OpenPSS480AudioProcessor& processor)
    : processor_(processor) {
    faceCondensed_ = juce::Typeface::createSystemTypefaceFor(
        BinaryData::ArchivoCondensedBold_ttf, BinaryData::ArchivoCondensedBold_ttfSize);
    faceSemiCondensed_ = juce::Typeface::createSystemTypefaceFor(
        BinaryData::ArchivoSemiCondensedBold_ttf, BinaryData::ArchivoSemiCondensedBold_ttfSize);
    faceLogo_ = juce::Typeface::createSystemTypefaceFor(
        BinaryData::MichromaRegular_ttf, BinaryData::MichromaRegular_ttfSize);
    sliderLaf_.setCondensedTypeface(faceCondensed_);

    setSize(kLogicalW, kLogicalH);
    setOpaque(true);

    auto setupSlider = [this](MenuClickGuard<juce::Slider>& s, const char* paramId,
                              juce::Colour accent, const juce::String& tip, double defVal) {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setDoubleClickReturnValue(true, defVal);
        s.onDoubleClickReset = [this, paramId] { processor_.midiCc().clearOverride(paramId); };
        s.setLookAndFeel(&sliderLaf_);
        s.setColour(juce::Slider::thumbColourId, accent);
        s.setTooltip(tip);
        s.setTitle(tip);
        s.addMouseListener(&controlListener_, false);
        s.onValueChange = [this, &s] {
            if (s.isMouseOverOrDragging())
                notifyControlHover(&s, true);
        };
        addAndMakeVisible(s);
    };

    setupSlider(masterSlider_, "masterGain", kPssCoral, "Master Output Volume", 0.95);
    setupSlider(fmSlider_, "fmMix", kPssMint, "YM3420 FM Synth Mix Level", 1.0);
    setupSlider(drumSlider_, "drumMix", kPssGold, "YM3419 RYP7 PCM Drum Mix Level", 1.0);

    lpfSwitch_.setButtonText("");
    lpfSwitch_.setLookAndFeel(&sliderLaf_);
    lpfSwitch_.setTooltip("Analog Output Low-Pass Reconstruction Filter (OFF / ON)");
    lpfSwitch_.setTitle("Analog Output LPF");
    lpfSwitch_.addMouseListener(&controlListener_, false);
    lpfSwitch_.onStateChange = [this] {
        if (lpfSwitch_.isMouseOverOrDragging())
            notifyControlHover(&lpfSwitch_, true);
    };
    addAndMakeVisible(lpfSwitch_);

    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "masterGain", masterSlider_);
    fmAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "fmMix", fmSlider_);
    drumAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "drumMix", drumSlider_);
    lpfAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor_.apvts, "analogFilter", lpfSwitch_);

    buildLayout();
    refreshTelemetry();
}

PSS480Panel::~PSS480Panel() {
    isDestroying_ = true;
    if (popupMenuOpen_) {
        popupMenuOpen_ = false;
        juce::PopupMenu::dismissAllActiveMenus();
    }
    fileChooser_.reset();
    if (portaHeld_) {
        portaHeld_ = false;
        processor_.setPanelButton(6, 3, false);
    }
    releaseActiveMouseInteractions();
    masterSlider_.removeMouseListener(&controlListener_);
    fmSlider_.removeMouseListener(&controlListener_);
    drumSlider_.removeMouseListener(&controlListener_);
    lpfSwitch_.removeMouseListener(&controlListener_);
    masterSlider_.setLookAndFeel(nullptr);
    fmSlider_.setLookAndFeel(nullptr);
    drumSlider_.setLookAndFeel(nullptr);
    lpfSwitch_.setLookAndFeel(nullptr);
}

juce::Font PSS480Panel::makeCondensedFont(float height) const {
    return juce::Font(juce::FontOptions(faceCondensed_).withHeight(height));
}

juce::Font PSS480Panel::makeSemiFont(float height) const {
    return juce::Font(juce::FontOptions(faceSemiCondensed_).withHeight(height));
}

juce::Font PSS480Panel::makeLogoFont(float height) const {
    return juce::Font(juce::FontOptions(faceLogo_).withHeight(height));
}

void PSS480Panel::setPreviewTelemetry(const OpenPSS480AudioProcessor::Telemetry& preview, bool enabled) {
    previewTelemetryActive_ = enabled;
    previewTelemetry_ = preview;
    if (enabled) {
        telemetry_ = preview;
        modWheelUi_ = preview.modWheel;
        smoothMeterL_ = preview.meterL;
        smoothMeterR_ = preview.meterR;
        for (int i = 0; i < 11; ++i) {
            drumGlow_[i] = ((preview.activeDrumMask & (1u << i)) != 0) ? 1.0f : 0.0f;
        }
    }
    repaint();
}

void PSS480Panel::buildChassisCache(float scale) {
    chassisScale_ = scale;
    chassisCache_ = juce::Image(juce::Image::ARGB, juce::roundToInt(kLogicalW * scale), juce::roundToInt(kLogicalH * scale), true);
    juce::Graphics g(chassisCache_);
    g.addTransform(juce::AffineTransform::scale(scale));

    // 1. Main 1988 matte charcoal-black molded ABS chassis body
    juce::ColourGradient bodyGrad(kAbsTop, 0.0f, kHeaderH, kAbsBot, 0.0f, static_cast<float>(kLogicalH), false);
    bodyGrad.addColour(0.55, kAbsMid);
    g.setGradientFill(bodyGrad);
    g.fillRect(0, 0, kLogicalW, kLogicalH);

    // Deterministic fine matte molded ABS texture grain
    {
        juce::Image::BitmapData bm(chassisCache_, juce::Image::BitmapData::readWrite);
        uint32_t rng = 0x50535334u;
        for (int y = static_cast<int>(kHeaderH * scale); y < chassisCache_.getHeight(); ++y) {
            auto* row = bm.getLinePointer(y);
            for (int x = 0; x < chassisCache_.getWidth(); ++x) {
                rng = rng * 1664525u + 1013904223u;
                const int delta = static_cast<int>((rng >> 29) & 0x07) - 3;
                uint8_t* px = row + x * bm.pixelStride;
                for (int c = 0; c < 3; ++c) {
                    px[c] = static_cast<uint8_t>(std::clamp(static_cast<int>(px[c]) + delta, 0, 255));
                }
            }
        }
    }

    // 2. Slim understated top VSTi Studio Utility Bar (y = 0..36)
    juce::ColourGradient hdrGrad(kHeaderTop, 0.0f, 0.0f, kHeaderBot, 0.0f, kHeaderH, false);
    g.setGradientFill(hdrGrad);
    g.fillRect(0.0f, 0.0f, static_cast<float>(kLogicalW), kHeaderH);

    g.setColour(juce::Colours::white.withAlpha(0.025f));
    for (int y = 2; y < static_cast<int>(kHeaderH); y += 2) {
        g.drawHorizontalLine(y, 0.0f, static_cast<float>(kLogicalW));
    }
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRect(0.0f, kHeaderH - 1.0f, static_cast<float>(kLogicalW), 1.5f);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.fillRect(0.0f, kHeaderH + 0.5f, static_cast<float>(kLogicalW), 1.0f);

    // Top bar signature 3-stripe PSS-480 emblem + wordmark
    g.setColour(kPssCoral);
    g.fillRoundedRectangle(14.0f, 9.0f, 3.5f, 18.0f, 1.5f);
    g.setColour(kPssGold);
    g.fillRoundedRectangle(19.0f, 12.0f, 3.5f, 15.0f, 1.5f);
    g.setColour(kPssMint);
    g.fillRoundedRectangle(24.0f, 15.0f, 3.5f, 12.0f, 1.5f);

    g.setFont(makeLogoFont(13.0f));
    g.setColour(kSilkWhite);
    g.drawText("OPENAM-PSS480", 34, 8, 172, 20, juce::Justification::centredLeft);

    g.setFont(makeCondensedFont(10.0f));
    g.setColour(kSilkMuted);
    g.drawText("YM3420 2-OP FM  |  YM3419 RYP7  |  65C02 1.375 MHz", 886, 10, 248, 16, juce::Justification::centredRight);

    // 3. Wide Horizontal Louvered Stereo Speaker Grilles
    drawStaticSpeakerLouvers(g, kLeftSpeakerRect);
    drawStaticSpeakerLouvers(g, kRightSpeakerRect);

    // 4. Center Recessed Console Well + Glossy Piano-Black Acrylic Window Frame
    const juce::Rectangle<float> centerCavity(222.0f, 41.0f, 876.0f, 356.0f);
    g.setColour(juce::Colour(0xFF101214));
    g.fillRoundedRectangle(centerCavity, 5.0f);
    g.setColour(juce::Colour(0xFF3A4047).withAlpha(0.55f));
    g.drawRoundedRectangle(centerCavity, 5.0f, 1.0f);

    juce::ColourGradient glassBezelGrad(juce::Colour(0xFF363B42), kGlassBezelRect.getX(), kGlassBezelRect.getY(),
                                        juce::Colour(0xFF141619), kGlassBezelRect.getX(), kGlassBezelRect.getBottom(), false);
    g.setGradientFill(glassBezelGrad);
    g.fillRoundedRectangle(kGlassBezelRect, 4.0f);

    // 5. Middle-Upper Tactile Sub-Panel (directly below glossy glass, flanked by speakers)
    juce::ColourGradient subGrad(kSubPanelTop, kSubPanelRect.getX(), kSubPanelRect.getY(),
                                 kSubPanelBot, kSubPanelRect.getX(), kSubPanelRect.getBottom(), false);
    g.setGradientFill(subGrad);
    g.fillRoundedRectangle(kSubPanelRect, 4.0f);
    g.setColour(juce::Colour(0xFF363B42));
    g.drawRoundedRectangle(kSubPanelRect, 4.0f, 0.9f);

    g.setFont(makeCondensedFont(11.0f));
    g.setColour(kSilkWhite);
    g.drawText("DIGITAL SYNTHESIZER",  236, 259, 210, 14, juce::Justification::centredLeft);
    g.drawText("PARAMETER / MIDI",     582, 259, 122, 14, juce::Justification::centredLeft);
    g.drawText("VOICE / STYLE SELECT", 716, 259, 152, 14, juce::Justification::centredLeft);
    g.drawText("EFFECT",               940, 259, 144, 14, juce::Justification::centredLeft);

    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kPssMint.withAlpha(0.88f));
    g.drawText("2-OP FM / 5 USER BANKS", 430, 260, 140, 12, juce::Justification::centredRight);

    // Signature 1988 PSS-480 color-coded silkscreen section rules
    drawSectionRule(g, 236.0f, 274.5f, 334.0f, kPssMint);
    drawSectionRule(g, 582.0f, 274.5f, 122.0f, kSilkSilver);
    drawSectionRule(g, 716.0f, 274.5f, 152.0f, kPssGold);
    drawSectionRule(g, 940.0f, 274.5f, 144.0f, kPssCoral);

    drawHairlineDivider(g, 575.0f, 262.0f, 388.0f);
    drawHairlineDivider(g, 709.0f, 262.0f, 388.0f);
    drawHairlineDivider(g, 932.0f, 262.0f, 388.0f);

    // 6. Signature PSS-480 Molded Step-Down Horizontal Chassis Seam (y = 398..405)
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRect(0.0f, 398.0f, static_cast<float>(kLogicalW), 3.5f);
    g.setColour(juce::Colour(0xFF3E444C).withAlpha(0.70f));
    g.fillRect(0.0f, 401.5f, static_cast<float>(kLogicalW), 1.5f);

    // 7. Full-Width Lower Control Deck (y = 406..512)
    juce::ColourGradient deckGrad(juce::Colour(0xFF23262A), 0.0f, kLowerDeckRect.getY(),
                                  juce::Colour(0xFF1A1D20), 0.0f, kLowerDeckRect.getBottom(), false);
    g.setGradientFill(deckGrad);
    g.fillRect(0.0f, kLowerDeckRect.getY(), static_cast<float>(kLogicalW), kLowerDeckRect.getHeight());

    g.setFont(makeCondensedFont(11.0f));
    g.setColour(kSilkWhite);
    g.drawText("OUTPUT / MIXER",      26,  410, 224, 14, juce::Justification::centredLeft);
    g.drawText("AUTO ACCOMPANIMENT",  268, 410, 284, 14, juce::Justification::centred);
    g.drawText("RHYTHM CONTROL",      568, 410, 366, 14, juce::Justification::centred);
    g.drawText("HARDWARE MONITOR",    950, 410, 228, 14, juce::Justification::centred);
    g.drawText("DEMONSTRATION",      1194, 410, 104, 14, juce::Justification::centred);

    drawSectionRule(g,   26.0f, 425.0f, 222.0f, kSilkSilver.withAlpha(0.75f));
    drawSectionRule(g,  268.0f, 425.0f, 284.0f, kPssMint);
    drawSectionRule(g,  568.0f, 425.0f, 366.0f, kPssGold);
    drawSectionRule(g,  950.0f, 425.0f, 228.0f, kSilkSilver.withAlpha(0.75f));
    drawSectionRule(g, 1194.0f, 425.0f, 104.0f, kPssGold);

    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kSilkSilver);
    g.drawText("ANALOG LPF", 26, 429, 106, 12, juce::Justification::centred);

    drawHairlineDivider(g, 259.0f, 413.0f, 502.0f);
    drawHairlineDivider(g, 559.0f, 413.0f, 502.0f);
    drawHairlineDivider(g, 941.0f, 413.0f, 502.0f);
    drawHairlineDivider(g, 1185.0f, 413.0f, 502.0f);

    // Subtle keybed separation shadow ledge (y = 512..518)
    g.setColour(juce::Colour(0xFF0C0E10));
    g.fillRect(0.0f, 512.0f, static_cast<float>(kLogicalW), 2.5f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.fillRect(0.0f, 514.5f, static_cast<float>(kLogicalW), 1.0f);

    // 8. Static Left Cheek Wheel Bay Frame & Silkscreen Calibration Graphics
    g.setColour(juce::Colour(0xFF0B0D0F));
    g.fillRoundedRectangle(kWheelBayRect.translated(0.0f, 1.2f), 5.0f);
    g.setColour(juce::Colour(0xFF171A1D));
    g.fillRoundedRectangle(kWheelBayRect, 5.0f);
    g.setColour(juce::Colour(0xFF353A42));
    g.drawRoundedRectangle(kWheelBayRect, 5.0f, 0.9f);

    g.setFont(makeCondensedFont(10.5f));
    g.setColour(kSilkWhite);
    g.drawText("MOD",   82, 524, 38, 13, juce::Justification::centred);

    // MOD wheel +/- endpoint labels (live tapered depth ramp is rendered dynamically in drawPitchModWheels)
    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kPssMint);
    g.drawText("+", 122, 538, 15, 11, juce::Justification::centred);
    g.setColour(kSilkMuted);
    g.drawText("-", 122, 677, 15, 11, juce::Justification::centred);

    // Outer chassis micro-chamfer highlight
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawRect(0.5f, 0.5f, static_cast<float>(kLogicalW - 1), static_cast<float>(kLogicalH - 1), 1.0f);
}

void PSS480Panel::buildLayout() {
    // Authentic horizontal recessed slide controls inside OUTPUT / MIXER
    lpfSwitch_.setBounds(26, 442, 106, 24);
    masterSlider_.setBounds(142, 441, 106, 25);
    fmSlider_.setBounds(26, 481, 106, 25);
    drumSlider_.setBounds(142, 481, 106, 25);

    modWheelRect_   = { 84.0f, 544.0f, 34.0f, 140.0f };

    voiceReadoutHitRect_  = { 240.0f, 55.0f, 272.0f, 38.0f };
    rhythmReadoutHitRect_ = { 240.0f, 93.0f, 272.0f, 23.0f };

    buildButtons();
    buildKeyboardGeometry();
}

void PSS480Panel::resized() {
    buildLayout();
}

void PSS480Panel::buildButtons() {
    buttons_.clear();

    auto addBtn = [&](float x, float y, float w, float h,
                      const juce::String& label, const juce::String& sub,
                      ButtonKind kind, CapStyle cap,
                      int row = -1, int col = -1,
                      int ledLatch = -1, uint8_t ledMask = 0,
                      bool momentary = false,
                      IconGlyph icon = IconGlyph::None,
                      bool labelAboveCap = false,
                      float capHeight = 0.0f,
                      bool blankCap = false) {
        TactileButton b;
        b.bounds = { x, y, w, h };
        if ((labelAboveCap || blankCap) && capHeight > 0.0f) {
            b.capRect = { x, y + h - capHeight, w, capHeight };
        }
        b.label = label;
        b.subLabel = sub;
        b.kind = kind;
        b.cap = cap;
        b.icon = icon;
        b.row = row;
        b.col = col;
        b.ledLatchIdx = ledLatch;
        b.ledBitMask = ledMask;
        b.momentaryHold = momentary;
        b.labelAboveCap = labelAboveCap;
        b.blankCap = blankCap;
        buttons_.push_back(b);
    };

    // --- Zone 0: Slim Top VSTi Studio Utility Bar (y = 6..30, h = 24) ---
    addBtn(456, 6, 78, 24, "LOAD ROM", "", ButtonKind::LoadRom,       CapStyle::HeaderDark);
    addBtn(540, 6, 80, 24, "VOICES",   "", ButtonKind::VoiceBrowser,  CapStyle::HeaderDark, -1, -1, -1, 0, false, IconGlyph::ChevronDown);
    addBtn(626, 6, 88, 24, "RHYTHMS",  "", ButtonKind::RhythmBrowser, CapStyle::HeaderDark, -1, -1, -1, 0, false, IconGlyph::ChevronDown);
    addBtn(720, 6, 84, 24, "AUDITION", "", ButtonKind::TestChord,     CapStyle::HeaderDark, -1, -1, -1, 0, false, IconGlyph::NoteChord);
    addBtn(810, 6, 60, 24, "RESET",    "", ButtonKind::ResetHw,       CapStyle::HeaderDark);

    // --- Zone 1A: Under-LED Iconic PSS-480 Slim Bar Row inside Glossy Glass (all 5 caps aligned y = 205..225) ---
    addBtn(532, 205, 52, 20, "DOWN", "", ButtonKind::KeyMatrix,      CapStyle::LightGrey, 10, 7, -1, 0, true,  IconGlyph::Minus);
    addBtn(589, 205, 30, 20, "RST",  "", ButtonKind::KeyMatrixReset, CapStyle::DarkBar);
    addBtn(624, 205, 52, 20, "UP",   "", ButtonKind::KeyMatrix,      CapStyle::LightGrey, 10, 6, -1, 0, true,  IconGlyph::Plus);

    // Authentic 1988 PSS-480 slim blank Mint-Teal (VOICE) & Warm-Gold (STYLE) bar caps directly below their glass LEDs
    addBtn(686, 183, 48, 42, "VOICE", "", ButtonKind::PanelMatrix, CapStyle::MintTeal, 4, 7, 1, 0x80, false, IconGlyph::None, false, 20.0f, true);
    addBtn(740, 183, 48, 42, "STYLE", "", ButtonKind::PanelMatrix, CapStyle::WarmGold, 4, 6, 0, 0x80, false, IconGlyph::None, false, 20.0f, true);

    // --- Zone 1B: Middle-Upper Tactile Sub-Panel (y = 256..394) ---
    // Authentic 1988 PSS-480 style: jewel LED + crisp white silkscreen legend printed on matte chassis ABOVE slim molded bar cap!
    {
        const float sx = 236.0f;
        const float gap = 5.0f;
        const float w6 = (334.0f - gap * 5.0f) / 6.0f; // 51.5 px
        const float r1y = 280.0f, r2y = 337.0f;
        const float h = 49.0f;
        const float capH = 16.0f;

        addBtn(sx + 0 * (w6 + gap), r1y, w6, h, "ATTACK",  "0 / 1", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 0, -6, kParamAttack,   false, IconGlyph::None, true, capH);
        addBtn(sx + 1 * (w6 + gap), r1y, w6, h, "DECAY",   "2 / 3", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 1, -6, kParamDecay,    false, IconGlyph::None, true, capH);
        addBtn(sx + 2 * (w6 + gap), r1y, w6, h, "FREQUENCY", "4 / 5", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 2, -6, kParamFreq, false, IconGlyph::None, true, capH);
        addBtn(sx + 3 * (w6 + gap), r1y, w6, h, "F.B. LEVEL", "6 FB", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 4, -6, kParamFb, false, IconGlyph::None, true, capH);
        addBtn(sx + 4 * (w6 + gap), r1y, w6, h, "MODUL.",  "7 DEP", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 5, -6, kParamModul,    false, IconGlyph::None, true, capH);
        addBtn(sx + 5 * (w6 + gap), r1y, w6, h, "LEVEL",   "8 OUT", ButtonKind::PanelMatrix, CapStyle::DarkBar, 5, 3, -6, kParamLevel,    false, IconGlyph::None, true, capH);

        for (int b = 0; b < 5; ++b) {
            addBtn(sx + b * (w6 + gap), r2y, w6, h,
                   "BANK " + juce::String(b + 1), "USER b" + juce::String(b + 1),
                   ButtonKind::UserBank, CapStyle::LightGrey, 4, b, -4, static_cast<uint8_t>(b), false, IconGlyph::None, true, capH);
        }
        addBtn(sx + 5 * (w6 + gap), r2y, w6, h, "STORE", "WRITE", ButtonKind::StoreArm, CapStyle::CoralRed, 4, 5, -3, 1, false, IconGlyph::None, true, capH);
    }

    // Col 2: PARAMETER / MIDI (x = 582..704, w = 122) — locked to exact Row 1 / Row 2 baselines
    {
        const float sx = 582.0f;
        const float gap = 4.0f;
        const float w3 = (122.0f - gap * 2.0f) / 3.0f;
        const float w2 = (122.0f - gap) / 2.0f;
        const float capH = 16.0f;

        addBtn(sx + 0 * (w3 + gap), 280.0f, w3, 49.0f, "TEMPO",  "BPM",   ButtonKind::PanelMatrix, CapStyle::DarkBar, 7, 0, -6, kParamTempo,  false, IconGlyph::None, true, capH);
        addBtn(sx + 1 * (w3 + gap), 280.0f, w3, 49.0f, "TRANSP", "SYS 9", ButtonKind::PanelMatrix, CapStyle::DarkBar, 7, 1, -6, kParamTransp, false, IconGlyph::None, true, capH);
        addBtn(sx + 2 * (w3 + gap), 280.0f, w3, 49.0f, "TUNING", "SYS A", ButtonKind::PanelMatrix, CapStyle::DarkBar, 7, 2, -6, kParamTuning, false, IconGlyph::None, true, capH);

        addBtn(sx,                  337.0f, w2, 49.0f, "MIDI MODE", "SYS C", ButtonKind::PanelMatrix, CapStyle::DarkBar, 7, 4, -6, kParamMidiMode, false, IconGlyph::None, true, capH);
        addBtn(sx + w2 + gap,       337.0f, w2, 49.0f, "TRANSMIT CH", "SYS E", ButtonKind::PanelMatrix, CapStyle::DarkBar, 7, 6, -6, kParamTxCh, false, IconGlyph::None, true, capH);
    }

    // Col 3: VOICE / STYLE SELECT Keypad + Quick Step Arrows (x = 716..926, w = 210)
    {
        addBtn(874.0f, 258.0f, 24.0f, 17.0f, "", "", ButtonKind::StepVoiceDown, CapStyle::DarkBar, -1, -1, -1, 0, false, IconGlyph::ArrowLeft);
        addBtn(902.0f, 258.0f, 24.0f, 17.0f, "", "", ButtonKind::StepVoiceUp,   CapStyle::DarkBar, -1, -1, -1, 0, false, IconGlyph::ArrowRight);

        const float sx = 716.0f;
        const float gap = 4.0f;
        const float wk = (210.0f - gap * 4.0f) / 5.0f;
        for (int d = 0; d < 5; ++d) {
            addBtn(sx + d * (wk + gap), 286.0f, wk, 44.0f, juce::String(d),     "", ButtonKind::PanelMatrix, CapStyle::KeypadDark, 0, d);
            addBtn(sx + d * (wk + gap), 339.0f, wk, 44.0f, juce::String(d + 5), "", ButtonKind::PanelMatrix, CapStyle::KeypadDark, 1, d);
        }
    }

    // Col 4: EFFECT (x = 940..1084, w = 144) — 3x2 authentic switches with side red jewel LEDs
    {
        const float sx = 940.0f;
        const float gapX = 6.0f;
        const float w2 = (144.0f - gapX) / 2.0f;
        const float h = 29.0f;

        addBtn(sx,              284.0f, w2, h, "VIBRATO",   "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 0, 10, 0x01);
        addBtn(sx + w2 + gapX,  284.0f, w2, h, "SUSTAIN",   "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 1, 10, 0x02);
        addBtn(sx,              319.0f, w2, h, "REVERB",    "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 2, 10, 0x04);
        addBtn(sx + w2 + gapX,  319.0f, w2, h, "PORTA",     "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 3, 10, 0x08);
        addBtn(sx,              354.0f, w2, h, "SYMPHONIC", "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 4, -2, 0x01);
        addBtn(sx + w2 + gapX,  354.0f, w2, h, "DUET",      "", ButtonKind::PanelMatrix, CapStyle::EffectSwitch, 6, 5, 10, 0x20);
    }

    // --- Zone 2: Full-Width Middle-Lower Control Deck (y = 406..512) ---
    // Authentic PSS-480 silkscreen legends + red jewel LEDs ABOVE sleek colored molded horizontal bar caps!
    {
        const float sx = 268.0f;
        const float gap = 7.0f;
        const float w4 = (284.0f - gap * 3.0f) / 4.0f; // 65.75 px
        const float by = 435.0f;
        const float bh = 63.0f;
        const float capH = 24.0f;

        addBtn(sx + 0 * (w4 + gap), by, w4, bh, "NORMAL",   "ABC OFF",  ButtonKind::PanelMatrix, CapStyle::LightGrey, 0, 5, 8,  0x20, false, IconGlyph::None, true, capH);
        addBtn(sx + 1 * (w4 + gap), by, w4, bh, "SINGLE",   "FINGER",   ButtonKind::PanelMatrix, CapStyle::LightGrey, 0, 6, 8,  0x40, false, IconGlyph::None, true, capH);
        addBtn(sx + 2 * (w4 + gap), by, w4, bh, "FINGERED", "CHORD",    ButtonKind::PanelMatrix, CapStyle::LightGrey, 0, 7, 8,  0x80, false, IconGlyph::None, true, capH);
        addBtn(sx + 3 * (w4 + gap), by, w4, bh, "SYNC BREAK", "ON / OFF", ButtonKind::PanelMatrix, CapStyle::LightGrey, 7, 7, 11, 0x04, false, IconGlyph::None, true, capH);
    }

    // RHYTHM CONTROL (Signature PSS-480 Coral-Red, Light-Grey, Golden-Yellow molded bar caps)
    {
        const float sx = 568.0f;
        const float gap = 7.0f;
        const float w5 = (366.0f - gap * 4.0f) / 5.0f; // 67.6 px
        const float by = 435.0f;
        const float bh = 63.0f;
        const float capH = 24.0f;

        addBtn(sx + 0 * (w5 + gap), by, w5, bh, "START / STOP", "",      ButtonKind::PanelMatrix, CapStyle::CoralRed,  8, 0, -5, 1, false, IconGlyph::None, true, capH);
        addBtn(sx + 1 * (w5 + gap), by, w5, bh, "SYNC START",   "ENDING",ButtonKind::PanelMatrix, CapStyle::LightGrey, 8, 1, -1, 0, false, IconGlyph::None, true, capH);
        addBtn(sx + 2 * (w5 + gap), by, w5, bh, "INTRO/FILL",   "1",     ButtonKind::PanelMatrix, CapStyle::WarmGold,  8, 2, -1, 0, false, IconGlyph::None, true, capH);
        addBtn(sx + 3 * (w5 + gap), by, w5, bh, "INTRO/FILL",   "2",     ButtonKind::PanelMatrix, CapStyle::WarmGold,  8, 3, -1, 0, false, IconGlyph::None, true, capH);
        addBtn(sx + 4 * (w5 + gap), by, w5, bh, "INTRO/FILL",   "3",     ButtonKind::PanelMatrix, CapStyle::WarmGold,  8, 4, -1, 0, false, IconGlyph::None, true, capH);
    }

    // DEMONSTRATION (Far Right golden-yellow bar cap matching physical PSS-480!)
    addBtn(1198.0f, 435.0f, 96.0f, 63.0f, "DEMO SONG", "START / STOP", ButtonKind::PanelMatrix, CapStyle::WarmGold, 1, 5, -7, 1, false, IconGlyph::None, true, 24.0f);
}

void PSS480Panel::buildKeyboardGeometry() {
    whiteKeys_.clear();
    blackKeys_.clear();

    keyboardWellRect_ = kKeyboardWellRect;
    const float keyX0 = 162.0f;
    const float keyY0 = 548.0f;
    const float totalW = 1138.0f;
    const float whiteH = 154.0f;
    const float blackH = 94.0f;

    // 49 keys: MIDI 36 (C2) .. MIDI 84 (C6) -> 29 white keys, 20 black keys
    constexpr int kWhiteCount = 29;
    const float whiteW = totalW / static_cast<float>(kWhiteCount);
    const float blackW = whiteW * 0.61f;

    int whiteIdx = 0;
    for (int note = 36; note <= 84; ++note) {
        if (!isBlackMidiNote(note)) {
            KeyRect k;
            k.midiNote = note;
            k.isBlack = false;
            k.rect = { keyX0 + whiteIdx * whiteW, keyY0, whiteW - 1.2f, whiteH };
            whiteKeys_.push_back(k);
            ++whiteIdx;
        }
    }

    whiteIdx = 0;
    for (int note = 36; note <= 84; ++note) {
        if (!isBlackMidiNote(note)) {
            ++whiteIdx;
            continue;
        }
        const int pc = note % 12;
        float offsetFactor = 0.0f;
        if (pc == 1 || pc == 6) offsetFactor = -0.07f;
        if (pc == 3 || pc == 10) offsetFactor = 0.07f;

        const float cx = keyX0 + static_cast<float>(whiteIdx) * whiteW + offsetFactor * whiteW;
        KeyRect k;
        k.midiNote = note;
        k.isBlack = true;
        k.rect = { cx - blackW * 0.5f, keyY0, blackW, blackH };
        blackKeys_.push_back(k);
    }
}

void PSS480Panel::refreshTelemetry() {
    if (previewTelemetryActive_) {
        telemetry_ = previewTelemetry_;
        modWheelUi_ = telemetry_.modWheel;
        smoothMeterL_ = telemetry_.meterL;
        smoothMeterR_ = telemetry_.meterR;
        for (int i = 0; i < 11; ++i) {
            drumGlow_[i] = ((telemetry_.activeDrumMask & (1u << i)) != 0) ? 1.0f : 0.0f;
        }
        repaint();
        return;
    }

    const auto next = processor_.getTelemetry();
    ++animFrame_;

    const float nextMod = (activeWheel_ != ActiveWheel::Mod) ? next.modWheel : modWheelUi_;
    float nextMeterL = std::max(next.meterL, smoothMeterL_ * 0.84f);
    float nextMeterR = std::max(next.meterR, smoothMeterR_ * 0.84f);
    if (nextMeterL < 0.001f) nextMeterL = 0.0f;
    if (nextMeterR < 0.001f) nextMeterR = 0.0f;

    bool drumChanged = false;
    for (int i = 0; i < 11; ++i) {
        const float prev = drumGlow_[i];
        if ((next.activeDrumMask & (1u << i)) != 0) {
            drumGlow_[i] = 1.0f;
            if (std::abs(drumGlow_[i] - prev) > 0.005f) drumChanged = true;
            continue;
        }
        drumGlow_[i] *= 0.80f;
        if (drumGlow_[i] < 0.01f) drumGlow_[i] = 0.0f;
        if (std::abs(drumGlow_[i] - prev) > 0.005f)
            drumChanged = true;
    }

    bool uiAnimChanged = false;
    if (storeArmed_) {
        if (--storeArmTicks_ <= 0)
            storeArmed_ = false;
        uiAnimChanged = true;
    }
    if (toastTicks_ > 0) {
        --toastTicks_;
        if (toastTicks_ <= 20)
            uiAnimChanged = true;
    }

    const bool hasAudioNow = next.activeFmVoices > 0
                          || next.activeDrumMask != 0
                          || nextMeterL > 0.002f
                          || nextMeterR > 0.002f;
    const bool meterChanged = std::abs(nextMeterL - smoothMeterL_) > 0.004f
                           || std::abs(nextMeterR - smoothMeterR_) > 0.004f
                           || (nextMeterL == 0.0f && smoothMeterL_ != 0.0f)
                           || (nextMeterR == 0.0f && smoothMeterR_ != 0.0f);

    bool mixerCcChanged = false;
    auto syncSliderCc = [&](juce::Slider& sl, const char* id) {
        if (sl.isMouseButtonDown()) return;
        const float eff = processor_.midiCc().valueFor(id);
        if (std::abs(static_cast<float>(sl.getValue()) - eff) > 0.002f) {
            sl.setValue(eff, juce::dontSendNotification);
            mixerCcChanged = true;
        }
    };
    syncSliderCc(masterSlider_, "masterGain");
    syncSliderCc(fmSlider_, "fmMix");
    syncSliderCc(drumSlider_, "drumMix");
    const bool effLpf = processor_.midiCc().valueFor("analogFilter") >= 0.5f;
    if (!lpfSwitch_.isMouseButtonDown() && lpfSwitch_.getToggleState() != effLpf) {
        lpfSwitch_.setToggleState(effLpf, juce::dontSendNotification);
        mixerCcChanged = true;
    }

    const bool changed = !hasPaintedTelemetry_
                      || mixerCcChanged
                      || uiAnimChanged
                      || drumChanged
                      || meterChanged
                      || hasAudioNow
                      || prevHadAudio_
                      || next.pgmLoaded != telemetry_.pgmLoaded
                      || next.waveLoaded != telemetry_.waveLoaded
                      || next.latches != telemetry_.latches
                      || next.voiceNumber != telemetry_.voiceNumber
                      || next.rhythmNumber != telemetry_.rhythmNumber
                      || next.tempoBpm != telemetry_.tempoBpm
                      || next.synthParam != telemetry_.synthParam
                      || next.rhythmPlaying != telemetry_.rhythmPlaying
                      || next.stereoSymphonic != telemetry_.stereoSymphonic
                      || next.activeFmVoices != telemetry_.activeFmVoices
                      || next.activeKeys != telemetry_.activeKeys
                      || std::abs(nextMod - modWheelUi_) > 0.002f;

    telemetry_ = next;
    modWheelUi_ = nextMod;
    smoothMeterL_ = nextMeterL;
    smoothMeterR_ = nextMeterR;
    prevHadAudio_ = hasAudioNow;
    hasPaintedTelemetry_ = true;

    if (changed)
        repaint();
}

void PSS480Panel::showStatusToast(const juce::String& message, bool isError) {
    toastText_ = message;
    toastIsError_ = isError;
    toastTicks_ = 110;
    repaint();
}

bool PSS480Panel::isButtonLedLit(const TactileButton& b) const {
    if (b.ledLatchIdx >= 0 && b.ledLatchIdx < 12) {
        return (telemetry_.latches[b.ledLatchIdx] & b.ledBitMask) != 0;
    }
    if (b.ledLatchIdx == -2) {
        return telemetry_.stereoSymphonic || ((telemetry_.latches[10] & 0x10) != 0);
    }
    if (b.ledLatchIdx == -3) {
        return storeArmed_ && ((animFrame_ / 6) % 2 == 0);
    }
    if (b.ledLatchIdx == -4) {
        return telemetry_.voiceNumber == (100 + static_cast<int>(b.ledBitMask));
    }
    if (b.ledLatchIdx == -5) {
        return telemetry_.rhythmPlaying;
    }
    if (b.ledLatchIdx == -6) {
        return isParamLedActive(telemetry_.latches[6], telemetry_.pgmLoaded, b.ledBitMask);
    }
    if (b.ledLatchIdx == -7) {
        return telemetry_.rhythmPlaying && telemetry_.rhythmNumber == 99;
    }
    return false;
}

int PSS480Panel::hitTestButton(juce::Point<float> p) const {
    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        if (buttons_[i].bounds.contains(p)) return i;
    }
    return -1;
}

int PSS480Panel::hitTestKey(juce::Point<float> p) const {
    if (!keyboardWellRect_.contains(p)) return -1;
    for (const auto& k : blackKeys_) {
        if (k.rect.contains(p)) return k.midiNote;
    }
    for (const auto& k : whiteKeys_) {
        if (k.rect.contains(p)) return k.midiNote;
    }
    return -1;
}

PSS480Panel::ActiveWheel PSS480Panel::hitTestWheel(juce::Point<float> p) const {
    if (modWheelRect_.expanded(3.0f).contains(p))   return ActiveWheel::Mod;
    return ActiveWheel::None;
}

void PSS480Panel::releaseActiveMouseInteractions() {
    activeWheel_ = ActiveWheel::None;

    if (pressedBtnIdx_ >= 0) {
        handleButtonUp(pressedBtnIdx_);
        pressedBtnIdx_ = -1;
    }

    if (mouseHeldMidiNote_ >= 36) {
        processor_.setKeyboardNote(mouseHeldMidiNote_, false);
        mouseHeldMidiNote_ = -1;
    }
    keyDragActive_ = false;
}

void PSS480Panel::setPortamentoHeld(bool held) {
    if (portaHeld_ == held)
        return;
    portaHeld_ = held;
    processor_.setPanelButton(6, 3, held);
    if (!isDestroying_) {
        showStatusToast(held
            ? "PORTAMENTO HELD - Use VALUE -/+ to set speed (click PORTA to release)"
            : "Portamento hold released");
        updateHoverReadout();
        repaint();
    }
}

void PSS480Panel::releasePerformanceInputs() {
    setPortamentoHeld(false);
    releaseActiveMouseInteractions();
}

void PSS480Panel::updateHoverReadout() {
    if (!onHoverInfo)
        return;
    if (activeWheel_ == ActiveWheel::Mod || hoveredWheel_ == ActiveWheel::Mod) {
        auto& cc = processor_.midiCc();
        onHoverInfo("Modulation Wheel", cc.formattedValueFor("modWheel"),
                    cc.assignment("modWheel"), cc.isLocked("modWheel"), cc.isLearning("modWheel"),
                    "Vibrato modulation depth (CC 1; double-click to zero, right-click for Lock / CC / Value)");
        return;
    }
    if (hoveredBtnIdx_ >= 0 && hoveredBtnIdx_ < static_cast<int>(buttons_.size())) {
        const auto& b = buttons_[hoveredBtnIdx_];
        const bool isPorta = (b.row == 6 && b.col == 3);
        juce::String title = b.label;
        if (title.isEmpty())
            title = (b.kind == ButtonKind::StepVoiceDown) ? "Previous Voice / Style" : "Next Voice / Style";
        else if (b.subLabel.isNotEmpty() && b.label == "INTRO/FILL")
            title += " " + b.subLabel;

        juce::String state;
        if (isPorta && portaHeld_) state = "HELD";
        else if (b.kind == ButtonKind::StoreArm && storeArmed_) state = "ARMED";
        else if (b.ledLatchIdx != -1) state = isButtonLedLit(b) ? "ON" : "OFF";

        juce::String desc = "Front-panel control";
        if (isPorta)
            desc = "Toggle portamento; Shift-click or right-click to hold while pressing VALUE -/+ for speed";
        else if (b.label == "INTRO/FILL")
            desc = "Trigger intro or fill-in; hold button down to repeat fill-in continuously";
        else if (b.kind == ButtonKind::KeyMatrix)
            desc = "Step active parameter, tempo, or held PORTAMENTO speed (hold to scroll)";
        else if (b.kind == ButtonKind::KeyMatrixReset)
            desc = "Reset active parameter, tempo, or held PORTAMENTO speed to default";
        else if (b.kind == ButtonKind::StoreArm)
            desc = "Arm memory write, then click BANK 1-5 to store edited 2-op FM voice";
        else if (b.kind == ButtonKind::UserBank)
            desc = storeArmed_ ? "Write armed FM voice into this user SRAM slot"
                               : "Recall custom 2-op FM voice from battery-backed user SRAM";
        else if (b.kind == ButtonKind::VoiceBrowser)
            desc = "Browse all 100 preset FM voices and 5 user synth banks";
        else if (b.kind == ButtonKind::RhythmBrowser)
            desc = "Browse all 100 preset rhythm styles";
        else if (b.kind == ButtonKind::LoadRom)
            desc = "Load PSS-480 / PSS-580 Program & Wave ROM (.zip, .bin, .rom) or SysEx (.syx)";
        else if (b.kind == ButtonKind::TestChord)
            desc = "Audition Cmaj9 reference chord";
        else if (b.kind == ButtonKind::ResetHw)
            desc = "Warm reboot (keep SRAM) or factory cold reset";
        else if (b.row == 5)
            desc = "Select YM3420 2-operator Digital Synthesizer edit parameter (" + b.subLabel + ")";
        else if (b.row == 7 && b.col != 7)
            desc = "Select system / MIDI parameter (" + b.subLabel + "), then use VALUE -/+";
        else if (b.cap == CapStyle::KeypadDark)
            desc = "Enter 2-digit Voice or Rhythm Style number (00-99)";
        onHoverInfo(title, state, -1, false, false, desc);
        return;
    }
    if (voiceReadoutHovered_) {
        onHoverInfo("Active Voice Display", pad2(std::clamp(telemetry_.voiceNumber, 0, 99)),
                    -1, false, false, telemetry_.pgmLoaded ? "Click to open 100-voice catalog" : "Click to load ROM");
        return;
    }
    if (rhythmReadoutHovered_) {
        onHoverInfo("Active Rhythm Display", pad2(std::clamp(telemetry_.rhythmNumber, 0, 99)),
                    -1, false, false, telemetry_.pgmLoaded ? "Click to open 100-rhythm catalog" : "Click to load ROM");
        return;
    }
    if (hoveredMidiNote_ >= 36 && hoveredMidiNote_ <= 84) {
        onHoverInfo("Keyboard", juce::MidiMessage::getMidiNoteName(hoveredMidiNote_, true, true, 4),
                    -1, false, false, hoveredMidiNote_ < 54 ? "Auto Accompaniment / Lower split key" : "Melody / Upper key");
        return;
    }
    onHoverInfo({}, {}, -1, false, false, {});
}

void PSS480Panel::mouseMove(const juce::MouseEvent& e) {
    const auto p = e.position;
    const int hb = hitTestButton(p);
    const ActiveWheel hw = (hb < 0) ? hitTestWheel(p) : ActiveWheel::None;
    const int hk = (hb < 0 && hw == ActiveWheel::None) ? hitTestKey(p) : -1;
    const bool inParamEdit = (telemetry_.latches[6] & 0x80) != 0;
    const bool vr = (hb < 0) && voiceReadoutHitRect_.contains(p);
    const bool rr = (hb < 0) && rhythmReadoutHitRect_.contains(p) && (!telemetry_.pgmLoaded || !inParamEdit);

    if (hb != hoveredBtnIdx_ || hk != hoveredMidiNote_ || hw != hoveredWheel_ ||
        vr != voiceReadoutHovered_ || rr != rhythmReadoutHovered_) {
        hoveredBtnIdx_ = hb;
        hoveredMidiNote_ = hk;
        hoveredWheel_ = hw;
        voiceReadoutHovered_ = vr;
        rhythmReadoutHovered_ = rr;
        if (hw != ActiveWheel::None) {
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        } else if (hb >= 0 || hk >= 0 || vr || rr) {
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        } else {
            setMouseCursor(juce::MouseCursor::NormalCursor);
        }
        updateHoverReadout();
        repaint();
    }
}

void PSS480Panel::mouseExit(const juce::MouseEvent&) {
    if (hoveredBtnIdx_ >= 0 || hoveredMidiNote_ >= 0 || hoveredWheel_ != ActiveWheel::None ||
        voiceReadoutHovered_ || rhythmReadoutHovered_) {
        hoveredBtnIdx_ = -1;
        hoveredMidiNote_ = -1;
        hoveredWheel_ = ActiveWheel::None;
        voiceReadoutHovered_ = false;
        rhythmReadoutHovered_ = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        updateHoverReadout();
        repaint();
    }
}

void PSS480Panel::mouseDown(const juce::MouseEvent& e) {
    const auto p = e.position;
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown()) {
        if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
            if (hitTestWheel(p) == ActiveWheel::Mod) {
                processor_.midiCc().showMenu("modWheel", *this, localAreaToGlobal(modWheelRect_.toNearestInt()));
                return;
            }
            const int bIdx = hitTestButton(p);
            if (bIdx >= 0 && buttons_[bIdx].row == 6 && buttons_[bIdx].col == 3) {
                setPortamentoHeld(!portaHeld_);
            }
        }
        return;
    }

    // Release any stale held wheel/button/key (e.g. if an async menu or OS dialog consumed a prior mouseUp).
    releaseActiveMouseInteractions();

    const ActiveWheel wheel = hitTestWheel(p);
    if (wheel != ActiveWheel::None) {
        activeWheel_ = wheel;
        wheelDragStartY_ = p.y;
        wheelDragStartVal_ = modWheelUi_;
        updateHoverReadout();
        repaint();
        return;
    }

    const int bIdx = hitTestButton(p);
    if (bIdx >= 0) {
        const auto& btn = buttons_[bIdx];
        if (btn.row == 6 && btn.col == 3) {
            if (portaHeld_) {
                setPortamentoHeld(false);
                return;
            }
            if (e.mods.isShiftDown()) {
                setPortamentoHeld(true);
                return;
            }
        }
        const auto kind = btn.kind;
        const bool opensAsyncModal = (kind == ButtonKind::LoadRom ||
                                      kind == ButtonKind::VoiceBrowser ||
                                      kind == ButtonKind::RhythmBrowser ||
                                      kind == ButtonKind::ResetHw);
        pressedBtnIdx_ = opensAsyncModal ? -1 : bIdx;
        handleButtonDown(bIdx);
        repaint();
        return;
    }

    if (!telemetry_.pgmLoaded && (voiceReadoutHitRect_.contains(p) || rhythmReadoutHitRect_.contains(p))) {
        openRomChooser();
        return;
    }
    if (voiceReadoutHitRect_.contains(p)) {
        openVoiceCatalogMenu(voiceReadoutHitRect_);
        return;
    }
    const bool inParamEdit = (telemetry_.latches[6] & 0x80) != 0;
    if (!inParamEdit && rhythmReadoutHitRect_.contains(p)) {
        openRhythmCatalogMenu(rhythmReadoutHitRect_);
        return;
    }

    const int note = hitTestKey(p);
    if (note >= 36 && note <= 84) {
        keyDragActive_ = true;
        mouseHeldMidiNote_ = note;
        processor_.setKeyboardNote(note, true);
        repaint();
    }
}

void PSS480Panel::mouseDrag(const juce::MouseEvent& e) {
    const float fineScale = e.mods.isShiftDown() ? 0.25f : 1.0f;
    if (activeWheel_ == ActiveWheel::Mod) {
        const float dy = (wheelDragStartY_ - e.position.y) * fineScale;
        const float travel = modWheelRect_.getHeight() * 0.85f;
        modWheelUi_ = std::clamp(wheelDragStartVal_ + dy / travel, 0.0f, 1.0f);
        processor_.setModWheel(modWheelUi_);
        updateHoverReadout();
        repaint();
        return;
    }
    if (!keyDragActive_) return;

    const int note = hitTestKey(e.position);
    if (note != mouseHeldMidiNote_) {
        if (mouseHeldMidiNote_ >= 36) {
            processor_.setKeyboardNote(mouseHeldMidiNote_, false);
        }
        mouseHeldMidiNote_ = note;
        if (mouseHeldMidiNote_ >= 36) {
            processor_.setKeyboardNote(mouseHeldMidiNote_, true);
        }
        repaint();
    }
}

void PSS480Panel::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    const bool hadActive = (activeWheel_ != ActiveWheel::None)
                        || (pressedBtnIdx_ >= 0)
                        || (mouseHeldMidiNote_ >= 36)
                        || keyDragActive_;
    if (!hadActive) return;

    releaseActiveMouseInteractions();
    repaint();
}

void PSS480Panel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    const ActiveWheel wheel = hitTestWheel(e.position);
    if (wheel == ActiveWheel::Mod) {
        modWheelUi_ = 0.0f;
        processor_.midiCc().clearOverride("modWheel");
        processor_.setModWheel(0.0f);
        updateHoverReadout();
        repaint();
    }
}

void PSS480Panel::setScrollWheelEnabled(bool enabled) {
    scrollWheelEnabled_ = enabled;
    masterSlider_.setScrollWheelEnabled(enabled);
    fmSlider_.setScrollWheelEnabled(enabled);
    drumSlider_.setScrollWheelEnabled(enabled);
}

void PSS480Panel::notifyControlHover(juce::Component* comp, bool entered) {
    if (!onHoverInfo) return;
    if (!entered) {
        onHoverInfo({}, {}, -1, false, false, {});
        return;
    }
    juce::String id, name, val, desc;
    if (comp == &masterSlider_) {
        id = "masterGain"; name = "Master Volume";
        val = juce::String(juce::roundToInt(masterSlider_.getValue() * 100.0)) + "%";
        desc = "Analog output gain before safety limiter";
    } else if (comp == &fmSlider_) {
        id = "fmMix"; name = "FM Synth Level";
        val = juce::String(juce::roundToInt(fmSlider_.getValue() * 100.0)) + "%";
        desc = "2x YM3420 24-voice 2-op FM synth mix level";
    } else if (comp == &drumSlider_) {
        id = "drumMix"; name = "RYP7 Drum Level";
        val = juce::String(juce::roundToInt(drumSlider_.getValue() * 100.0)) + "%";
        desc = "YM3419 RYP7 8-channel PCM drum rompler level";
    } else if (comp == &lpfSwitch_) {
        id = "analogFilter"; name = "Analog Output LPF";
        val = lpfSwitch_.getToggleState() ? "ON" : "OFF";
        desc = "15.5 kHz reconstruction op-amp RC filter";
    }
    if (id.isEmpty()) return;
    auto& cc = processor_.midiCc();
    onHoverInfo(name, val, cc.assignment(id), cc.isLocked(id), cc.isLearning(id), desc);
}

void PSS480Panel::openControlMenu(juce::Component* comp) {
    juce::String id;
    if (comp == &masterSlider_) id = "masterGain";
    else if (comp == &fmSlider_) id = "fmMix";
    else if (comp == &drumSlider_) id = "drumMix";
    else if (comp == &lpfSwitch_) id = "analogFilter";
    if (id.isNotEmpty() && comp != nullptr)
        processor_.midiCc().showMenu(id, *comp);
}

void PSS480Panel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_) return;
    const ActiveWheel target = hitTestWheel(e.position);
    // Only the MOD wheel responds to scroll-wheel adjustment.
    if (target == ActiveWheel::Mod) {
        modWheelUi_ = std::clamp(modWheelUi_ + wheel.deltaY * 0.25f, 0.0f, 1.0f);
        processor_.setModWheel(modWheelUi_);
        repaint();
    }
}

void PSS480Panel::handleButtonDown(int idx) {
    const auto& b = buttons_[idx];
    switch (b.kind) {
    case ButtonKind::PanelMatrix:
        processor_.setPanelButton(b.row, b.col, true);
        return;
    case ButtonKind::KeyMatrix:
        if (b.momentaryHold) {
            processor_.setKeyMatrixButton(b.row, b.col, true);
            return;
        }
        processor_.pressKeyMatrixPulse(b.row, b.col, 120);
        return;
    case ButtonKind::KeyMatrixReset:
        processor_.pressKeyMatrixPulse(10, 6, 95);
        processor_.pressKeyMatrixPulse(10, 7, 95);
        showStatusToast("Parameter reset to default");
        return;
    case ButtonKind::StoreArm:
        storeArmed_ = !storeArmed_;
        storeArmTicks_ = storeArmed_ ? 160 : 0;
        showStatusToast(storeArmed_ ? "STORE ARMED - Click BANK 1-5 to save current FM patch" : "Store cancelled");
        return;
    case ButtonKind::UserBank:
        if (storeArmed_) {
            processor_.triggerStoreToBank(b.col);
            storeArmed_ = false;
            pressedBtnIdx_ = -1;
            showStatusToast("Stored FM Synthesizer patch to User Bank " + juce::String(b.col + 1));
            return;
        }
        processor_.setPanelButton(b.row, b.col, true);
        return;
    case ButtonKind::VoiceBrowser:
        openVoiceCatalogMenu(b.bounds);
        return;
    case ButtonKind::RhythmBrowser:
        openRhythmCatalogMenu(b.bounds);
        return;
    case ButtonKind::StepVoiceUp:
        if ((telemetry_.latches[0] & 0x80) != 0) {
            processor_.selectRhythmByNumber((telemetry_.rhythmNumber + 1) % 100);
            return;
        }
        processor_.selectVoiceByNumber((telemetry_.voiceNumber >= 100) ? 0 : ((telemetry_.voiceNumber + 1) % 100));
        return;
    case ButtonKind::StepVoiceDown:
        if ((telemetry_.latches[0] & 0x80) != 0) {
            processor_.selectRhythmByNumber((telemetry_.rhythmNumber + 99) % 100);
            return;
        }
        processor_.selectVoiceByNumber((telemetry_.voiceNumber >= 100) ? 99 : ((telemetry_.voiceNumber + 99) % 100));
        return;
    case ButtonKind::LoadRom:
        openRomChooser();
        return;
    case ButtonKind::TestChord:
        processor_.sendTestChord();
        return;
    case ButtonKind::ResetHw:
        openResetMenu(b.bounds);
        return;
    }
}

void PSS480Panel::handleButtonUp(int idx) {
    if (idx < 0 || idx >= static_cast<int>(buttons_.size())) return;
    const auto& b = buttons_[idx];
    if (b.kind == ButtonKind::PanelMatrix || b.kind == ButtonKind::UserBank) {
        if (portaHeld_ && b.row == 6 && b.col == 3)
            return;
        processor_.setPanelButton(b.row, b.col, false);
        return;
    }
    if (b.kind == ButtonKind::KeyMatrix && b.momentaryHold) {
        processor_.setKeyMatrixButton(b.row, b.col, false);
    }
}

void PSS480Panel::openVoiceCatalogMenu(juce::Rectangle<float> anchorRect) {
    juce::PopupMenu menu;
    menu.addSectionHeader("PSS-480 - 100 FACTORY FM VOICES");

    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        const int base = grp * 10;
        for (int i = 0; i < 10; ++i) {
            const int v = base + i;
            sub.addItem(v + 1, pad2(v) + "  " + juce::String(pss480::kVoiceNames[v]), true, telemetry_.voiceNumber == v);
        }
        menu.addSubMenu(pad2(base) + " - " + pad2(base + 9) + "  (" + juce::String(pss480::kVoiceNames[base]) + " ...)", sub);
    }

    menu.addSeparator();
    for (int b = 0; b < 5; ++b) {
        menu.addItem(101 + b, "User Synth Bank " + juce::String(b + 1) + " (b" + juce::String(b + 1) + ")",
                     true, telemetry_.voiceNumber == 100 + b);
    }

    popupMenuOpen_ = true;
    juce::Component::SafePointer<PSS480Panel> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options()
                           .withTargetComponent(this)
                           .withTargetScreenArea(localAreaToGlobal(anchorRect.toNearestInt()))
                           .withDeletionCheck(*this),
                       [safeThis](int choice) {
        if (safeThis == nullptr || safeThis->isDestroying_) return;
        safeThis->popupMenuOpen_ = false;
        if (choice == 0) return;
        if (!safeThis->telemetry_.pgmLoaded) {
            safeThis->showStatusToast("Load a PSS-480 / PSS-580 ROM first", true);
            return;
        }
        if (choice >= 1 && choice <= 100) {
            const int v = choice - 1;
            safeThis->processor_.selectVoiceByNumber(v);
            if ((safeThis->telemetry_.latches[0] & 0x80) != 0) {
                safeThis->processor_.pressPanelButtonPulse(4, 7, 50);
            }
            safeThis->showStatusToast("Voice " + pad2(v) + ": " + juce::String(pss480::kVoiceNames[v]));
            return;
        }
        if (choice >= 101 && choice <= 105) {
            const int bank = choice - 101;
            safeThis->processor_.pressPanelButtonPulse(4, bank, 60);
            safeThis->showStatusToast("Recalled User Synth Bank " + juce::String(bank + 1));
        }
    });
}

void PSS480Panel::openRhythmCatalogMenu(juce::Rectangle<float> anchorRect) {
    juce::PopupMenu menu;
    menu.addSectionHeader("PSS-480 - 100 RHYTHM STYLES");

    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        const int base = grp * 10;
        for (int i = 0; i < 10; ++i) {
            const int r = base + i;
            sub.addItem(r + 1, pad2(r) + "  " + juce::String(pss480::kRhythmNames[r]), true, telemetry_.rhythmNumber == r);
        }
        menu.addSubMenu(pad2(base) + " - " + pad2(base + 9) + "  (" + juce::String(pss480::kRhythmNames[base]) + " ...)", sub);
    }

    popupMenuOpen_ = true;
    juce::Component::SafePointer<PSS480Panel> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options()
                           .withTargetComponent(this)
                           .withTargetScreenArea(localAreaToGlobal(anchorRect.toNearestInt()))
                           .withDeletionCheck(*this),
                       [safeThis](int choice) {
        if (safeThis == nullptr || safeThis->isDestroying_) return;
        safeThis->popupMenuOpen_ = false;
        if (choice == 0) return;
        if (!safeThis->telemetry_.pgmLoaded) {
            safeThis->showStatusToast("Load a PSS-480 / PSS-580 ROM first", true);
            return;
        }
        if (choice >= 1 && choice <= 100) {
            const int r = choice - 1;
            safeThis->processor_.selectRhythmByNumber(r);
            safeThis->showStatusToast("Rhythm " + pad2(r) + ": " + juce::String(pss480::kRhythmNames[r]));
        }
    });
}

void PSS480Panel::openRomChooser() {
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const auto downloads = home.getChildFile("Downloads");
    const auto startDir = downloads.isDirectory() ? downloads : home;
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select PSS-480 / PSS-580 ROM (.zip / .bin) or SysEx (.syx)",
        startDir,
        "*.zip;*.bin;*.rom;*.syx");

    auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    juce::Component::SafePointer<PSS480Panel> safeThis(this);
    fileChooser_->launchAsync(flags, [safeThis](const juce::FileChooser& fc) {
        if (safeThis == nullptr || safeThis->isDestroying_) return;
        const auto file = fc.getResult();
        if (!file.existsAsFile()) return;
        juce::String msg;
        const bool ok = safeThis->processor_.loadRomFile(file, msg);
        safeThis->showStatusToast(msg, !ok);
    });
}

void PSS480Panel::openResetMenu(juce::Rectangle<float> anchorRect) {
    juce::PopupMenu menu;
    menu.addItem(1, "Warm Reboot (Preserve 8 KB Battery SRAM)");
    menu.addItem(2, "Factory Cold Reset (Clear User Banks & SRAM)");
    popupMenuOpen_ = true;
    juce::Component::SafePointer<PSS480Panel> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options()
                           .withTargetComponent(this)
                           .withTargetScreenArea(localAreaToGlobal(anchorRect.toNearestInt()))
                           .withDeletionCheck(*this),
                       [safeThis](int choice) {
        if (safeThis == nullptr || safeThis->isDestroying_) return;
        safeThis->popupMenuOpen_ = false;
        if (choice == 1) {
            safeThis->portaHeld_ = false;
            safeThis->processor_.resetHardware(false);
            safeThis->showStatusToast("Warm reboot complete (CMOS SRAM preserved)");
            return;
        }
        if (choice == 2) {
            safeThis->portaHeld_ = false;
            safeThis->processor_.resetHardware(true);
            safeThis->showStatusToast("Factory cold reset complete");
        }
    });
}

void PSS480Panel::paint(juce::Graphics& g) {
    // A logical-size cache blurs its text above 1x.
    const float scale = std::max(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (scale != chassisScale_) buildChassisCache(scale);
    g.drawImageTransformed(chassisCache_, juce::AffineTransform::scale(1.0f / scale));

    drawTopHeaderDynamic(g);
    drawStereoMeters(g, { 1144.0f, 5.0f, 162.0f, 26.0f });

    drawSpeakerDynamic(g, kLeftSpeakerRect, smoothMeterL_);
    drawSpeakerDynamic(g, kRightSpeakerRect, smoothMeterR_);

    drawDisplayBay(g);
    drawMixerReadouts(g);
    drawHardwareStatusDeck(g, { 950.0f, 435.0f, 228.0f, 63.0f });

    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        drawTactileButton(g, buttons_[i], i == hoveredBtnIdx_, i == pressedBtnIdx_);
    }

    drawPitchModWheels(g);
    drawKeyboard(g);
}

void PSS480Panel::paintOverChildren(juce::Graphics& g) {
    if (toastTicks_ <= 0 || toastText_.isEmpty()) return;

    const float alpha = std::min(1.0f, toastTicks_ / 20.0f);
    const juce::Rectangle<float> r(400.0f, 226.0f, 520.0f, 24.0f);
    g.setColour(juce::Colour(0xEE0C0E10).withAlpha(alpha));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour((toastIsError_ ? kPssCoral : kPssMint).withAlpha(0.90f * alpha));
    g.drawRoundedRectangle(r, 5.0f, 1.1f);
    g.setFont(makeSemiFont(12.0f));
    g.setColour(kSilkWhite.withAlpha(alpha));
    g.drawText(toastText_, r.toNearestInt(), juce::Justification::centred);
}

void PSS480Panel::drawTopHeaderDynamic(juce::Graphics& g) const {
    const juce::Rectangle<float> pill(214.0f, 6.0f, 232.0f, 24.0f);
    g.setColour(juce::Colour(0xFF0D0F12));
    g.fillRoundedRectangle(pill, 4.0f);

    const bool bothOnline = telemetry_.pgmLoaded && telemetry_.waveLoaded;
    juce::Colour statusCol = kPssCoral;
    juce::String romStr = "NO ROM  |  DROP PSS-480 ZIP/BIN";
    if (bothOnline) {
        statusCol = kPssEmerald;
        romStr = "ROM OK  |  XE418C00 + XE402A0";
    } else if (telemetry_.pgmLoaded) {
        statusCol = kPssGold;
        romStr = "XE418C00 OK  (NO WAVE ROM)";
    }

    g.setColour(statusCol.withAlpha(0.40f));
    g.drawRoundedRectangle(pill, 4.0f, 0.9f);

    drawRoundJewelLed(g, pill.getX() + 13.0f, pill.getCentreY(), 3.2f, true, statusCol);

    g.setFont(makeCondensedFont(10.5f));
    g.setColour(bothOnline ? kSilkWhite : statusCol);
    g.drawText(romStr, pill.withTrimmedLeft(24.0f).withTrimmedRight(6.0f).toNearestInt(),
               juce::Justification::centredLeft);
}

void PSS480Panel::drawStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF333840));
    g.drawRoundedRectangle(r, 4.0f, 0.9f);

    auto drawBar = [&](float y, float lvl, const char* ch) {
        g.setFont(makeCondensedFont(9.0f));
        g.setColour(kSilkSilver);
        g.drawText(ch, static_cast<int>(r.getX() + 5.0f), static_cast<int>(y - 1.0f), 10, 10, juce::Justification::centredLeft);

        const float bx = r.getX() + 16.0f;
        const float bw = r.getWidth() - 22.0f;
        constexpr int kSegs = 18;
        const float sw = (bw - (kSegs - 1) * 1.4f) / static_cast<float>(kSegs);
        const float norm = std::clamp(lvl * 1.45f, 0.0f, 1.0f);
        const int lit = static_cast<int>(std::round(norm * kSegs));

        for (int i = 0; i < kSegs; ++i) {
            juce::Colour col = kPssMint;
            if (i >= 15) col = kPssCoral;
            else if (i >= 11) col = kPssGold;

            g.setColour(i < lit ? col : juce::Colour(0xFF1D2126));
            g.fillRoundedRectangle(bx + i * (sw + 1.4f), y + 0.8f, sw, 6.6f, 1.0f);
        }
    };

    drawBar(r.getY() + 3.5f,  smoothMeterL_, "L");
    drawBar(r.getY() + 14.0f, smoothMeterR_, "R");
}

void PSS480Panel::drawSpeakerDynamic(juce::Graphics& g, juce::Rectangle<float> r, float level) const {
    const float pulse = std::clamp(level * 1.15f, 0.0f, 1.0f);
    if (pulse < 0.04f) return;

    const auto bay = r.reduced(7.0f, 6.0f);
    const auto coneC = bay.getCentre().translated(0.0f, -8.0f);
    const float glowR = 64.0f + pulse * 14.0f;

    juce::ColourGradient glow(kPssMint.withAlpha(0.09f * pulse), coneC.x, coneC.y,
                              juce::Colours::transparentBlack, coneC.x + glowR, coneC.y, true);
    g.saveState();
    g.reduceClipRegion(bay.toNearestInt());
    g.setGradientFill(glow);
    g.fillEllipse(coneC.x - glowR, coneC.y - glowR, glowR * 2.0f, glowR * 2.0f);
    g.restoreState();
}

void PSS480Panel::drawMixerReadouts(juce::Graphics& g) const {
    auto drawPair = [&](int x, int y, const char* name, float val, juce::Colour accent) {
        const int pct = static_cast<int>(std::lround(val * 100.0f));
        g.setFont(makeCondensedFont(9.2f));
        g.setColour(kSilkSilver);
        g.drawText(name, x, y, 72, 11, juce::Justification::centredLeft);
        g.setColour(accent.withAlpha(0.88f));
        g.drawText(juce::String(pct) + "%", x + 70, y, 36, 11, juce::Justification::centredRight);
    };

    const float masterVal = processor_.midiCc().valueFor("masterGain");
    const float fmVal = processor_.midiCc().valueFor("fmMix");
    const float drumVal = processor_.midiCc().valueFor("drumMix");

    drawPair(142, 429, "MASTER VOL", masterVal, kPssCoral);
    drawPair(26,  469, "FM LEVEL",   fmVal,     kPssMint);
    drawPair(142, 469, "DRUM LEVEL", drumVal,   kPssGold);
}

void PSS480Panel::drawDisplayBay(juce::Graphics& g) const {
    const auto glass = kGlassBezelRect.reduced(4.0f);

    // Deep glossy piano-black acrylic fascia
    juce::ColourGradient glassGrad(kGlassTop, glass.getX(), glass.getY(),
                                   kGlassBot, glass.getX(), glass.getBottom(), false);
    g.setGradientFill(glassGrad);
    g.fillRoundedRectangle(glass, 3.0f);
    g.setColour(juce::Colour(0xFF282D33));
    g.drawRoundedRectangle(glass, 3.0f, 0.9f);

    // Signature 1988 PSS-480 top hairline color accent stripes inside glass (mint left = VOICE, gold right = STYLE)
    g.setColour(kPssMint.withAlpha(0.75f));
    g.fillRect(240.0f, glass.getY() + 2.0f, 272.0f, 1.8f);
    g.setColour(kPssGold.withAlpha(0.75f));
    g.fillRect(808.0f, glass.getY() + 2.0f, 272.0f, 1.8f);

    g.setColour(juce::Colours::white.withAlpha(0.07f));
    g.fillRect(519.0f, glass.getY() + 8.0f, 1.0f, glass.getHeight() - 16.0f);
    g.fillRect(801.0f, glass.getY() + 8.0f, 1.0f, glass.getHeight() - 16.0f);

    // ================= LEFT PANE: Active Voice/Rhythm Readout + Live 2-Op FM Schematic =================
    {
        const juce::Rectangle<float> patchBox(240.0f, 55.0f, 272.0f, 61.0f);
        g.setColour(juce::Colour(0xFF0E1215));
        g.fillRoundedRectangle(patchBox, 3.5f);
        const juce::Colour boxAccent = telemetry_.pgmLoaded ? kPssMint : kPssCoral;
        g.setColour((voiceReadoutHovered_ || rhythmReadoutHovered_) ? boxAccent.withAlpha(0.65f) : boxAccent.withAlpha(0.24f));
        g.drawRoundedRectangle(patchBox, 3.5f, 0.9f);

        const bool rhythmLed = (telemetry_.latches[0] & 0x80) != 0;
        const bool inParamEdit = (telemetry_.latches[6] & 0x80) != 0;
        const juce::String vName(pss480::getVoiceName(telemetry_.voiceNumber));
        const juce::String rName(pss480::getRhythmName(telemetry_.rhythmNumber));
        const juce::String vCode = (telemetry_.voiceNumber >= 100)
                                       ? ("b" + juce::String(telemetry_.voiceNumber - 99))
                                       : pad2(telemetry_.voiceNumber);

        g.setFont(makeCondensedFont(9.5f));
        g.setColour(telemetry_.pgmLoaded ? kPssMint.withAlpha(0.85f) : kPssCoral);
        g.drawText(telemetry_.pgmLoaded ? "ACTIVE VOICE" : "ROM REQUIRED", 248, 58, 100, 11, juce::Justification::centredLeft);

        const juce::Rectangle<float> bpmTag(452.0f, 58.0f, 53.0f, 13.0f);
        g.setColour(kPssGold.withAlpha(telemetry_.pgmLoaded ? 0.14f : 0.06f));
        g.fillRoundedRectangle(bpmTag, 2.5f);
        g.setColour(kPssGold.withAlpha(telemetry_.pgmLoaded ? 0.55f : 0.25f));
        g.drawRoundedRectangle(bpmTag, 2.5f, 0.7f);
        g.setFont(makeCondensedFont(9.5f));
        g.setColour(telemetry_.pgmLoaded ? kPssGold : kSilkMuted);
        g.drawText(telemetry_.pgmLoaded ? (pad3(telemetry_.tempoBpm) + " BPM") : "-- BPM",
                   bpmTag.toNearestInt(), juce::Justification::centred);

        auto drawMiniChevron = [&](float cx, float cy, juce::Colour col) {
            juce::Path chev;
            chev.startNewSubPath(cx - 3.0f, cy - 1.4f);
            chev.lineTo(cx, cy + 1.8f);
            chev.lineTo(cx + 3.0f, cy - 1.4f);
            g.setColour(col);
            g.strokePath(chev, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };

        g.setFont(makeSemiFont(17.5f));
        if (!telemetry_.pgmLoaded) {
            g.setColour(kPssCoral);
            g.drawText("NO ROM LOADED", 248, 70, 256, 21, juce::Justification::centredLeft, true);
            g.setColour(juce::Colours::white.withAlpha(0.08f));
            g.fillRect(248.0f, 93.0f, 256.0f, 1.0f);
            g.setFont(makeSemiFont(11.5f));
            g.setColour(kPssGold);
            g.drawText("Click LOAD ROM or drop PSS-480 .zip / .bin", 248, 96, 256, 17, juce::Justification::centredLeft, true);
        } else {
            g.setColour(rhythmLed ? kSilkSilver : kPssMint);
            g.drawText(vCode + "  " + vName, 248, 70, 240, 21, juce::Justification::centredLeft, true);
            drawMiniChevron(499.0f, 81.0f, voiceReadoutHovered_ ? kPssMint : kPssMint.withAlpha(0.45f));

            g.setColour(juce::Colours::white.withAlpha(0.08f));
            g.fillRect(248.0f, 93.0f, 256.0f, 1.0f);

            if (inParamEdit) {
                g.setFont(makeSemiFont(12.5f));
                g.setColour(kPssGold);
                g.drawText(resolveSynthParamLabel(telemetry_.latches[6]), 248, 96, 256, 17, juce::Justification::centredLeft, true);
            } else {
                g.setFont(makeSemiFont(13.0f));
                g.setColour(kPssGold);
                g.drawText("STYLE " + pad2(telemetry_.rhythmNumber) + "  " + rName, 248, 96, 240, 17, juce::Justification::centredLeft, true);
                drawMiniChevron(499.0f, 105.0f, rhythmReadoutHovered_ ? kPssGold : kPssGold.withAlpha(0.45f));
            }
        }

        drawFmSchematic(g, { 240.0f, 122.0f, 272.0f, 118.0f });
    }

    // ================= CENTER PANE: Iconic Branding + Red 7-Segment LEDs + Under-LED Bar Legends =================
    {
        // Stroked-bold mint-teal MUSIC STATION emblem matching the iconic 1988 PSS-480 glass graphic
        juce::GlyphArrangement ga;
        ga.addFittedText(makeLogoFont(17.0f), "MUSIC STATION", 528.0f, 51.0f, 264.0f, 22.0f,
                         juce::Justification::centred, 1);
        juce::Path logoPath;
        ga.createPath(logoPath);
        g.setColour(kPssMint.withAlpha(0.22f));
        g.strokePath(logoPath, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(juce::Colour(0xFF5AE2CE));
        g.fillPath(logoPath);
        g.strokePath(logoPath, juce::PathStrokeType(0.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setFont(makeSemiFont(13.5f));
        g.setColour(kSilkWhite);
        g.drawText("OPENAM   PSS-480", 528, 73, 264, 14, juce::Justification::centred);

        g.setFont(makeCondensedFont(8.2f));
        g.setColour(kSilkMuted);
        g.drawText("STEREO  /  2-OP FM SYNTHESIZER  /  PCM RHYTHM  /  MIDI", 528, 87, 264, 11, juce::Justification::centred);

        const bool voiceLed = (telemetry_.latches[1] & 0x80) != 0;
        const bool rhythmLed = (telemetry_.latches[0] & 0x80) != 0;

        g.setFont(makeCondensedFont(9.0f));
        g.setColour(kSilkSilver);
        g.drawText("TEMPO / PARAMETER & VALUE", 532, 100, 144, 11, juce::Justification::centred);
        g.drawText("VOICE / STYLE",             686, 100, 102, 11, juce::Justification::centred);

        // Left 3-digit GaAsP LED cavity with subtle ruby glass tint (L6, L5, L4; only L6 carries a hardware DP!)
        const juce::Rectangle<float> ledBoxL(532.0f, 113.0f, 144.0f, 64.0f);
        g.setColour(juce::Colour(0xFF0B0304));
        g.fillRoundedRectangle(ledBoxL, 3.0f);
        g.setColour(juce::Colour(0xFF38161B));
        g.drawRoundedRectangle(ledBoxL, 3.0f, 0.9f);
        drawSevenSegDigit(g, { 540.0f, 119.0f, 38.0f, 52.0f }, telemetry_.latches[6], true,  (telemetry_.latches[6] & 0x80) != 0);
        drawSevenSegDigit(g, { 585.0f, 119.0f, 38.0f, 52.0f }, telemetry_.latches[5], false, false);
        drawSevenSegDigit(g, { 630.0f, 119.0f, 38.0f, 52.0f }, telemetry_.latches[4], false, false);

        // Right 2-digit GaAsP LED cavity (L1, L0)
        const juce::Rectangle<float> ledBoxR(686.0f, 113.0f, 102.0f, 64.0f);
        g.setColour(juce::Colour(0xFF0B0304));
        g.fillRoundedRectangle(ledBoxR, 3.0f);
        g.setColour(juce::Colour(0xFF38161B));
        g.drawRoundedRectangle(ledBoxR, 3.0f, 0.9f);
        drawSevenSegDigit(g, { 696.0f, 119.0f, 38.0f, 52.0f }, telemetry_.latches[1], false, false);
        drawSevenSegDigit(g, { 740.0f, 119.0f, 38.0f, 52.0f }, telemetry_.latches[0], false, false);

        g.setFont(makeCondensedFont(9.5f));
        g.setColour(kSilkSilver);
        g.drawText("-    VALUE    +", 532, 184, 144, 12, juce::Justification::centred);

        drawRoundJewelLed(g, 693.0f, 191.0f, 2.7f, voiceLed, kLedRedCore);
        g.setColour(voiceLed ? kPssMint : kSilkSilver);
        g.drawText("VOICE", 700, 185, 36, 12, juce::Justification::centredLeft);

        drawRoundJewelLed(g, 747.0f, 191.0f, 2.7f, rhythmLed, kLedRedCore);
        g.setColour(rhythmLed ? kPssGold : kSilkSilver);
        g.drawText("STYLE", 754, 185, 36, 12, juce::Justification::centredLeft);
    }

    // ================= RIGHT PANE: Phosphor Mint-Teal Oscilloscope + RYP7 11-Drum Matrix =================
    drawOscilloscope(g, { 808.0f, 55.0f, 272.0f, 75.0f });
    drawRyp7Matrix(g, { 808.0f, 136.0f, 272.0f, 104.0f });

    // Smoked-acrylic diagonal studio reflection across upper glass
    g.saveState();
    g.reduceClipRegion(glass.toNearestInt());
    juce::Path sheen;
    sheen.startNewSubPath(glass.getX(), glass.getY());
    sheen.lineTo(glass.getRight(), glass.getY());
    sheen.lineTo(glass.getRight(), glass.getY() + 16.0f);
    sheen.lineTo(glass.getX(), glass.getY() + 58.0f);
    sheen.closeSubPath();
    juce::ColourGradient sheenGrad(juce::Colours::white.withAlpha(0.055f), glass.getX(), glass.getY(),
                                   juce::Colours::transparentWhite, glass.getX(), glass.getY() + 58.0f, false);
    g.setGradientFill(sheenGrad);
    g.fillPath(sheen);
    g.restoreState();
}

void PSS480Panel::drawSevenSegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool hasDp, bool showDp) const {
    g.saveState();
    const auto c = r.getCentre();
    const auto slant = juce::AffineTransform::translation(-c.x, -c.y)
                           .sheared(-0.085f, 0.0f)
                           .translated(c.x, c.y);
    g.addTransform(slant);

    const float x = r.getX() + 4.0f;
    const float y = r.getY() + 2.5f;
    const float w = r.getWidth() - 11.0f;
    const float h = r.getHeight() - 5.0f;
    const float midY = y + h * 0.5f;
    const float t = 4.8f;
    const float gap = 1.5f;

    auto drawSeg = [&](const juce::Path& path, bool on) {
        if (on) {
            g.setColour(kLedRedCore.withAlpha(0.16f));
            g.strokePath(path, juce::PathStrokeType(6.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(kLedRedCore.withAlpha(0.36f));
            g.strokePath(path, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(kLedRedCore);
            g.fillPath(path);
            g.setColour(kLedRedHot.withAlpha(0.60f));
            g.strokePath(path, juce::PathStrokeType(1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            return;
        }
        g.setColour(kLedRedDim);
        g.fillPath(path);
    };

    auto hSeg = [&](float sx, float sy, float sw) {
        juce::Path p;
        const float ht = t * 0.5f;
        p.startNewSubPath(sx + ht, sy - ht);
        p.lineTo(sx + sw - ht, sy - ht);
        p.lineTo(sx + sw, sy);
        p.lineTo(sx + sw - ht, sy + ht);
        p.lineTo(sx + ht, sy + ht);
        p.lineTo(sx, sy);
        p.closeSubPath();
        return p;
    };

    auto vSeg = [&](float sx, float sy, float sh) {
        juce::Path p;
        const float ht = t * 0.5f;
        p.startNewSubPath(sx, sy);
        p.lineTo(sx + ht, sy + ht);
        p.lineTo(sx + ht, sy + sh - ht);
        p.lineTo(sx, sy + sh);
        p.lineTo(sx - ht, sy + sh - ht);
        p.lineTo(sx - ht, sy + ht);
        p.closeSubPath();
        return p;
    };

    const float halfH = h * 0.5f;
    drawSeg(hSeg(x + gap, y + t * 0.5f, w - 2.0f * gap),            (segMask & 0x01) != 0);
    drawSeg(vSeg(x + w - t * 0.5f, y + gap, halfH - 2.0f * gap),    (segMask & 0x02) != 0);
    drawSeg(vSeg(x + w - t * 0.5f, midY + gap, halfH - 2.0f * gap), (segMask & 0x04) != 0);
    drawSeg(hSeg(x + gap, y + h - t * 0.5f, w - 2.0f * gap),        (segMask & 0x08) != 0);
    drawSeg(vSeg(x + t * 0.5f, midY + gap, halfH - 2.0f * gap),     (segMask & 0x10) != 0);
    drawSeg(vSeg(x + t * 0.5f, y + gap, halfH - 2.0f * gap),        (segMask & 0x20) != 0);
    drawSeg(hSeg(x + gap, midY, w - 2.0f * gap),                    (segMask & 0x40) != 0);

    g.restoreState();

    if (!hasDp) return;

    const float dpX = r.getRight() - 4.0f;
    const float dpY = r.getBottom() - 7.5f;
    if (showDp) {
        g.setColour(kLedRedCore.withAlpha(0.38f));
        g.fillEllipse(dpX - 3.0f, dpY - 3.0f, 11.5f, 11.5f);
        g.setColour(kLedRedCore);
        g.fillEllipse(dpX, dpY, 5.5f, 5.5f);
        g.setColour(kLedRedHot);
        g.fillEllipse(dpX + 1.3f, dpY + 1.3f, 2.4f, 2.4f);
        return;
    }
    g.setColour(kLedRedDim);
    g.fillEllipse(dpX, dpY, 5.5f, 5.5f);
}

void PSS480Panel::drawMiniWaveIcon(juce::Graphics& g, juce::Rectangle<float> r, uint8_t waveIdx, juce::Colour col) const {
    g.setColour(juce::Colour(0xFF07090B));
    g.fillRoundedRectangle(r, 2.0f);
    g.setColour(col.withAlpha(0.22f));
    g.drawHorizontalLine(static_cast<int>(r.getCentreY()), r.getX() + 2.0f, r.getRight() - 2.0f);

    juce::Path p;
    constexpr int kSteps = 28;
    const float midY = r.getCentreY();
    const float amp = r.getHeight() * 0.36f;
    for (int i = 0; i <= kSteps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kSteps);
        const float ph = u * juce::MathConstants<float>::twoPi;
        float s = std::sin(ph);
        switch (waveIdx & 3) {
        case 0: break;
        case 1: s = (s >= 0.0f) ? (s * s) : -(s * s); break;
        case 2: s = (ph < juce::MathConstants<float>::pi) ? s : 0.0f; break;
        case 3: s = (ph < juce::MathConstants<float>::pi) ? (s * s) : 0.0f; break;
        }
        const float px = r.getX() + 2.0f + u * (r.getWidth() - 4.0f);
        const float py = midY - s * amp;
        if (i == 0) p.startNewSubPath(px, py);
        else        p.lineTo(px, py);
    }
    g.setColour(col);
    g.strokePath(p, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void PSS480Panel::drawFmSchematic(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0B0E11));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF232930));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kSilkSilver);
    g.drawText("YM3420  2-OP FM ARCHITECTURE", r.reduced(7.0f, 4.0f).withHeight(12.0f).toNearestInt(),
               juce::Justification::centredLeft);

    int bestVoice = 0;
    float bestScore = -1.0f;
    int vIdx = 0;
    std::for_each(telemetry_.fmVoices.begin(), telemetry_.fmVoices.end(), [&](const auto& v) {
        const float score = (v.keyOn ? 2.0f : 0.0f) + v.carEnvLevel + v.modEnvLevel * 0.5f;
        if (score > bestScore) {
            bestScore = score;
            bestVoice = vIdx;
        }
        ++vIdx;
    });
    const auto& fv = telemetry_.fmVoices[static_cast<size_t>(bestVoice)];

    const juce::Rectangle<float> modBox(r.getX() + 7.0f, r.getY() + 27.0f, 122.0f, 59.0f);
    const juce::Rectangle<float> carBox(r.getRight() - 129.0f, r.getY() + 27.0f, 122.0f, 59.0f);

    // Authentic 1988 2-op FM self-feedback loop path above OP1 MOD (intensity reflects feedback 0..7)
    {
        const float fbAlpha = 0.25f + (static_cast<float>(fv.feedback) / 7.0f) * 0.68f;
        const float loopTop = r.getY() + 19.5f;
        const float outX = modBox.getRight() - 16.0f;
        const float inX = modBox.getX() + 18.0f;
        juce::Path fbLoop;
        fbLoop.startNewSubPath(outX, modBox.getY());
        fbLoop.lineTo(outX, loopTop);
        fbLoop.lineTo(inX, loopTop);
        fbLoop.lineTo(inX, modBox.getY() - 2.0f);
        g.setColour(kPssGold.withAlpha(fbAlpha));
        g.strokePath(fbLoop, juce::PathStrokeType(1.25f));
        juce::Path fbHead;
        fbHead.addTriangle(inX, modBox.getY() + 0.5f, inX - 3.0f, modBox.getY() - 4.0f, inX + 3.0f, modBox.getY() - 4.0f);
        g.fillPath(fbHead);
    }

    auto drawOpBox = [&](juce::Rectangle<float> box, const juce::String& title,
                         uint8_t waveIdx, uint8_t mul, uint8_t tl, int fb,
                         float envLevel, juce::Colour col) {
        g.setColour(juce::Colour(0xFF0F1418));
        g.fillRoundedRectangle(box, 3.0f);
        g.setColour(col.withAlpha(0.55f));
        g.drawRoundedRectangle(box, 3.0f, 0.9f);

        g.setFont(makeCondensedFont(9.5f));
        g.setColour(col);
        g.drawText(title, box.reduced(5.0f, 3.0f).withHeight(11.0f).toNearestInt(), juce::Justification::centredLeft);

        drawMiniWaveIcon(g, { box.getRight() - 38.0f, box.getY() + 4.0f, 33.0f, 16.0f }, waveIdx, col);

        juce::String spec = juce::String(waveShortName(waveIdx)) + " " + formatOpMul(mul)
                          + " TL" + pad2(static_cast<int>(tl));
        if (fb >= 0) spec += " FB" + juce::String(fb);

        g.setFont(makeCondensedFont(10.2f));
        g.setColour(kSilkWhite);
        g.drawText(spec, box.reduced(5.0f, 0.0f).withTrimmedTop(22.0f).withHeight(15.0f).toNearestInt(),
                   juce::Justification::centredLeft);

        // Live envelope bar
        const auto barBg = box.reduced(5.0f, 0.0f).withTop(box.getBottom() - 10.5f).withHeight(5.5f);
        g.setColour(juce::Colour(0xFF1A2026));
        g.fillRoundedRectangle(barBg, 2.0f);
        if (envLevel > 0.005f) {
            const float fillW = barBg.getWidth() * std::clamp(envLevel, 0.0f, 1.0f);
            g.setColour(col);
            g.fillRoundedRectangle(barBg.withWidth(fillW), 2.0f);
        }
    };

    drawOpBox(modBox, "OP1 MOD", fv.modWave, fv.modMul, fv.modTl, fv.feedback, fv.modEnvLevel, kPssGold);
    drawOpBox(carBox, "OP2 CAR", fv.carWave, fv.carMul, fv.carTl, -1,          fv.carEnvLevel, kPssMint);

    // Modulator -> Carrier signal path arrow
    const float ay = modBox.getCentreY();
    g.setColour(kPssGold.withAlpha(0.90f));
    g.drawLine(modBox.getRight() + 2.0f, ay, carBox.getX() - 6.0f, ay, 1.8f);
    juce::Path arrow;
    arrow.addTriangle(carBox.getX() - 2.0f, ay, carBox.getX() - 8.5f, ay - 4.0f, carBox.getX() - 8.5f, ay + 4.0f);
    g.fillPath(arrow);

    const auto polyR = juce::Rectangle<float>(r.getX() + 7.0f, r.getBottom() - 23.0f, r.getWidth() - 14.0f, 17.0f);
    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kSilkSilver);
    g.drawText("FM POLY " + pad2(telemetry_.activeFmVoices) + "/24",
               polyR.withWidth(78.0f).toNearestInt(), juce::Justification::centredLeft);

    const float dotX0 = polyR.getX() + 82.0f;
    const float dotW = (polyR.getWidth() - 82.0f) / 12.0f;
    int dotIdx = 0;
    std::for_each(telemetry_.fmVoices.begin(), telemetry_.fmVoices.end(), [&](const auto& voice) {
        const int row = dotIdx / 12;
        const int col = dotIdx % 12;
        const float lvl = std::clamp(voice.carEnvLevel, 0.0f, 1.0f);
        const juce::Rectangle<float> dr(dotX0 + col * dotW + 1.5f, polyR.getY() + 2.5f + row * 6.5f, dotW - 3.0f, 5.0f);
        if (voice.keyOn || lvl > 0.03f) {
            const auto vc = voice.keyOn ? kPssMint : kPssGold.withAlpha(0.45f + 0.55f * lvl);
            g.setColour(vc.withAlpha(0.25f));
            g.fillRoundedRectangle(dr.expanded(0.8f), 1.5f);
            g.setColour(vc);
            g.fillRoundedRectangle(dr, 1.2f);
            ++dotIdx;
            return;
        }
        g.setColour(juce::Colour(0xFF191F24));
        g.fillRoundedRectangle(dr, 1.2f);
        ++dotIdx;
    });
}

void PSS480Panel::drawOscilloscope(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF06090B));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF232B30));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    // Dedicated header bar so high-amplitude waves never collide with the scope label
    const auto headerR = r.withHeight(16.0f);
    g.setColour(juce::Colour(0xFF0B1013));
    g.fillRoundedRectangle(headerR.reduced(1.0f), 2.5f);
    g.setFont(makeCondensedFont(9.0f));
    g.setColour(kSilkSilver);
    g.drawText("YM3420 + RYP7 SCOPE", headerR.reduced(6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
    g.setColour(kPssMint.withAlpha(0.80f));
    g.drawText("57.3 kHz", headerR.reduced(6.0f, 0.0f).toNearestInt(), juce::Justification::centredRight);

    const auto waveR = r.withTrimmedTop(17.0f).reduced(2.0f, 2.0f);
    const float midY = waveR.getCentreY();
    g.setColour(kPssMint.withAlpha(0.10f));
    g.drawHorizontalLine(static_cast<int>(midY), waveR.getX(), waveR.getRight());
    for (int i = 1; i < 6; ++i) {
        const float gx = waveR.getX() + waveR.getWidth() * (static_cast<float>(i) / 6.0f);
        g.drawVerticalLine(static_cast<int>(gx), waveR.getY(), waveR.getBottom());
    }

    int trig = 0;
    for (int i = 1; i < 96; ++i) {
        if (telemetry_.scope[i - 1] <= 0.0f && telemetry_.scope[i] > 0.002f) {
            trig = i;
            break;
        }
    }

    constexpr int kDrawSamples = 160;
    juce::Path wave;
    juce::Path area;
    for (int i = 0; i < kDrawSamples; ++i) {
        const float px = waveR.getX() + (waveR.getWidth() * i) / static_cast<float>(kDrawSamples - 1);
        const float s = std::clamp(telemetry_.scope[trig + i] * 1.25f, -1.0f, 1.0f);
        const float py = midY - s * (waveR.getHeight() * 0.42f);
        if (i == 0) {
            wave.startNewSubPath(px, py);
            area.startNewSubPath(px, midY);
            area.lineTo(px, py);
            continue;
        }
        wave.lineTo(px, py);
        area.lineTo(px, py);
    }
    area.lineTo(waveR.getRight(), midY);
    area.closeSubPath();

    g.saveState();
    g.reduceClipRegion(waveR.toNearestInt());
    juce::ColourGradient areaGrad(kPssMint.withAlpha(0.20f), waveR.getX(), waveR.getY(),
                                  kPssMint.withAlpha(0.02f), waveR.getX(), waveR.getBottom(), false);
    g.setGradientFill(areaGrad);
    g.fillPath(area);

    g.setColour(kPssMint.withAlpha(0.26f));
    g.strokePath(wave, juce::PathStrokeType(3.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(kPssMint);
    g.strokePath(wave, juce::PathStrokeType(1.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.restoreState();
}

void PSS480Panel::drawRyp7Matrix(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0B0E11));
    g.fillRoundedRectangle(r, 3.5f);
    g.setColour(juce::Colour(0xFF232930));
    g.drawRoundedRectangle(r, 3.5f, 0.85f);

    g.setFont(makeCondensedFont(9.5f));
    g.setColour(kPssGold);
    g.drawText("YM3419 RYP7  -  11 PCM DRUMS", r.reduced(7.0f, 4.0f).withHeight(12.0f).toNearestInt(),
               juce::Justification::centredLeft);

    const float gx = r.getX() + 7.0f;
    const float gy = r.getY() + 19.0f;
    const float gap = 4.0f;
    const float cw = (r.getWidth() - 14.0f - gap * 3.0f) / 4.0f;
    const float ch = 23.0f;

    static constexpr int kPadOrder[11] = { 0, 1, 10, 6, 2, 3, 4, 5, 8, 9, 7 };
    const juce::Colour rowCols[3] = { kPssGold, kPssMint, kPssCoral };
    for (int idx = 0; idx < 11; ++idx) {
        const int waveIdx = kPadOrder[idx];
        const int col = idx % 4;
        const int row = idx / 4;
        const juce::Rectangle<float> pr(gx + col * (cw + gap), gy + row * (ch + gap), cw, ch);
        const float glow = drumGlow_[waveIdx];
        const juce::Colour padCol = rowCols[row];

        g.setColour(glow > 0.05f ? padCol.withAlpha(0.22f + 0.45f * glow) : juce::Colour(0xFF111519));
        g.fillRoundedRectangle(pr, 2.5f);
        g.setColour(glow > 0.05f ? padCol : juce::Colour(0xFF252B32));
        g.drawRoundedRectangle(pr, 2.5f, glow > 0.05f ? 1.1f : 0.75f);

        drawRoundJewelLed(g, pr.getX() + 8.0f, pr.getCentreY(), 2.3f, glow > 0.05f, padCol);

        g.setFont(makeCondensedFont(9.5f));
        g.setColour(glow > 0.05f ? kSilkWhite : kSilkSilver);
        g.drawText(pss480::kRyp7DrumNames[waveIdx], pr.withTrimmedLeft(13.0f).toNearestInt(), juce::Justification::centredLeft);
    }

    const juce::Rectangle<float> wr(gx + 3.0f * (cw + gap), gy + 2.0f * (ch + gap), cw, ch);
    const juce::Colour rc = telemetry_.waveLoaded ? kPssEmerald : kPssCoral;
    g.setColour(rc.withAlpha(0.10f));
    g.fillRoundedRectangle(wr, 2.5f);
    g.setColour(rc.withAlpha(0.50f));
    g.drawRoundedRectangle(wr, 2.5f, 0.85f);
    g.setFont(makeCondensedFont(9.5f));
    g.setColour(rc);
    g.drawText(telemetry_.waveLoaded ? "128KB OK" : "NO WAVE", wr.toNearestInt(), juce::Justification::centred);
}

void PSS480Panel::drawHardwareStatusDeck(juce::Graphics& g, juce::Rectangle<float> r) const {
    // Sleek recessed smoked-acrylic hardware annunciator window (replaces modern neon outline cards)
    g.setColour(juce::Colour(0xFF0A0C0E));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF343A42));
    g.drawRoundedRectangle(r, 4.0f, 0.9f);

    // Subtle interior hairline cross dividers
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.fillRect(r.getCentreX(), r.getY() + 6.0f, 1.0f, r.getHeight() - 12.0f);
    g.fillRect(r.getX() + 8.0f, r.getCentreY(), r.getWidth() - 16.0f, 1.0f);

    const float hw = r.getWidth() * 0.5f;
    const float hh = r.getHeight() * 0.5f;

    auto drawCell = [&](int colIdx, int rowIdx, const juce::String& label, bool active, juce::Colour col) {
        const juce::Rectangle<float> cr(r.getX() + colIdx * hw, r.getY() + rowIdx * hh, hw, hh);
        drawRoundJewelLed(g, cr.getX() + 13.0f, cr.getCentreY(), 3.0f, active, col);
        g.setFont(makeCondensedFont(10.0f));
        g.setColour(active ? kSilkWhite : kSilkMuted);
        g.drawText(label, cr.withTrimmedLeft(22.0f).withTrimmedRight(4.0f).toNearestInt(), juce::Justification::centredLeft);
    };

    const bool symphOn = telemetry_.stereoSymphonic || ((telemetry_.latches[10] & 0x10) != 0);
    const bool abcSingle = (telemetry_.latches[8] & 0x40) != 0;
    const bool abcFinger = (telemetry_.latches[8] & 0x80) != 0;
    juce::String abcText = "ABC: OFF";
    if (abcFinger) abcText = "ABC: FINGERED";
    if (!abcFinger && abcSingle) abcText = "ABC: SINGLE";

    const juce::String memLabel = storeArmed_
                                      ? "STORE ARMED!"
                                      : (telemetry_.pgmLoaded ? "SRAM 8KB OK" : "ROM: MISSING");
    const juce::Colour memCol = storeArmed_ ? kLedRedCore : (telemetry_.pgmLoaded ? kPssEmerald : kPssCoral);

    drawCell(0, 0, "SYMPHONIC BBD", symphOn, kLedRedCore);
    drawCell(1, 0, telemetry_.rhythmPlaying ? "RHYTHM: RUN" : "RHYTHM: STOP", telemetry_.rhythmPlaying, kPssMint);
    drawCell(0, 1, abcText, abcSingle || abcFinger, kPssGold);
    drawCell(1, 1, memLabel, true, memCol);
}

void PSS480Panel::drawTactileButton(juce::Graphics& g, const TactileButton& b, bool hovered, bool pressed) const {
    const bool ledLit = isButtonLedLit(b);
    const bool isHeader = (b.cap == CapStyle::HeaderDark);
    const bool isEffect = (b.cap == CapStyle::EffectSwitch);
    const bool isKeypad = (b.cap == CapStyle::KeypadDark);

    // Authentic 1988 PSS-480 layout: silkscreen label + red hardware jewel LED printed on matte chassis ABOVE slim molded bar cap
    if (b.labelAboveCap && !b.capRect.isEmpty()) {
        const juce::Rectangle<float> labelZone(b.bounds.getX(), b.bounds.getY(),
                                               b.bounds.getWidth(), b.capRect.getY() - b.bounds.getY() - 2.0f);
        const bool hasLed = (b.ledLatchIdx != -1);
        const bool tallLowerDeck = (labelZone.getHeight() >= 34.0f);

        if (hasLed) {
            const float ledR = tallLowerDeck ? 2.7f : 2.3f;
            drawRoundJewelLed(g, labelZone.getCentreX(), labelZone.getY() + 4.0f, ledR, ledLit, kLedRedCore);
        }

        if (tallLowerDeck) {
            // Keep all lower-deck headings on a single crisp horizontal baseline whether or not a button owns an LED
            g.setFont(makeCondensedFont(10.0f));
            g.setColour(kSilkWhite);
            g.drawText(b.label, labelZone.withTop(labelZone.getY() + 10.5f).withHeight(12.0f).toNearestInt(), juce::Justification::centred);
            if (b.subLabel.isNotEmpty()) {
                g.setFont(makeCondensedFont(8.5f));
                g.setColour(kSilkMuted);
                g.drawText(b.subLabel, labelZone.withTop(labelZone.getY() + 22.5f).withHeight(11.0f).toNearestInt(), juce::Justification::centred);
            }
        } else {
            // Compact upper sub-panel switches: jewel LED + crisp primary label + preserved subLabel on unified baseline
            g.setFont(makeCondensedFont(9.6f));
            g.setColour(ledLit ? kSilkWhite : kSilkWhite.withAlpha(0.92f));
            g.drawText(b.label, labelZone.withTop(labelZone.getY() + 8.5f).withHeight(11.5f).toNearestInt(), juce::Justification::centred);
            if (b.subLabel.isNotEmpty()) {
                g.setFont(makeCondensedFont(8.0f));
                g.setColour(ledLit ? kPssMint.withAlpha(0.90f) : kSilkMuted);
                g.drawText(b.subLabel, labelZone.withTop(labelZone.getY() + 19.5f).withHeight(10.5f).toNearestInt(), juce::Justification::centred);
            }
        }
    }

    const bool isPortaLatched = portaHeld_ && b.row == 6 && b.col == 3;
    const juce::Rectangle<float> baseCap = b.capRect.isEmpty() ? b.bounds : b.capRect;
    const auto r = (pressed || isPortaLatched) ? baseCap.translated(0.0f, 1.1f) : baseCap;
    const float corner = isHeader ? 3.5f : 2.5f;

    // Deep recessed physical switch cutout well
    g.setColour(juce::Colour(0xFF090B0D));
    g.fillRoundedRectangle(baseCap.expanded(1.2f).translated(0.0f, 1.2f), corner + 0.8f);

    // Molded plastic keycap colors (faithful 1988 PSS-480 pigments)
    juce::Colour topCol(0xFF3E434A);
    juce::Colour botCol(0xFF262A2F);
    juce::Colour textCol = kSilkWhite;
    juce::Colour borderCol(0xFF535A63);

    switch (b.cap) {
    case CapStyle::HeaderDark:
        topCol = juce::Colour(0xFF2E3237);
        botCol = juce::Colour(0xFF1E2125);
        borderCol = juce::Colour(0xFF464C54);
        break;
    case CapStyle::DarkBar:
        topCol = juce::Colour(0xFF42474E);
        botCol = juce::Colour(0xFF282C31);
        borderCol = ledLit ? kPssMint.withAlpha(0.85f) : juce::Colour(0xFF585F69);
        break;
    case CapStyle::KeypadDark:
        topCol = juce::Colour(0xFF3B4047);
        botCol = juce::Colour(0xFF22262B);
        borderCol = juce::Colour(0xFF525861);
        break;
    case CapStyle::EffectSwitch:
        topCol = juce::Colour(0xFF34393F);
        botCol = juce::Colour(0xFF21252A);
        borderCol = ledLit ? kPssCoral.withAlpha(0.85f) : juce::Colour(0xFF4B525B);
        break;
    case CapStyle::LightGrey:
        topCol = juce::Colour(0xFFC8CED4);
        botCol = juce::Colour(0xFF969DA5);
        textCol = juce::Colour(0xFF16191C);
        borderCol = juce::Colour(0xFFDCE1E6);
        break;
    case CapStyle::CoralRed:
        topCol = juce::Colour(0xFFEB5474);
        botCol = juce::Colour(0xFFB52B49);
        textCol = juce::Colours::white;
        borderCol = juce::Colour(0xFFF6829B);
        break;
    case CapStyle::WarmGold:
        topCol = juce::Colour(0xFFF2C84E);
        botCol = juce::Colour(0xFFC09222);
        textCol = juce::Colour(0xFF1A160B);
        borderCol = juce::Colour(0xFFF9DD80);
        break;
    case CapStyle::MintTeal:
        topCol = juce::Colour(0xFF5AD6C3);
        botCol = juce::Colour(0xFF2EA08E);
        textCol = juce::Colour(0xFF0C1C19);
        borderCol = juce::Colour(0xFF8CE6D8);
        break;
    }

    if (b.kind == ButtonKind::StoreArm && storeArmed_) {
        topCol = juce::Colour(0xFFFF4655);
        botCol = juce::Colour(0xFFC41E2F);
    }
    if (hovered) {
        topCol = topCol.brighter(0.13f);
        botCol = botCol.brighter(0.08f);
    }
    if (pressed) {
        topCol = topCol.darker(0.15f);
        botCol = botCol.darker(0.10f);
    }

    juce::ColourGradient capGrad(topCol, r.getX(), r.getY(), botCol, r.getX(), r.getBottom(), false);
    g.setGradientFill(capGrad);
    g.fillRoundedRectangle(r, corner);

    // Molded 3D cap top specular highlight & lower bevel lip
    g.setColour(juce::Colours::white.withAlpha(pressed ? 0.06f : 0.24f));
    g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 2.5f, r.getRight() - 2.5f);
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.drawHorizontalLine(static_cast<int>(r.getBottom() - 1.0f), r.getX() + 2.5f, r.getRight() - 2.5f);

    if (b.labelAboveCap || b.blankCap) {
        // Subtle tactile concave center groove across molded bar cap
        const auto dish = r.reduced(3.0f, 3.0f);
        g.setColour(juce::Colours::black.withAlpha(0.11f));
        g.fillRoundedRectangle(dish, 1.5f);
        g.setColour(hovered ? kPssMint.withAlpha(0.95f) : borderCol.withAlpha(0.80f));
        g.drawRoundedRectangle(r, corner, (hovered || (ledLit && b.cap == CapStyle::DarkBar)) ? 1.15f : 0.8f);
        return;
    }

    if (isKeypad) {
        // Signature 1988 PSS-480 warm-gold accent strip along top chamfer of 0..9 keycaps
        g.setColour(kPssGold.withAlpha(hovered ? 0.96f : 0.78f));
        g.fillRoundedRectangle(r.getX() + 5.0f, r.getY() + 3.5f, r.getWidth() - 10.0f, 2.2f, 1.0f);
        g.setColour(hovered ? kPssGold.withAlpha(0.95f) : borderCol.withAlpha(0.80f));
        g.drawRoundedRectangle(r, corner, hovered ? 1.15f : 0.85f);
        g.setFont(makeSemiFont(18.0f));
        g.setColour(textCol);
        g.drawText(b.label, r.withTrimmedTop(4.0f).toNearestInt(), juce::Justification::centred);
        return;
    }

    g.setColour(hovered ? kPssMint.withAlpha(0.92f) : borderCol.withAlpha(0.78f));
    g.drawRoundedRectangle(r, corner, (ledLit && !isEffect) ? 1.25f : 0.85f);

    if (isEffect) {
        drawRoundJewelLed(g, r.getX() + 10.0f, r.getCentreY(), 2.8f, ledLit || isPortaLatched,
                          isPortaLatched ? kPssGold : kLedRedCore);
        if (isPortaLatched) {
            g.setColour(kPssGold.withAlpha(0.95f));
            g.drawRoundedRectangle(r.expanded(0.6f), corner, 1.45f);
        }
        g.setFont(makeCondensedFont(10.5f));
        g.setColour(isPortaLatched ? kPssGold : (ledLit ? kSilkWhite : kSilkSilver));
        g.drawText(isPortaLatched ? "HOLD" : b.label,
                   r.withTrimmedLeft(17.0f).withTrimmedRight(3.0f).toNearestInt(),
                   juce::Justification::centredLeft);
        return;
    }

    if (isHeader) {
        g.setFont(makeCondensedFont(10.5f));
        g.setColour(textCol);
        if (b.icon == IconGlyph::ChevronDown) {
            g.drawText(b.label, r.withTrimmedRight(13.0f).toNearestInt(), juce::Justification::centred);
            const float cx = r.getRight() - 10.0f;
            const float cy = r.getCentreY() + 0.5f;
            juce::Path chev;
            chev.startNewSubPath(cx - 3.2f, cy - 1.6f);
            chev.lineTo(cx, cy + 2.0f);
            chev.lineTo(cx + 3.2f, cy - 1.6f);
            g.setColour(kPssMint);
            g.strokePath(chev, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            return;
        }
        if (b.icon == IconGlyph::NoteChord) {
            g.drawText(b.label, r.withTrimmedLeft(12.0f).toNearestInt(), juce::Justification::centred);
            const float nx = r.getX() + 11.0f;
            const float ny = r.getCentreY();
            g.setColour(kPssGold);
            g.fillEllipse(nx - 2.3f, ny + 0.8f, 4.6f, 3.5f);
            g.drawLine(nx + 1.8f, ny + 2.0f, nx + 1.8f, ny - 5.0f, 1.3f);
            g.drawLine(nx + 1.8f, ny - 5.0f, nx + 5.0f, ny - 3.5f, 1.3f);
            return;
        }
        g.drawText(b.label, r.toNearestInt(), juce::Justification::centred);
        return;
    }

    if (b.icon == IconGlyph::ArrowLeft || b.icon == IconGlyph::ArrowRight) {
        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        juce::Path tri;
        if (b.icon == IconGlyph::ArrowLeft) {
            tri.addTriangle(cx - 4.0f, cy, cx + 3.0f, cy - 4.0f, cx + 3.0f, cy + 4.0f);
        } else {
            tri.addTriangle(cx + 4.0f, cy, cx - 3.0f, cy - 4.0f, cx - 3.0f, cy + 4.0f);
        }
        g.setColour(kSilkWhite);
        g.fillPath(tri);
        return;
    }

    if (b.icon == IconGlyph::Minus || b.icon == IconGlyph::Plus) {
        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        g.setColour(textCol);
        g.fillRoundedRectangle(cx - 5.5f, cy - 1.2f, 11.0f, 2.4f, 1.0f);
        if (b.icon == IconGlyph::Plus) {
            g.fillRoundedRectangle(cx - 1.2f, cy - 5.5f, 2.4f, 11.0f, 1.0f);
        }
        return;
    }

    g.setFont(makeCondensedFont(11.0f));
    g.setColour(textCol);
    g.drawText(b.label, r.toNearestInt(), juce::Justification::centred);
}

void PSS480Panel::drawPitchModWheels(juce::Graphics& g) const {
    drawSingleWheel(g, modWheelRect_, modWheelUi_,
                    hoveredWheel_ == ActiveWheel::Mod, activeWheel_ == ActiveWheel::Mod, kPssMint);

    // Live-illuminated 1988 tapered modulation depth ramp beside the MOD wheel
    const float rampTop = 551.0f;
    const float rampBot = 675.0f;
    juce::Path modRamp;
    modRamp.startNewSubPath(124.5f, rampTop);
    modRamp.lineTo(133.5f, rampTop);
    modRamp.lineTo(128.0f, rampBot);
    modRamp.closeSubPath();

    g.setColour(juce::Colour(0xFF262B31));
    g.fillPath(modRamp);

    const float modClamped = std::clamp(modWheelUi_, 0.0f, 1.0f);
    if (modClamped > 0.01f) {
        const float fillY = rampBot - modClamped * (rampBot - rampTop);
        g.saveState();
        g.reduceClipRegion(juce::Rectangle<int>(123, static_cast<int>(std::floor(fillY)), 13,
                                                static_cast<int>(std::ceil(rampBot - fillY + 1.0f))));
        juce::ColourGradient activeGrad(kPssMint, 124.5f, rampTop,
                                        kPssMint.darker(0.32f), 124.5f, rampBot, false);
        g.setGradientFill(activeGrad);
        g.fillPath(modRamp);
        g.restoreState();
    }
    g.setColour(kSilkMuted.withAlpha(0.42f));
    g.strokePath(modRamp, juce::PathStrokeType(0.7f));

    // Bottom wheel telemetry readout (live percentage during drag/deflection, clean label at rest)
    juce::String status = "MOD / CC1";
    juce::Colour statusCol = kSilkMuted;
    if (activeWheel_ == ActiveWheel::Mod || modClamped > 0.01f) {
        status = "CC1 " + juce::String(static_cast<int>(std::lround(modClamped * 127.0f)));
        statusCol = kPssMint.withAlpha(0.85f);
    }
    g.setFont(makeCondensedFont(8.5f));
    g.setColour(statusCol);
    g.drawText(status, 20, 691, 124, 12, juce::Justification::centred);
}

void PSS480Panel::drawSingleWheel(juce::Graphics& g, juce::Rectangle<float> r, float valueNorm,
                                  bool hovered, bool active, juce::Colour barCol) const {
    // Deep recessed vertical wheel cavity
    g.setColour(juce::Colour(0xFF060709));
    g.fillRoundedRectangle(r.expanded(2.0f), 4.0f);
    juce::Colour slotBorder(0xFF2F343B);
    if (hovered) slotBorder = juce::Colour(0xFF5A636E);
    if (active)  slotBorder = kPssMint.withAlpha(0.80f);
    g.setColour(slotBorder);
    g.drawRoundedRectangle(r.expanded(2.0f), 4.0f, 1.0f);

    // Sculpted cylindrical wheel drum shading (strong 3D curved barrel lighting)
    const auto drum = r.reduced(2.5f, 3.0f);
    juce::ColourGradient cylGrad(juce::Colour(0xFF0B0D10), drum.getX(), drum.getY(),
                                 juce::Colour(0xFF090B0D), drum.getX(), drum.getBottom(), false);
    cylGrad.addColour(0.18, juce::Colour(0xFF272B31));
    cylGrad.addColour(0.42, hovered || active ? juce::Colour(0xFF4C535C) : juce::Colour(0xFF424850));
    cylGrad.addColour(0.54, hovered || active ? juce::Colour(0xFF414750) : juce::Colour(0xFF383E45));
    cylGrad.addColour(0.82, juce::Colour(0xFF1F2328));
    g.setGradientFill(cylGrad);
    g.fillRoundedRectangle(drum, 2.5f);

    // Subtle side edge bevel speculars
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.fillRect(drum.getX() + 1.0f, drum.getY() + 4.0f, 1.3f, drum.getHeight() - 8.0f);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillRect(drum.getRight() - 2.3f, drum.getY() + 4.0f, 1.3f, drum.getHeight() - 8.0f);

    // Cylindrical angular projection: center detent (0.0) maps to theta = 0 (drum center Y)
    const float wheelAngle = 0.92f - valueNorm * 1.84f;
    const float radius = drum.getHeight() * 0.54f;
    const float cy = drum.getCentreY();
    const float indicatorY = std::clamp(cy + std::sin(wheelAngle) * radius,
                                        drum.getY() + 10.0f, drum.getBottom() - 10.0f);

    g.saveState();
    g.reduceClipRegion(drum.toNearestInt());

    // True 3D cosine-foreshortened serration ridges around the rotating wheel drum
    constexpr float kStepRad = 0.095f;
    const float phaseOffset = std::fmod(wheelAngle, kStepRad);
    for (float theta = -1.25f + phaseOffset; theta <= 1.25f; theta += kStepRad) {
        const float cosT = std::cos(theta);
        if (cosT <= 0.15f) continue;
        const float ry = cy + std::sin(theta) * radius;
        const float ribH = std::max(0.9f, 1.75f * cosT);
        g.setColour(juce::Colours::black.withAlpha(0.62f * cosT));
        g.fillRect(drum.getX() + 2.0f, ry, drum.getWidth() - 4.0f, ribH);
        g.setColour(juce::Colours::white.withAlpha(0.15f * cosT));
        g.fillRect(drum.getX() + 2.0f, ry + ribH, drum.getWidth() - 4.0f, std::max(0.7f, 0.95f * cosT));
    }

    // Sculpted concave finger-scoop notch + luminous center index bar
    const juce::Rectangle<float> dish(drum.getX() + 2.0f, indicatorY - 6.0f, drum.getWidth() - 4.0f, 12.0f);
    juce::ColourGradient dishGrad(juce::Colour(0xFF0B0D10).withAlpha(0.92f), dish.getX(), dish.getY(),
                                  juce::Colour(0xFF2B3037).withAlpha(0.88f), dish.getX(), dish.getBottom(), false);
    g.setGradientFill(dishGrad);
    g.fillRoundedRectangle(dish, 2.2f);
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.drawRoundedRectangle(dish, 2.2f, 0.8f);

    if (active) {
        g.setColour(barCol.withAlpha(0.28f));
        g.fillRoundedRectangle(drum.getX() + 3.5f, indicatorY - 2.6f, drum.getWidth() - 7.0f, 5.2f, 2.0f);
    }
    g.setColour(barCol.withAlpha(active ? 1.0f : 0.95f));
    g.fillRoundedRectangle(drum.getX() + 4.5f, indicatorY - 1.5f, drum.getWidth() - 9.0f, 3.0f, 1.2f);
    g.restoreState();
}

void PSS480Panel::drawKeyboard(juce::Graphics& g) const {
    g.setColour(juce::Colour(0xFF0B0D0F));
    g.fillRoundedRectangle(keyboardWellRect_.translated(0.0f, 1.2f), 5.0f);
    g.setColour(juce::Colour(0xFF171A1E));
    g.fillRoundedRectangle(keyboardWellRect_, 5.0f);
    g.setColour(juce::Colour(0xFF333840));
    g.drawRoundedRectangle(keyboardWellRect_, 5.0f, 0.9f);

    // Authentic 1988 PSS-480 two-tier silkscreen lip seated cleanly inside keyboardWellRect_ (top border y=519):
    // top legend baseline (y=522..532), key-aligned lower row (y=533..542), burgundy felt strip (y=543..548)
    if (whiteKeys_.size() > 12) {
        const float splitX = whiteKeys_[12].rect.getX() - 1.0f;
        g.setColour(kSilkWhite.withAlpha(0.75f));
        g.fillRect(splitX, 523.5f, 1.2f, 18.5f);

        // Crisp vector left/right split arrows flanking the divider
        juce::Path leftTri;
        leftTri.addTriangle(splitX - 9.5f, 527.0f, splitX - 4.5f, 524.5f, splitX - 4.5f, 529.5f);
        g.setColour(kPssMint);
        g.fillPath(leftTri);

        juce::Path rightTri;
        rightTri.addTriangle(splitX + 10.5f, 527.0f, splitX + 5.5f, 524.5f, splitX + 5.5f, 529.5f);
        g.setColour(kSilkWhite);
        g.fillPath(rightTri);

        g.setFont(makeCondensedFont(8.4f));
        g.setColour(kPssMint.withAlpha(0.92f));
        g.drawText("AUTO ACCOMPANIMENT SECTION", static_cast<int>(splitX - 158.0f), 522, 145, 10, juce::Justification::centredRight);
        g.setColour(kSilkWhite);
        g.drawText("MELODY SECTION", static_cast<int>(splitX + 14.0f), 522, 94, 10, juce::Justification::centredLeft);

        g.setColour(kSilkMuted);
        g.drawText("QWERTY Z-M / Q-I   [ ] OCTAVE", 785, 522, 178, 10, juce::Justification::centred);
    }

    // Key-tracking legend right-aligned on the exact same top baseline (y=522..532, LED halos well clear of y=519 border)
    g.setFont(makeCondensedFont(8.4f));
    drawRoundJewelLed(g, 1148.0f, 527.0f, 2.1f, true, kPssCoral);
    g.setColour(kSilkSilver);
    g.drawText("PLAYED", 1154, 522, 46, 10, juce::Justification::centredLeft);
    drawRoundJewelLed(g, 1210.0f, 527.0f, 2.1f, true, kPssMint);
    g.drawText("YM3420 FM", 1216, 522, 76, 10, juce::Justification::centredLeft);

    // Lower lip row (y=533..542): chord root letters over C2..G3 and per-key percussion silkscreen over E5..C6
    g.setFont(makeCondensedFont(8.0f));
    g.setColour(kSilkSilver);
    static constexpr const char* kAccompNotes[12] = { "C", "D", "E", "F", "G", "A", "B", "C", "D", "E", "F", "G" };
    for (int i = 0; i < 12 && i < static_cast<int>(whiteKeys_.size()); ++i) {
        const auto& wk = whiteKeys_[i];
        g.drawText(kAccompNotes[i], static_cast<int>(wk.rect.getX()), 533, static_cast<int>(wk.rect.getWidth()), 9,
                   juce::Justification::centred);
    }

    g.setColour(kSilkMuted);
    static constexpr const char* kKeyPercLabels[6] = { "RIM", "SNR", "CHH", "OHH", "CRASH", "RIDE" };
    for (int i = 0; i < 6 && (23 + i) < static_cast<int>(whiteKeys_.size()); ++i) {
        const auto& wk = whiteKeys_[23 + i];
        g.drawText(kKeyPercLabels[i], static_cast<int>(wk.rect.getX()), 533, static_cast<int>(wk.rect.getWidth()), 9,
                   juce::Justification::centred);
    }

    // Authentic deep burgundy-crimson keybed felt strip + shadow
    g.setColour(juce::Colour(0xFF7B1B22));
    g.fillRect(162.0f, 543.0f, 1138.0f, 5.0f);
    g.setColour(juce::Colour(0xFF3A0A0E));
    g.fillRect(162.0f, 546.5f, 1138.0f, 1.5f);

    std::array<bool, 49> fmSounding{};
    std::for_each(telemetry_.fmVoices.begin(), telemetry_.fmVoices.end(), [&](const auto& v) {
        const int n = fmVoiceToMidiNote(v);
        if (n >= 36 && n <= 84) fmSounding[static_cast<size_t>(n - 36)] = true;
    });

    // 29 Warm vintage-ivory sculpted white keys with tasteful translucent coral-rose / mint-teal press illumination
    for (const auto& k : whiteKeys_) {
        const int idx = k.midiNote - 36;
        const bool userDown = telemetry_.activeKeys[idx] || (k.midiNote == mouseHeldMidiNote_);
        const bool fmDown = fmSounding[idx];
        const bool hovered = (k.midiNote == hoveredMidiNote_);

        const auto kr = userDown ? k.rect.translated(0.0f, 1.8f) : k.rect;
        const auto mainFace = kr.withTrimmedBottom(7.5f);
        const auto frontLip = kr.withTop(kr.getBottom() - 7.5f);

        juce::Colour topC(0xFFF6F3EA);
        juce::Colour botC(0xFFE3DEC8);
        juce::Colour lipC(0xFFC2BCA6);
        if (userDown) {
            topC = juce::Colour(0xFFFBF0F2);
            botC = juce::Colour(0xFFE691A2);
            lipC = juce::Colour(0xFFC24A64);
        } else if (fmDown) {
            topC = juce::Colour(0xFFE6FAF6);
            botC = juce::Colour(0xFF7FD9CB);
            lipC = juce::Colour(0xFF359E8E);
        } else if (hovered) {
            topC = juce::Colour(0xFFFFFDF7);
            botC = juce::Colour(0xFFEEEAD9);
        }

        juce::ColourGradient grad(topC, mainFace.getX(), mainFace.getY(), botC, mainFace.getX(), mainFace.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(kr, 2.8f);

        g.setColour(lipC);
        g.fillRoundedRectangle(frontLip, 2.2f);

        // Crisp active-key bottom indicator bar for immediate visibility in DAW sessions
        if (userDown || fmDown) {
            g.setColour(userDown ? kPssCoral : kPssMint);
            g.fillRoundedRectangle(kr.getX() + 5.0f, frontLip.getY() + 2.0f, kr.getWidth() - 10.0f, 3.0f, 1.2f);
        }

        // Subtle left-edge ivory specular highlight
        g.setColour(juce::Colours::white.withAlpha(userDown ? 0.25f : 0.45f));
        g.fillRect(kr.getX() + 1.2f, kr.getY() + 2.0f, 1.2f, mainFace.getHeight() - 4.0f);

        juce::ColourGradient topSh(juce::Colours::black.withAlpha(userDown ? 0.34f : 0.26f), kr.getX(), kr.getY(),
                                   juce::Colours::transparentBlack, kr.getX(), kr.getY() + 12.0f, false);
        g.setGradientFill(topSh);
        g.fillRect(kr.withHeight(12.0f));

        g.setColour(juce::Colour(0xFF15171A));
        g.drawRoundedRectangle(kr, 2.8f, 0.85f);

        if (k.midiNote % 12 == 0) {
            const int oct = (k.midiNote / 12) - 1;
            g.setFont(makeCondensedFont(10.0f));
            g.setColour(userDown ? juce::Colour(0xFF5A1727) : juce::Colour(0xFF5D636B));
            g.drawText("C" + juce::String(oct),
                       mainFace.withTop(mainFace.getBottom() - 18.0f).withHeight(14.0f).toNearestInt(),
                       juce::Justification::centred);
        }
    }

    // 20 Glossy faceted charcoal-ebony black keys
    for (const auto& k : blackKeys_) {
        const int idx = k.midiNote - 36;
        const bool userDown = telemetry_.activeKeys[idx] || (k.midiNote == mouseHeldMidiNote_);
        const bool fmDown = fmSounding[idx];
        const bool hovered = (k.midiNote == hoveredMidiNote_);

        const auto kr = userDown ? k.rect.translated(0.0f, 1.8f) : k.rect;

        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.fillRoundedRectangle(kr.translated(2.2f, 4.0f), 2.5f);

        juce::Colour bodyTop(0xFF2D3136);
        juce::Colour bodyBot(0xFF0D0F12);
        juce::Colour bevelCol(0xFF4C535B);
        if (userDown) {
            bodyTop = kPssCoral.brighter(0.15f);
            bodyBot = kPssCoral.darker(0.38f);
            bevelCol = juce::Colour(0xFFFF9DB0);
        } else if (fmDown) {
            bodyTop = kPssMint.brighter(0.15f);
            bodyBot = kPssMint.darker(0.42f);
            bevelCol = juce::Colour(0xFFA2F5E8);
        } else if (hovered) {
            bodyTop = juce::Colour(0xFF3E444B);
            bodyBot = juce::Colour(0xFF1B1E22);
            bevelCol = juce::Colour(0xFF606872);
        }

        juce::ColourGradient grad(bodyTop, kr.getX(), kr.getY(), bodyBot, kr.getX(), kr.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(kr, 2.4f);

        const auto topFace = kr.reduced(3.4f, 2.5f).withTrimmedBottom(14.0f);
        g.setColour(juce::Colours::white.withAlpha(userDown ? 0.25f : 0.12f));
        g.fillRoundedRectangle(topFace, 1.4f);

        const auto frontBevel = juce::Rectangle<float>(kr.getX() + 2.5f, kr.getBottom() - 13.5f, kr.getWidth() - 5.0f, 11.0f);
        juce::ColourGradient fGrad(bevelCol.withAlpha(0.55f), frontBevel.getX(), frontBevel.getY(),
                                   bodyBot, frontBevel.getX(), frontBevel.getBottom(), false);
        g.setGradientFill(fGrad);
        g.fillRoundedRectangle(frontBevel, 1.4f);

        g.setColour(juce::Colour(0xFF060709));
        g.drawRoundedRectangle(kr, 2.4f, 0.9f);
    }
}

} // namespace pss480ui
