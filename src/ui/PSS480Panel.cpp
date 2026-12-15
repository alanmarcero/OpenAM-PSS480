#include "ui/PSS480Panel.h"
#include "hw/PSS480Catalog.h"

#include <algorithm>
#include <cmath>

namespace pss480ui {

namespace {

inline juce::Font makeFont(float height, bool bold = false, bool mono = false) {
    auto opts = juce::FontOptions(height);
    if (mono) {
        opts = opts.withName(juce::Font::getDefaultMonospacedFontName());
    }
    if (bold) {
        opts = opts.withStyle("Bold");
    }
    return juce::Font(opts);
}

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
    case 0x77: return 'A';
    case 0x7C: return 'b';
    case 0x39: case 0x58: return 'C';
    case 0x5E: return 'd';
    case 0x79: return 'E';
    case 0x71: return 'F';
    default:   return '?';
    }
}

inline const char* waveShortName(uint8_t w) {
    static constexpr const char* kWaves[4] = { "SIN", "SQS", "HLF", "SHF" };
    return kWaves[w & 3];
}

// 1988 Yamaha PortaSound PSS-480 "Music Station" Curated Hardware Palette
const juce::Colour kChassisTop      (0xFF252A34);
const juce::Colour kChassisMid      (0xFF1C2029);
const juce::Colour kChassisBot      (0xFF14171F);
const juce::Colour kRailDark        (0xFF11141B);
const juce::Colour kHeaderTop       (0xFF1C2029);
const juce::Colour kHeaderBot       (0xFF12151C);
const juce::Colour kConsoleWell     (0xFF191D26);
const juce::Colour kBorderHi        (0xFF434C5E);
const juce::Colour kBorderLo        (0xFF0B0D12);
const juce::Colour kTextBright      (0xFFF4F7FC);
const juce::Colour kTextSecondary   (0xFFB5C0D4);
const juce::Colour kTextMuted       (0xFF7D8A9F);
const juce::Colour kAccentCrimson   (0xFFEC4A3F);
const juce::Colour kAccentTeal      (0xFF20C8C8);
const juce::Colour kAccentAmber     (0xFFF5AD2E);
const juce::Colour kAccentSilver    (0xFFCBD4E4);
const juce::Colour kLedRedCore      (0xFFFF3629);
const juce::Colour kLedRedHot       (0xFFFFA58A);
const juce::Colour kLedRedDim       (0xFF270E11);
const juce::Colour kScopeCyan       (0xFF3BF0DE);
const juce::Colour kEmeraldOnline   (0xFF2EE082);

void drawRecessedScrew(juce::Graphics& g, float cx, float cy) {
    g.setColour(juce::Colour(0xFF0A0C10));
    g.fillEllipse(cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
    juce::ColourGradient sg(juce::Colour(0xFF3B4252), cx - 2.0f, cy - 2.0f,
                            juce::Colour(0xFF181C24), cx + 2.5f, cy + 2.5f, false);
    g.setGradientFill(sg);
    g.fillEllipse(cx - 3.0f, cy - 3.0f, 6.0f, 6.0f);
    g.setColour(juce::Colour(0xFF0C0F14));
    g.drawLine(cx - 1.8f, cy - 1.2f, cx + 1.8f, cy + 1.2f, 1.0f);
}

void drawStaticSpeakerCavity(juce::Graphics& g, juce::Rectangle<float> r, bool isLeft) {
    // Deep recessed outer frame
    g.setColour(juce::Colour(0xFF0B0D12));
    g.fillRoundedRectangle(r.translated(0.0f, 1.5f), 8.0f);
    juce::ColourGradient bezel(juce::Colour(0xFF2D3342), r.getX(), r.getY(),
                               juce::Colour(0xFF141821), r.getX(), r.getBottom(), false);
    g.setGradientFill(bezel);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(juce::Colour(0xFF3D4659));
    g.drawRoundedRectangle(r, 8.0f, 1.0f);

    // Deep acoustic cavity
    const auto well = r.reduced(5.5f);
    juce::ColourGradient cav(juce::Colour(0xFF0B0E14), well.getX(), well.getY(),
                             juce::Colour(0xFF141923), well.getX(), well.getBottom(), false);
    g.setGradientFill(cav);
    g.fillRoundedRectangle(well, 5.0f);

    // Subtle metallic driver cone silhouette behind slats
    const auto coneC = well.getCentre().translated(0.0f, 8.0f);
    g.setColour(juce::Colour(0xFF07090D));
    g.fillEllipse(coneC.x - 42.0f, coneC.y - 42.0f, 84.0f, 84.0f);
    g.setColour(juce::Colour(0xFF1F2634));
    g.drawEllipse(coneC.x - 42.0f, coneC.y - 42.0f, 84.0f, 84.0f, 2.0f);
    g.setColour(juce::Colour(0xFF141924));
    g.drawEllipse(coneC.x - 31.0f, coneC.y - 31.0f, 62.0f, 62.0f, 1.2f);
    g.drawEllipse(coneC.x - 21.0f, coneC.y - 21.0f, 42.0f, 42.0f, 1.0f);

    // Shimmering center dust-cap dome
    juce::ColourGradient dome(juce::Colour(0xFF353E52), coneC.x - 5.0f, coneC.y - 5.0f,
                              juce::Colour(0xFF0D1017), coneC.x + 10.0f, coneC.y + 10.0f, true);
    g.setGradientFill(dome);
    g.fillEllipse(coneC.x - 13.0f, coneC.y - 13.0f, 26.0f, 26.0f);

    // Sculpted chamfered acoustic grille slats (authentic 1988 PortaSound louvres)
    g.saveState();
    g.reduceClipRegion(well.reduced(2.0f).toNearestInt());
    for (float y = well.getY() + 27.0f; y < well.getBottom() - 7.0f; y += 6.8f) {
        // Dark slot opening
        g.setColour(juce::Colour(0xFF06080C).withAlpha(0.86f));
        g.fillRect(well.getX() + 4.0f, y, well.getWidth() - 8.0f, 3.0f);
        // Chamfered ABS bar top edge catchlight
        g.setColour(juce::Colour(0xFF323A4B).withAlpha(0.72f));
        g.fillRect(well.getX() + 4.0f, y + 3.0f, well.getWidth() - 8.0f, 1.3f);
        // Bar body
        g.setColour(juce::Colour(0xFF1A1F2A).withAlpha(0.80f));
        g.fillRect(well.getX() + 4.0f, y + 4.3f, well.getWidth() - 8.0f, 2.5f);
    }
    // 3 structural acoustic grille ribs
    for (int i = 1; i <= 3; ++i) {
        const float rx = well.getX() + well.getWidth() * (i / 4.0f);
        g.setColour(juce::Colour(0xFF252C3A).withAlpha(0.82f));
        g.fillRect(rx - 1.2f, well.getY() + 26.0f, 2.4f, well.getHeight() - 32.0f);
    }
    g.restoreState();

    // Brushed metallic speaker nameplate at top of grille
    const auto plaque = well.withHeight(21.0f).reduced(4.0f, 3.0f);
    juce::ColourGradient pGrad(juce::Colour(0xFF282F3D), plaque.getX(), plaque.getY(),
                               juce::Colour(0xFF181D27), plaque.getX(), plaque.getBottom(), false);
    g.setGradientFill(pGrad);
    g.fillRoundedRectangle(plaque, 3.0f);
    g.setColour(juce::Colour(0xFF424C60));
    g.drawRoundedRectangle(plaque, 3.0f, 0.8f);

    g.setColour(isLeft ? kAccentCrimson : kAccentTeal);
    g.fillRoundedRectangle(plaque.getX() + 4.0f, plaque.getCentreY() - 2.0f, 4.0f, 4.0f, 2.0f);
    g.fillRoundedRectangle(plaque.getRight() - 8.0f, plaque.getCentreY() - 2.0f, 4.0f, 4.0f, 2.0f);

    g.setFont(makeFont(8.5f, true));
    g.setColour(kAccentSilver);
    g.drawText(isLeft ? "STEREO L" : "STEREO R", plaque.toNearestInt(), juce::Justification::centred);
}

void drawStaticConsoleFrame(juce::Graphics& g, juce::Rectangle<float> r,
                            const juce::String& title, const juce::String& subtitle,
                            juce::Colour stripeCol) {
    // Soft drop shadow
    g.setColour(juce::Colour(0xFF0A0C11));
    g.fillRoundedRectangle(r.translated(0.0f, 1.5f), 8.0f);

    // Console faceplate
    juce::ColourGradient cg(juce::Colour(0xFF1E232E), r.getX(), r.getY(),
                            juce::Colour(0xFF161A23), r.getX(), r.getBottom(), false);
    g.setGradientFill(cg);
    g.fillRoundedRectangle(r, 8.0f);

    // Top chamfer light & outer outline
    g.setColour(juce::Colour(0xFF343D4F));
    g.drawRoundedRectangle(r, 8.0f, 1.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 8.0f, r.getRight() - 8.0f);

    // Signature 1988 Yamaha silkscreen color banner bar
    g.setColour(stripeCol);
    g.fillRoundedRectangle(r.getX() + 9.0f, r.getY() + 7.5f, 18.0f, 5.0f, 2.0f);

    g.setFont(makeFont(10.5f, true));
    g.setColour(kTextBright);
    g.drawText(title, static_cast<int>(r.getX() + 33.0f), static_cast<int>(r.getY() + 3.0f),
               static_cast<int>(r.getWidth() - 80.0f), 15, juce::Justification::centredLeft);

    if (subtitle.isNotEmpty()) {
        g.setFont(makeFont(8.0f, true, true));
        g.setColour(stripeCol.withAlpha(0.85f));
        g.drawText(subtitle, static_cast<int>(r.getRight() - 78.0f), static_cast<int>(r.getY() + 4.0f),
                   69, 13, juce::Justification::centredRight);
    }

    // Silkscreen hairline rule
    g.setColour(stripeCol.withAlpha(0.35f));
    g.fillRect(r.getX() + 9.0f, r.getY() + 22.0f, r.getWidth() - 18.0f, 1.2f);
}

} // namespace

void PSS480Panel::MachinedKnobLookAndFeel::drawRotarySlider(
    juce::Graphics& g, int x, int y, int width, int height,
    float sliderPosProportional, float rotaryStartAngle,
    float rotaryEndAngle, juce::Slider& slider) {

    const auto bounds = juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                               static_cast<float>(width), static_cast<float>(height)).reduced(2.0f);
    const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);
    const auto fillCol = slider.findColour(juce::Slider::rotarySliderFillColourId);

    // Recessed track arc
    juce::Path bgArc;
    bgArc.addCentredArc(centre.x, centre.y, radius - 1.2f, radius - 1.2f,
                        0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(juce::Colour(0xFF282F3D));
    g.strokePath(bgArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Glowing value arc
    juce::Path valArc;
    valArc.addCentredArc(centre.x, centre.y, radius - 1.2f, radius - 1.2f,
                         0.0f, rotaryStartAngle, angle, true);
    g.setColour(fillCol.withAlpha(0.28f));
    g.strokePath(valArc, juce::PathStrokeType(4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(fillCol);
    g.strokePath(valArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Machined dark aluminum knob skirt + top cap
    const float capR = radius - 4.2f;
    g.setColour(juce::Colour(0xFF090B10));
    g.fillEllipse(centre.x - capR, centre.y - capR + 1.5f, capR * 2.0f, capR * 2.0f);

    juce::ColourGradient capGrad(juce::Colour(0xFF475064), centre.x - capR * 0.45f, centre.y - capR * 0.65f,
                                 juce::Colour(0xFF181C25), centre.x + capR * 0.5f, centre.y + capR * 0.7f, false);
    g.setGradientFill(capGrad);
    g.fillEllipse(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);

    // Concentric machined top highlight ring
    g.setColour(juce::Colour(0xFF636E85).withAlpha(0.65f));
    g.drawEllipse(centre.x - capR + 0.6f, centre.y - capR + 0.6f, (capR - 0.6f) * 2.0f, (capR - 0.6f) * 2.0f, 0.8f);

    // Crisp luminous indicator notch
    juce::Path pointer;
    pointer.addRoundedRectangle(-1.2f, -capR + 1.8f, 2.4f, capR * 0.56f, 1.0f);
    pointer.applyTransform(juce::AffineTransform::rotation(angle).translated(centre.x, centre.y));
    g.setColour(kTextBright);
    g.fillPath(pointer);
}

void PSS480Panel::MachinedKnobLookAndFeel::drawButtonBackground(
    juce::Graphics& g, juce::Button& button, const juce::Colour&,
    bool highlighted, bool down) {
    const auto r = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool on = button.getToggleState();
    juce::Colour topC = on ? juce::Colour(0xFF1A3A3D) : juce::Colour(0xFF2B3241);
    juce::Colour botC = on ? juce::Colour(0xFF102528) : juce::Colour(0xFF1C212C);
    if (highlighted) { topC = topC.brighter(0.15f); botC = botC.brighter(0.10f); }
    if (down)        { topC = topC.darker(0.12f);   botC = botC.darker(0.10f); }

    g.setColour(juce::Colour(0xFF080A0F));
    g.fillRoundedRectangle(r.translated(0.0f, 1.2f), 4.5f);
    juce::ColourGradient grad(topC, r.getX(), r.getY(), botC, r.getX(), r.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(r, 4.5f);

    g.setColour(on ? kScopeCyan.withAlpha(0.90f) : juce::Colour(0xFF495368));
    g.drawRoundedRectangle(r, 4.5f, on ? 1.25f : 0.95f);

    // Top subtle LED indicator dot
    const float cx = r.getCentreX();
    g.setColour(on ? kScopeCyan : juce::Colour(0xFF141821));
    g.fillRoundedRectangle(cx - 5.5f, r.getY() + 2.8f, 11.0f, 2.2f, 1.0f);
}

PSS480Panel::PSS480Panel(OpenPSS480AudioProcessor& processor)
    : processor_(processor) {
    setSize(kLogicalW, kLogicalH);
    setOpaque(true);

    auto setupKnob = [this](juce::Slider& s, juce::Colour accent, const juce::String& tip) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setLookAndFeel(&knobLaf_);
        s.setColour(juce::Slider::rotarySliderFillColourId, accent);
        s.setTooltip(tip);
        addAndMakeVisible(s);
    };

    setupKnob(masterSlider_, kAccentCrimson, "Master Output Volume");
    setupKnob(fmSlider_, kAccentAmber, "YM3420 FM Synth Mix Level");
    setupKnob(drumSlider_, kAccentTeal, "YM3419 RYP7 Drum Mix Level");

    lpfButton_.setButtonText("LPF");
    lpfButton_.setClickingTogglesState(true);
    lpfButton_.setLookAndFeel(&knobLaf_);
    lpfButton_.setColour(juce::TextButton::textColourOffId, kTextMuted);
    lpfButton_.setColour(juce::TextButton::textColourOnId, kScopeCyan);
    lpfButton_.setTooltip("Analog Output Low-Pass Reconstruction Filter");
    addAndMakeVisible(lpfButton_);

    masterAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "masterGain", masterSlider_);
    fmAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "fmMix", fmSlider_);
    drumAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.apvts, "drumMix", drumSlider_);
    lpfAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor_.apvts, "analogFilter", lpfButton_);

    buildChassisCache();
    buildLayout();
    refreshTelemetry();
}

PSS480Panel::~PSS480Panel() {
    masterSlider_.setLookAndFeel(nullptr);
    fmSlider_.setLookAndFeel(nullptr);
    drumSlider_.setLookAndFeel(nullptr);
    lpfButton_.setLookAndFeel(nullptr);
}

void PSS480Panel::buildChassisCache() {
    chassisCache_ = juce::Image(juce::Image::ARGB, kLogicalW, kLogicalH, true);
    juce::Graphics g(chassisCache_);

    // 1. Main matte charcoal-graphite ABS chassis body
    juce::ColourGradient bodyGrad(kChassisTop, 0.0f, 50.0f, kChassisBot, 0.0f, static_cast<float>(kLogicalH), false);
    bodyGrad.addColour(0.45, kChassisMid);
    g.setGradientFill(bodyGrad);
    g.fillRect(0, 0, kLogicalW, kLogicalH);

    // Subtle deterministic matte ABS texture grain + fine brushed top sheen
    {
        juce::Image::BitmapData bm(chassisCache_, juce::Image::BitmapData::readWrite);
        uint32_t rng = 0x50535334u;
        for (int y = 50; y < kLogicalH; ++y) {
            auto* row = bm.getLinePointer(y);
            for (int x = 14; x < kLogicalW - 14; ++x) {
                rng = rng * 1664525u + 1013904223u;
                const int delta = static_cast<int>((rng >> 29) & 0x07) - 3; // -3..+4 subtle grain
                uint8_t* px = row + x * bm.pixelStride;
                for (int c = 0; c < 3; ++c) {
                    const int v = std::clamp(static_cast<int>(px[c]) + delta, 0, 255);
                    px[c] = static_cast<uint8_t>(v);
                }
            }
        }
    }

    // 2. Sculpted dark anodized side end-cheeks (left & right chassis bumpers)
    auto drawEndCheek = [&](float x, bool isLeft) {
        juce::Rectangle<float> rail(x, 0.0f, 14.0f, static_cast<float>(kLogicalH));
        juce::ColourGradient rg(isLeft ? juce::Colour(0xFF282E3A) : juce::Colour(0xFF14171F),
                                rail.getX(), 0.0f,
                                isLeft ? juce::Colour(0xFF11141B) : juce::Colour(0xFF282E3A),
                                rail.getRight(), 0.0f, false);
        g.setGradientFill(rg);
        g.fillRect(rail);
        g.setColour(juce::Colour(0xFF080A0E));
        g.drawVerticalLine(static_cast<int>(isLeft ? rail.getRight() - 1.0f : rail.getX()), 50.0f, static_cast<float>(kLogicalH));
        g.setColour(juce::Colours::white.withAlpha(0.06f));
        g.drawVerticalLine(static_cast<int>(isLeft ? rail.getRight() : rail.getX() - 1.0f), 50.0f, static_cast<float>(kLogicalH));
        drawRecessedScrew(g, rail.getCentreX(), 76.0f);
        drawRecessedScrew(g, rail.getCentreX(), 474.0f);
        drawRecessedScrew(g, rail.getCentreX(), 648.0f);
    };
    drawEndCheek(0.0f, true);
    drawEndCheek(static_cast<float>(kLogicalW - 14), false);

    // 3. Brushed anodized Top Studio Header Bar (y = 0..50)
    juce::ColourGradient hdrGrad(kHeaderTop, 0.0f, 0.0f, kHeaderBot, 0.0f, 50.0f, false);
    g.setGradientFill(hdrGrad);
    g.fillRect(0.0f, 0.0f, static_cast<float>(kLogicalW), 50.0f);
    g.setColour(juce::Colours::white.withAlpha(0.03f));
    for (int y = 2; y < 48; y += 2) {
        g.drawHorizontalLine(y, 0.0f, static_cast<float>(kLogicalW));
    }

    // Iconic 1988 Yamaha tri-accent racing pinstripe beneath header
    g.setColour(kAccentCrimson);
    g.fillRect(0.0f, 48.0f, 414.0f, 2.5f);
    g.setColour(kAccentAmber);
    g.fillRect(414.0f, 48.0f, 412.0f, 2.5f);
    g.setColour(kAccentTeal);
    g.fillRect(826.0f, 48.0f, 414.0f, 2.5f);

    // Brand Emblem (geometric 3-bar harmonic emblem + crisp PortaSound typography)
    g.setColour(kAccentCrimson);
    g.fillRoundedRectangle(20.0f, 11.0f, 4.5f, 27.0f, 2.0f);
    g.setColour(kAccentAmber);
    g.fillRoundedRectangle(26.5f, 16.0f, 4.5f, 22.0f, 2.0f);
    g.setColour(kAccentTeal);
    g.fillRoundedRectangle(33.0f, 21.0f, 4.5f, 17.0f, 2.0f);

    g.setFont(makeFont(19.0f, true));
    g.setColour(kTextBright);
    g.drawFittedText("OPENAM-PSS480", 45, 7, 175, 22, juce::Justification::centredLeft, 1);

    g.setFont(makeFont(8.8f, true));
    g.setColour(kAccentAmber);
    g.drawText("PORTASOUND  |  MUSIC STATION", 46, 28, 175, 13, juce::Justification::centredLeft);

    // 4. Static Recessed Speaker Grilles (Left & Right)
    drawStaticSpeakerCavity(g, { 20.0f, 56.0f, 130.0f, 196.0f }, true);
    drawStaticSpeakerCavity(g, { 1090.0f, 56.0f, 130.0f, 196.0f }, false);

    // 5. Static Smoked-Acrylic Display Bay Outer Bezel
    const juce::Rectangle<float> bay(160.0f, 56.0f, 920.0f, 196.0f);
    g.setColour(juce::Colour(0xFF090B10));
    g.fillRoundedRectangle(bay.translated(0.0f, 2.0f), 10.0f);
    juce::ColourGradient bayBezel(juce::Colour(0xFF343C4E), bay.getX(), bay.getY(),
                                  juce::Colour(0xFF161A23), bay.getX(), bay.getBottom(), false);
    g.setGradientFill(bayBezel);
    g.fillRoundedRectangle(bay, 10.0f);
    g.setColour(juce::Colour(0xFF4B556C));
    g.drawRoundedRectangle(bay, 10.0f, 1.0f);

    // 6. Static Tactile Control Console Frames
    drawStaticConsoleFrame(g, { 20.0f, 260.0f, 312.0f, 230.0f },  "RHYTHM & ACCOMPANIMENT", "AUTO BASS",  kAccentTeal);
    drawStaticConsoleFrame(g, { 342.0f, 260.0f, 196.0f, 230.0f }, "DIGITAL EFFECTS",        "6 MODES",    kAccentCrimson);
    drawStaticConsoleFrame(g, { 548.0f, 260.0f, 368.0f, 230.0f }, "DIGITAL SYNTHESIZER",    "2-OP FM",    kAccentAmber);
    drawStaticConsoleFrame(g, { 926.0f, 260.0f, 294.0f, 230.0f }, "VOICE / RHYTHM SELECT",  "00 - 99",    kAccentSilver);

    // Outer subtle chamfer highlight
    g.setColour(juce::Colours::white.withAlpha(0.07f));
    g.drawRect(0.5f, 0.5f, static_cast<float>(kLogicalW - 1), static_cast<float>(kLogicalH - 1), 1.0f);
}

void PSS480Panel::buildLayout() {
    masterSlider_.setBounds(936, 3, 36, 34);
    fmSlider_.setBounds(984, 3, 36, 34);
    drumSlider_.setBounds(1032, 3, 36, 34);
    lpfButton_.setBounds(1082, 11, 44, 26);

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
                      ButtonKind kind, Accent acc,
                      int row = -1, int col = -1,
                      int ledLatch = -1, uint8_t ledMask = 0,
                      bool momentary = false,
                      IconGlyph icon = IconGlyph::None) {
        TactileButton b;
        b.bounds = { x, y, w, h };
        b.label = label;
        b.subLabel = sub;
        b.kind = kind;
        b.accent = acc;
        b.icon = icon;
        b.row = row;
        b.col = col;
        b.ledLatchIdx = ledLatch;
        b.ledBitMask = ledMask;
        b.momentaryHold = momentary;
        buttons_.push_back(b);
    };

    // --- Top Studio Header Utility Buttons (y = 11..38, h = 27) ---
    addBtn(510, 11, 78, 27, "LOAD ROM", "", ButtonKind::LoadRom,       Accent::Teal);
    addBtn(594, 11, 82, 27, "VOICES",   "", ButtonKind::VoiceBrowser,  Accent::Amber,   -1, -1, -1, 0, false, IconGlyph::ChevronDown);
    addBtn(682, 11, 90, 27, "RHYTHMS",  "", ButtonKind::RhythmBrowser, Accent::Teal,    -1, -1, -1, 0, false, IconGlyph::ChevronDown);
    addBtn(778, 11, 82, 27, "AUDITION", "", ButtonKind::TestChord,     Accent::Crimson, -1, -1, -1, 0, false, IconGlyph::NoteChord);
    addBtn(866, 11, 56, 27, "RESET",    "", ButtonKind::ResetHw,       Accent::Slate);

    // --- Section 1: RHYTHM & ACCOMPANIMENT (x = 20..332, w = 312) ---
    {
        const float sx = 28.0f;
        const float gap = 5.0f;
        const float w5 = (296.0f - gap * 4.0f) / 5.0f; // 55.2 px
        const float r1y = 290.0f, r2y = 354.0f, r3y = 418.0f;
        const float h1 = 57.0f, h2 = 57.0f, h3 = 59.0f;

        // Row 1: Rhythm Transport
        addBtn(sx + 0 * (w5 + gap), r1y, w5, h1, "START",  "STOP",   ButtonKind::PanelMatrix, Accent::Crimson, 8, 0, -5, 1, false, IconGlyph::PlayStop);
        addBtn(sx + 1 * (w5 + gap), r1y, w5, h1, "SYNC",   "START",  ButtonKind::PanelMatrix, Accent::Teal,    8, 1);
        addBtn(sx + 2 * (w5 + gap), r1y, w5, h1, "INTRO",  "FILL 1", ButtonKind::PanelMatrix, Accent::Teal,    8, 2);
        addBtn(sx + 3 * (w5 + gap), r1y, w5, h1, "FILL 2", "VAR",    ButtonKind::PanelMatrix, Accent::Teal,    8, 3);
        addBtn(sx + 4 * (w5 + gap), r1y, w5, h1, "ENDING", "CODA",   ButtonKind::PanelMatrix, Accent::Teal,    8, 4);

        // Row 2: Auto Bass Chord & Demo
        addBtn(sx + 0 * (w5 + gap), r2y, w5, h2, "ABC",    "OFF",    ButtonKind::PanelMatrix, Accent::Slate,   0, 5, 8, 0x20);
        addBtn(sx + 1 * (w5 + gap), r2y, w5, h2, "SINGLE", "FINGER", ButtonKind::PanelMatrix, Accent::Teal,    0, 6, 8, 0x40);
        addBtn(sx + 2 * (w5 + gap), r2y, w5, h2, "FINGER", "CHORD",  ButtonKind::PanelMatrix, Accent::Teal,    0, 7, 8, 0x80);
        addBtn(sx + 3 * (w5 + gap), r2y, w5, h2, "ACCOMP", "ON/OFF", ButtonKind::PanelMatrix, Accent::Teal,    7, 7, 11, 0x04);
        addBtn(sx + 4 * (w5 + gap), r2y, w5, h2, "DEMO",   "SONG",   ButtonKind::PanelMatrix, Accent::Amber,   1, 5);

        // Row 3: Tempo & System / MIDI Parameters
        addBtn(sx + 0 * (w5 + gap), r3y, w5, h3, "TEMPO",  "BPM",    ButtonKind::PanelMatrix, Accent::Silver,  7, 0);
        addBtn(sx + 1 * (w5 + gap), r3y, w5, h3, "TRANSP", "SYS 9",  ButtonKind::PanelMatrix, Accent::Slate,   7, 1);
        addBtn(sx + 2 * (w5 + gap), r3y, w5, h3, "TUNING", "SYS A",  ButtonKind::PanelMatrix, Accent::Slate,   7, 2);
        addBtn(sx + 3 * (w5 + gap), r3y, w5, h3, "MIDI CH","SYS C",  ButtonKind::PanelMatrix, Accent::Slate,   7, 4);
        addBtn(sx + 4 * (w5 + gap), r3y, w5, h3, "MIDI CTL","SYS E", ButtonKind::PanelMatrix, Accent::Slate,   7, 6);
    }

    // --- Section 2: DIGITAL EFFECTS (x = 342..538, w = 196) ---
    {
        const float sx = 350.0f;
        const float gapX = 6.0f;
        const float w2 = (180.0f - gapX) / 2.0f; // 87 px
        const float r1y = 290.0f, r2y = 354.0f, r3y = 418.0f;
        const float h1 = 57.0f, h2 = 57.0f, h3 = 59.0f;

        addBtn(sx,              r1y, w2, h1, "VIBRATO",   "CC 1",   ButtonKind::PanelMatrix, Accent::Crimson, 6, 0, 10, 0x01);
        addBtn(sx + w2 + gapX,  r1y, w2, h1, "SUSTAIN",   "CC 64",  ButtonKind::PanelMatrix, Accent::Crimson, 6, 1, 10, 0x02);
        addBtn(sx,              r2y, w2, h2, "DUET",      "2-VOICE",ButtonKind::PanelMatrix, Accent::Crimson, 6, 2, 10, 0x04);
        addBtn(sx + w2 + gapX,  r2y, w2, h2, "PORTA",     "GLIDE",  ButtonKind::PanelMatrix, Accent::Crimson, 6, 3, 10, 0x08);
        addBtn(sx,              r3y, w2, h3, "SYMPHONIC", "BBD ST", ButtonKind::PanelMatrix, Accent::Crimson, 6, 4, -2, 0x01);
        addBtn(sx + w2 + gapX,  r3y, w2, h3, "HARMONY",   "SOLO",   ButtonKind::PanelMatrix, Accent::Crimson, 6, 5, 10, 0x20);
    }

    // --- Section 3: DIGITAL SYNTHESIZER (x = 548..916, w = 368) ---
    {
        const float sx = 556.0f;
        const float gap = 5.0f;
        const float w6 = (352.0f - gap * 5.0f) / 6.0f; // 54.5 px
        const float r1y = 290.0f, r2y = 354.0f, r3y = 418.0f;
        const float h1 = 57.0f, h2 = 57.0f, h3 = 59.0f;

        // Row 1: 6 FM Parameter Selectors
        addBtn(sx + 0 * (w6 + gap), r1y, w6, h1, "ATTACK",  "0 / 1", ButtonKind::PanelMatrix, Accent::Amber, 5, 0);
        addBtn(sx + 1 * (w6 + gap), r1y, w6, h1, "DECAY",   "2 / 3", ButtonKind::PanelMatrix, Accent::Amber, 5, 1);
        addBtn(sx + 2 * (w6 + gap), r1y, w6, h1, "SPECTRM", "4 / 5", ButtonKind::PanelMatrix, Accent::Amber, 5, 2);
        addBtn(sx + 3 * (w6 + gap), r1y, w6, h1, "WAVE",    "6 FB",  ButtonKind::PanelMatrix, Accent::Amber, 5, 4);
        addBtn(sx + 4 * (w6 + gap), r1y, w6, h1, "MODUL.",  "7 DEP", ButtonKind::PanelMatrix, Accent::Amber, 5, 5);
        addBtn(sx + 5 * (w6 + gap), r1y, w6, h1, "LEVEL",   "8 OUT", ButtonKind::PanelMatrix, Accent::Amber, 5, 3);

        // Row 2: User Synth Memory Banks (STORE + Bank 1..5)
        addBtn(sx + 0 * (w6 + gap), r2y, w6, h2, "STORE", "WRITE", ButtonKind::StoreArm, Accent::Crimson, 4, 5, -3, 1);
        for (int b = 0; b < 5; ++b) {
            addBtn(sx + (b + 1) * (w6 + gap), r2y, w6, h2,
                   "BANK " + juce::String(b + 1), "USER b" + juce::String(b + 1),
                   ButtonKind::UserBank, Accent::Amber, 4, b, -4, static_cast<uint8_t>(b));
        }

        // Row 3: Hardware Data Entry Rocker Switches (Keyboard Matrix Row 10 cols 7 & 6)
        const float wDown = 131.0f;
        const float wMid  = 78.0f;
        const float wUp   = 131.0f;
        addBtn(sx,                               r3y, wDown, h3, "DOWN",  "VALUE / TEMPO", ButtonKind::KeyMatrix,      Accent::Silver, 10, 7, -1, 0, true,  IconGlyph::TriangleDown);
        addBtn(sx + wDown + 6.0f,                r3y, wMid,  h3, "RESET", "DEFAULT",       ButtonKind::KeyMatrixReset, Accent::Slate);
        addBtn(sx + wDown + 6.0f + wMid + 6.0f,  r3y, wUp,   h3, "UP",    "VALUE / TEMPO", ButtonKind::KeyMatrix,      Accent::Silver, 10, 6, -1, 0, true,  IconGlyph::TriangleUp);
    }

    // --- Section 4: VOICE / RHYTHM SELECT KEYPAD (x = 926..1220, w = 294) ---
    {
        const float sx = 934.0f;
        const float gap = 5.0f;
        const float r1y = 290.0f, r2y = 354.0f, r3y = 418.0f;
        const float h1 = 57.0f, h2 = 57.0f, h3 = 59.0f;

        // Row 1: Mode Selectors + Quick Prev/Next Steppers
        addBtn(sx,          r1y, 90.0f, h1, "VOICE",  "00 - 99", ButtonKind::PanelMatrix,   Accent::Crimson, 4, 7, 1, 0x80);
        addBtn(sx + 95.0f,  r1y, 90.0f, h1, "RHYTHM", "00 - 99", ButtonKind::PanelMatrix,   Accent::Teal,    4, 6, 0, 0x80);
        addBtn(sx + 190.0f, r1y, 41.0f, h1, "",       "PREV",    ButtonKind::StepVoiceDown, Accent::Slate,  -1, -1, -1, 0, false, IconGlyph::ArrowLeft);
        addBtn(sx + 236.0f, r1y, 42.0f, h1, "",       "NEXT",    ButtonKind::StepVoiceUp,   Accent::Slate,  -1, -1, -1, 0, false, IconGlyph::ArrowRight);

        // Row 2 & Row 3: Sculpted 0..4 and 5..9 Numeric Keypad
        const float wk = (278.0f - gap * 4.0f) / 5.0f; // 51.6 px
        for (int d = 0; d < 5; ++d) {
            addBtn(sx + d * (wk + gap), r2y, wk, h2, juce::String(d),     "", ButtonKind::PanelMatrix, Accent::Silver, 0, d);
            addBtn(sx + d * (wk + gap), r3y, wk, h3, juce::String(d + 5), "", ButtonKind::PanelMatrix, Accent::Silver, 1, d);
        }
    }
}

void PSS480Panel::buildKeyboardGeometry() {
    whiteKeys_.clear();
    blackKeys_.clear();

    keyboardWellRect_ = { 20.0f, 496.0f, 1200.0f, 174.0f };
    const float keyX0 = 28.0f;
    const float keyY0 = 516.0f;
    const float totalW = 1184.0f;
    const float whiteH = 146.0f;
    const float blackH = 88.0f;

    // 49 keys: MIDI 36 (C2) .. MIDI 84 (C6) -> 29 white keys, 20 black keys
    constexpr int kWhiteCount = 29;
    const float whiteW = totalW / static_cast<float>(kWhiteCount);
    const float blackW = whiteW * 0.62f;

    int whiteIdx = 0;
    for (int note = 36; note <= 84; ++note) {
        if (!isBlackMidiNote(note)) {
            KeyRect k;
            k.midiNote = note;
            k.isBlack = false;
            k.rect = { keyX0 + whiteIdx * whiteW, keyY0, whiteW - 1.3f, whiteH };
            whiteKeys_.push_back(k);
            ++whiteIdx;
        }
    }

    whiteIdx = 0;
    for (int note = 36; note <= 84; ++note) {
        if (!isBlackMidiNote(note)) {
            ++whiteIdx;
        } else {
            const int pc = note % 12;
            float offsetFactor = 0.0f;
            if (pc == 1 || pc == 6) offsetFactor = -0.07f;
            else if (pc == 3 || pc == 10) offsetFactor = 0.07f;

            const float cx = keyX0 + static_cast<float>(whiteIdx) * whiteW + offsetFactor * whiteW;
            KeyRect k;
            k.midiNote = note;
            k.isBlack = true;
            k.rect = { cx - blackW * 0.5f, keyY0, blackW, blackH };
            blackKeys_.push_back(k);
        }
    }
}

void PSS480Panel::refreshTelemetry() {
    telemetry_ = processor_.getTelemetry();
    ++animFrame_;

    smoothMeterL_ = std::max(telemetry_.meterL, smoothMeterL_ * 0.84f);
    smoothMeterR_ = std::max(telemetry_.meterR, smoothMeterR_ * 0.84f);

    for (int i = 0; i < 11; ++i) {
        if ((telemetry_.activeDrumMask & (1u << i)) != 0) {
            drumGlow_[i] = 1.0f;
        } else {
            drumGlow_[i] *= 0.80f;
            if (drumGlow_[i] < 0.01f) drumGlow_[i] = 0.0f;
        }
    }

    if (storeArmed_) {
        if (--storeArmTicks_ <= 0) {
            storeArmed_ = false;
        }
    }
    if (toastTicks_ > 0) {
        --toastTicks_;
    }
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
    return false;
}

juce::Colour PSS480Panel::accentColour(Accent a) {
    switch (a) {
    case Accent::Crimson: return kAccentCrimson;
    case Accent::Teal:    return kAccentTeal;
    case Accent::Amber:   return kAccentAmber;
    case Accent::Silver:  return kAccentSilver;
    default:              return juce::Colour(0xFF67738A);
    }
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

void PSS480Panel::mouseMove(const juce::MouseEvent& e) {
    const auto p = e.position;
    const int hb = hitTestButton(p);
    const int hk = (hb < 0) ? hitTestKey(p) : -1;
    if (hb != hoveredBtnIdx_ || hk != hoveredMidiNote_) {
        hoveredBtnIdx_ = hb;
        hoveredMidiNote_ = hk;
        setMouseCursor((hb >= 0 || hk >= 0) ? juce::MouseCursor::PointingHandCursor
                                            : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PSS480Panel::mouseExit(const juce::MouseEvent&) {
    if (hoveredBtnIdx_ >= 0 || hoveredMidiNote_ >= 0) {
        hoveredBtnIdx_ = -1;
        hoveredMidiNote_ = -1;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PSS480Panel::mouseDown(const juce::MouseEvent& e) {
    const auto p = e.position;
    const int bIdx = hitTestButton(p);
    if (bIdx >= 0) {
        pressedBtnIdx_ = bIdx;
        handleButtonDown(bIdx);
        repaint();
        return;
    }

    const int note = hitTestKey(p);
    if (note >= 36 && note <= 84) {
        mouseHeldMidiNote_ = note;
        processor_.setKeyboardNote(note, true);
        repaint();
    }
}

void PSS480Panel::mouseDrag(const juce::MouseEvent& e) {
    if (pressedBtnIdx_ >= 0) return;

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

void PSS480Panel::mouseUp(const juce::MouseEvent&) {
    if (pressedBtnIdx_ >= 0) {
        handleButtonUp(pressedBtnIdx_);
        pressedBtnIdx_ = -1;
        repaint();
    }
    if (mouseHeldMidiNote_ >= 36) {
        processor_.setKeyboardNote(mouseHeldMidiNote_, false);
        mouseHeldMidiNote_ = -1;
        repaint();
    }
}

void PSS480Panel::handleButtonDown(int idx) {
    const auto& b = buttons_[idx];
    switch (b.kind) {
    case ButtonKind::PanelMatrix:
        if (b.momentaryHold) {
            processor_.setPanelButton(b.row, b.col, true);
        } else {
            processor_.pressPanelButtonPulse(b.row, b.col, 60);
        }
        break;
    case ButtonKind::KeyMatrix:
        if (b.momentaryHold) {
            processor_.setKeyMatrixButton(b.row, b.col, true);
        } else {
            processor_.pressKeyMatrixPulse(b.row, b.col, 120);
        }
        break;
    case ButtonKind::KeyMatrixReset:
        processor_.pressKeyMatrixPulse(10, 6, 95);
        processor_.pressKeyMatrixPulse(10, 7, 95);
        showStatusToast("Parameter reset to default");
        break;
    case ButtonKind::StoreArm:
        storeArmed_ = !storeArmed_;
        storeArmTicks_ = storeArmed_ ? 160 : 0;
        if (storeArmed_) {
            showStatusToast("STORE ARMED - Click BANK 1-5 to save current FM patch");
        } else {
            showStatusToast("Store cancelled");
        }
        break;
    case ButtonKind::UserBank:
        if (storeArmed_) {
            processor_.triggerStoreToBank(b.col);
            storeArmed_ = false;
            showStatusToast("Stored FM Synthesizer patch to User Bank " + juce::String(b.col + 1));
        } else {
            processor_.pressPanelButtonPulse(b.row, b.col, 60);
        }
        break;
    case ButtonKind::VoiceBrowser:
        openVoiceCatalogMenu();
        break;
    case ButtonKind::RhythmBrowser:
        openRhythmCatalogMenu();
        break;
    case ButtonKind::StepVoiceUp:
        if ((telemetry_.latches[0] & 0x80) != 0) {
            processor_.selectRhythmByNumber((telemetry_.rhythmNumber + 1) % 100);
        } else {
            const int nextV = (telemetry_.voiceNumber >= 100) ? 0 : ((telemetry_.voiceNumber + 1) % 100);
            processor_.selectVoiceByNumber(nextV);
        }
        break;
    case ButtonKind::StepVoiceDown:
        if ((telemetry_.latches[0] & 0x80) != 0) {
            processor_.selectRhythmByNumber((telemetry_.rhythmNumber + 99) % 100);
        } else {
            const int prevV = (telemetry_.voiceNumber >= 100) ? 99 : ((telemetry_.voiceNumber + 99) % 100);
            processor_.selectVoiceByNumber(prevV);
        }
        break;
    case ButtonKind::LoadRom:
        openRomChooser();
        break;
    case ButtonKind::TestChord:
        processor_.sendTestChord();
        break;
    case ButtonKind::ResetHw:
        openResetMenu();
        break;
    }
}

void PSS480Panel::handleButtonUp(int idx) {
    const auto& b = buttons_[idx];
    if (!b.momentaryHold) return;
    if (b.kind == ButtonKind::PanelMatrix) {
        processor_.setPanelButton(b.row, b.col, false);
    } else if (b.kind == ButtonKind::KeyMatrix) {
        processor_.setKeyMatrixButton(b.row, b.col, false);
    }
}

void PSS480Panel::openVoiceCatalogMenu() {
    juce::PopupMenu menu;
    menu.addSectionHeader("YAMAHA PSS-480 - 100 FACTORY FM VOICES");

    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        const int base = grp * 10;
        for (int i = 0; i < 10; ++i) {
            const int v = base + i;
            const bool active = (telemetry_.voiceNumber == v);
            sub.addItem(v + 1, pad2(v) + "  " + juce::String(pss480::kVoiceNames[v]), true, active);
        }
        menu.addSubMenu(pad2(base) + " - " + pad2(base + 9) + "  (" + juce::String(pss480::kVoiceNames[base]) + " ...)", sub);
    }

    menu.addSeparator();
    for (int b = 0; b < 5; ++b) {
        menu.addItem(101 + b, "User Synth Bank " + juce::String(b + 1) + " (b" + juce::String(b + 1) + ")",
                     true, telemetry_.voiceNumber == 100 + b);
    }

    menu.showMenuAsync(juce::PopupMenu::Options(), [this](int choice) {
        if (choice >= 1 && choice <= 100) {
            const int v = choice - 1;
            processor_.selectVoiceByNumber(v);
            if ((telemetry_.latches[0] & 0x80) != 0) {
                processor_.pressPanelButtonPulse(4, 7, 50);
            }
            showStatusToast("Voice " + pad2(v) + ": " + juce::String(pss480::kVoiceNames[v]));
        } else if (choice >= 101 && choice <= 105) {
            const int bank = choice - 101;
            processor_.pressPanelButtonPulse(4, bank, 60);
            showStatusToast("Recalled User Synth Bank " + juce::String(bank + 1));
        }
    });
}

void PSS480Panel::openRhythmCatalogMenu() {
    juce::PopupMenu menu;
    menu.addSectionHeader("YAMAHA PSS-480 - 100 RHYTHM STYLES");

    for (int grp = 0; grp < 10; ++grp) {
        juce::PopupMenu sub;
        const int base = grp * 10;
        for (int i = 0; i < 10; ++i) {
            const int r = base + i;
            const bool active = (telemetry_.rhythmNumber == r);
            sub.addItem(r + 1, pad2(r) + "  " + juce::String(pss480::kRhythmNames[r]), true, active);
        }
        menu.addSubMenu(pad2(base) + " - " + pad2(base + 9) + "  (" + juce::String(pss480::kRhythmNames[base]) + " ...)", sub);
    }

    menu.showMenuAsync(juce::PopupMenu::Options(), [this](int choice) {
        if (choice >= 1 && choice <= 100) {
            const int r = choice - 1;
            processor_.selectRhythmByNumber(r);
            showStatusToast("Rhythm " + pad2(r) + ": " + juce::String(pss480::kRhythmNames[r]));
        }
    });
}

void PSS480Panel::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Select Yamaha PSS-480 / PSS-580 ROM (.zip / .bin) or SysEx (.syx)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
        "*.zip;*.bin;*.rom;*.syx");

    auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser_->launchAsync(flags, [this](const juce::FileChooser& fc) {
        const auto file = fc.getResult();
        if (!file.existsAsFile()) return;
        juce::String msg;
        const bool ok = processor_.loadRomFile(file, msg);
        showStatusToast(msg, !ok);
    });
}

void PSS480Panel::openResetMenu() {
    juce::PopupMenu menu;
    menu.addItem(1, "Warm Reboot (Preserve 8 KB Battery SRAM)");
    menu.addItem(2, "Factory Cold Reset (Clear User Banks & SRAM)");
    menu.showMenuAsync(juce::PopupMenu::Options(), [this](int choice) {
        if (choice == 1) {
            processor_.resetHardware(false);
            showStatusToast("Warm reboot complete (CMOS SRAM preserved)");
        } else if (choice == 2) {
            processor_.resetHardware(true);
            showStatusToast("Factory cold reset complete");
        }
    });
}

void PSS480Panel::paint(juce::Graphics& g) {
    // 1. Blit pre-rendered matte ABS + brushed anodized hardware chassis
    g.drawImageAt(chassisCache_, 0, 0);

    // 2. Dynamic header status pill & stereo meters
    drawTopHeaderDynamic(g);
    drawStereoMeters(g, { 1134.0f, 9.0f, 86.0f, 30.0f });

    // 3. Dynamic stereo speaker acoustic energy glow
    drawSpeakerDynamic(g, { 20.0f, 56.0f, 130.0f, 196.0f }, smoothMeterL_, true);
    drawSpeakerDynamic(g, { 1090.0f, 56.0f, 130.0f, 196.0f }, smoothMeterR_, false);

    // 4. Smoked-acrylic center display bay (7-seg LEDs, OLED, Scope, 2-Op FM, RYP7)
    drawDisplayBay(g);

    // 5. All sculpted tactile buttons
    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        drawTactileButton(g, buttons_[i], i == hoveredBtnIdx_, i == pressedBtnIdx_);
    }

    // 6. Sculpted 49-key playable keyboard
    drawKeyboard(g);
}

void PSS480Panel::paintOverChildren(juce::Graphics& g) {
    g.setFont(makeFont(8.2f, true));
    g.setColour(kTextSecondary);
    g.drawText("MASTER", 932, 36, 44, 11, juce::Justification::centred);
    g.drawText("FM",     980, 36, 44, 11, juce::Justification::centred);
    g.drawText("DRUMS",  1028, 36, 44, 11, juce::Justification::centred);

    if (toastTicks_ > 0 && toastText_.isNotEmpty()) {
        const float alpha = std::min(1.0f, toastTicks_ / 20.0f);
        auto r = juce::Rectangle<float>(370.0f, 224.0f, 500.0f, 24.0f);
        g.setColour(juce::Colour(0xEE0D121A).withAlpha(alpha));
        g.fillRoundedRectangle(r, 6.0f);
        g.setColour((toastIsError_ ? kAccentCrimson : kScopeCyan).withAlpha(0.90f * alpha));
        g.drawRoundedRectangle(r, 6.0f, 1.2f);
        g.setFont(makeFont(11.0f, true));
        g.setColour(kTextBright.withAlpha(alpha));
        g.drawText(toastText_, r.toNearestInt(), juce::Justification::centred);
    }
}

void PSS480Panel::drawTopHeaderDynamic(juce::Graphics& g) const {
    // Unified recessed hardware & ROM status module (x = 230..500)
    const juce::Rectangle<float> pill(230.0f, 11.0f, 270.0f, 27.0f);
    g.setColour(juce::Colour(0xFF0E1219));
    g.fillRoundedRectangle(pill, 6.0f);

    const bool bothOnline = telemetry_.pgmLoaded && telemetry_.waveLoaded;
    const bool pgmOnly = telemetry_.pgmLoaded && !telemetry_.waveLoaded;
    const juce::Colour statusCol = bothOnline ? kEmeraldOnline : (pgmOnly ? kAccentAmber : kAccentCrimson);
    g.setColour(statusCol.withAlpha(0.45f));
    g.drawRoundedRectangle(pill, 6.0f, 1.0f);

    // Left segment: chip spec
    const auto leftHalf = pill.withWidth(104.0f);
    g.setColour(juce::Colour(0xFF191F2C));
    g.fillRoundedRectangle(leftHalf.reduced(1.5f), 4.5f);
    g.setFont(makeFont(8.5f, true, true));
    g.setColour(kAccentSilver);
    g.drawText("YM3420 + RYP7", leftHalf.withTrimmedBottom(11.0f).toNearestInt(), juce::Justification::centred);
    g.setFont(makeFont(7.8f, false, true));
    g.setColour(kTextMuted);
    g.drawText("65C02 1.375MHz", leftHalf.withTrimmedTop(12.0f).toNearestInt(), juce::Justification::centred);

    // Right segment: ROM LED & status
    const float ledCx = pill.getX() + 116.0f;
    const float ledCy = pill.getCentreY();
    g.setColour(statusCol.withAlpha(0.30f));
    g.fillEllipse(ledCx - 5.5f, ledCy - 5.5f, 11.0f, 11.0f);
    g.setColour(statusCol);
    g.fillEllipse(ledCx - 3.0f, ledCy - 3.0f, 6.0f, 6.0f);

    const juce::String romStr = bothOnline ? "XE418C00 + XE402A0"
                              : (pgmOnly ? "XE418C00 (NO WAVE)" : "DROP PSS-480 ROM");
    g.setFont(makeFont(9.5f, true, true));
    g.setColour(bothOnline ? kTextBright : statusCol);
    g.drawText(romStr, pill.withTrimmedLeft(126.0f).withTrimmedRight(6.0f).toNearestInt(),
               juce::Justification::centredLeft);
}

void PSS480Panel::drawSpeakerDynamic(juce::Graphics& g, juce::Rectangle<float> r, float level, bool isLeft) const {
    const float pulse = std::clamp(level * 1.45f, 0.0f, 1.0f);
    if (pulse < 0.03f) return;

    const auto well = r.reduced(7.5f);
    const auto coneC = well.getCentre().translated(0.0f, 8.0f);
    const float glowR = 44.0f + pulse * 10.0f;
    const juce::Colour glowCol = isLeft ? kAccentCrimson : kAccentTeal;

    juce::ColourGradient glow(glowCol.withAlpha(0.22f * pulse), coneC.x, coneC.y,
                              juce::Colours::transparentBlack, coneC.x + glowR, coneC.y, true);
    g.saveState();
    g.reduceClipRegion(well.withTrimmedTop(24.0f).toNearestInt());
    g.setGradientFill(glow);
    g.fillEllipse(coneC.x - glowR, coneC.y - glowR, glowR * 2.0f, glowR * 2.0f);
    g.restoreState();
}

void PSS480Panel::drawDisplayBay(juce::Graphics& g) const {
    const juce::Rectangle<float> glass(166.0f, 62.0f, 908.0f, 184.0f);

    // Smoked acrylic deep glass background
    juce::ColourGradient glassGrad(juce::Colour(0xFF0A0D13), glass.getX(), glass.getY(),
                                   juce::Colour(0xFF05070B), glass.getX(), glass.getBottom(), false);
    g.setGradientFill(glassGrad);
    g.fillRoundedRectangle(glass, 6.0f);

    // --- Pod 1: Authentic Red 7-Segment LED Module + OLED Patch Readout (x = 172..442) ---
    const juce::Rectangle<float> pod1(172.0f, 68.0f, 270.0f, 172.0f);
    g.setColour(juce::Colour(0xFF0D1119));
    g.fillRoundedRectangle(pod1, 5.0f);
    g.setColour(juce::Colour(0xFF232B3A));
    g.drawRoundedRectangle(pod1, 5.0f, 1.0f);

    const bool voiceLed = (telemetry_.latches[1] & 0x80) != 0;
    const bool rhythmLed = (telemetry_.latches[0] & 0x80) != 0;

    auto drawJewelLed = [&](float x, float y, const juce::String& text, bool on, juce::Colour col) {
        if (on) {
            g.setColour(col.withAlpha(0.35f));
            g.fillEllipse(x - 3.0f, y - 0.5f, 11.0f, 11.0f);
        }
        g.setColour(on ? col : juce::Colour(0xFF222836));
        g.fillEllipse(x, y + 2.5f, 5.2f, 5.2f);
        if (on) {
            g.setColour(juce::Colours::white.withAlpha(0.75f));
            g.fillEllipse(x + 1.2f, y + 3.5f, 1.8f, 1.8f);
        }
        g.setFont(makeFont(8.4f, true));
        g.setColour(on ? kTextBright : kTextMuted);
        g.drawText(text, static_cast<int>(x + 8.5f), static_cast<int>(y - 0.5f), 48, 11, juce::Justification::centredLeft);
    };

    drawJewelLed(182.0f, 72.0f, "VOICE",  voiceLed,  kAccentCrimson);
    drawJewelLed(234.0f, 72.0f, "RHYTHM", rhythmLed, kAccentTeal);

    g.setFont(makeFont(8.4f, true));
    g.setColour(kAccentAmber);
    g.drawText("TEMPO / DIGITAL SYNTH", 290, 71, 144, 11, juce::Justification::centred);

    // Left 2-digit GaAsP LED cavity (L1, L0)
    const juce::Rectangle<float> ledBoxL(180.0f, 86.0f, 98.0f, 64.0f);
    g.setColour(juce::Colour(0xFF060407));
    g.fillRoundedRectangle(ledBoxL, 4.0f);
    g.setColour(juce::Colour(0xFF33181D));
    g.drawRoundedRectangle(ledBoxL, 4.0f, 1.0f);
    drawSevenSegDigit(g, { 188.0f, 92.0f, 38.0f, 52.0f }, telemetry_.latches[1], false);
    drawSevenSegDigit(g, { 232.0f, 92.0f, 38.0f, 52.0f }, telemetry_.latches[0], false);

    // Right 3-digit GaAsP LED cavity (L6, L5, L4 + DP on L6 bit 7)
    const juce::Rectangle<float> ledBoxR(288.0f, 86.0f, 146.0f, 64.0f);
    g.setColour(juce::Colour(0xFF060407));
    g.fillRoundedRectangle(ledBoxR, 4.0f);
    g.setColour(juce::Colour(0xFF33181D));
    g.drawRoundedRectangle(ledBoxR, 4.0f, 1.0f);
    drawSevenSegDigit(g, { 296.0f, 92.0f, 38.0f, 52.0f }, telemetry_.latches[6], (telemetry_.latches[6] & 0x80) != 0);
    drawSevenSegDigit(g, { 342.0f, 92.0f, 38.0f, 52.0f }, telemetry_.latches[5], false);
    drawSevenSegDigit(g, { 386.0f, 92.0f, 38.0f, 52.0f }, telemetry_.latches[4], false);

    // OLED Patch / Rhythm / Synth Context Readout
    const juce::Rectangle<float> oled(180.0f, 158.0f, 254.0f, 74.0f);
    g.setColour(juce::Colour(0xFF070C13));
    g.fillRoundedRectangle(oled, 4.5f);
    g.setColour(kScopeCyan.withAlpha(0.28f));
    g.drawRoundedRectangle(oled, 4.5f, 1.0f);

    const juce::String vName(pss480::getVoiceName(telemetry_.voiceNumber));
    const juce::String rName(pss480::getRhythmName(telemetry_.rhythmNumber));
    const juce::String vCode = (telemetry_.voiceNumber >= 100)
                                   ? ("b" + juce::String(telemetry_.voiceNumber - 99))
                                   : pad2(telemetry_.voiceNumber);

    // Top badges inside OLED
    g.setFont(makeFont(8.5f, true, true));
    g.setColour(rhythmLed ? kAccentTeal : kAccentCrimson);
    g.drawText(rhythmLed ? "ACTIVE RHYTHM" : "ACTIVE VOICE", 188, 162, 120, 12, juce::Justification::centredLeft);

    auto bpmPill = juce::Rectangle<float>(362.0f, 161.0f, 64.0f, 14.0f);
    g.setColour(kAccentAmber.withAlpha(0.14f));
    g.fillRoundedRectangle(bpmPill, 3.0f);
    g.setColour(kAccentAmber.withAlpha(0.55f));
    g.drawRoundedRectangle(bpmPill, 3.0f, 0.8f);
    g.setFont(makeFont(8.5f, true, true));
    g.setColour(kAccentAmber);
    g.drawText("BPM " + pad3(telemetry_.tempoBpm), bpmPill.toNearestInt(), juce::Justification::centred);

    // Hero active name
    g.setFont(makeFont(16.0f, true));
    g.setColour(kTextBright);
    const juce::String heroLine = rhythmLed
                                      ? (pad2(telemetry_.rhythmNumber) + "  " + rName)
                                      : (vCode + "  " + vName);
    g.drawText(heroLine, 188, 177, 238, 22, juce::Justification::centredLeft, true);

    // Secondary context line (Synth param when DP lit on L6, else paired Rhythm/Voice)
    const bool inParamEdit = (telemetry_.latches[6] & 0x80) != 0;
    juce::String paramLine;
    if (inParamEdit) {
        const char pCh = decode7SegChar(telemetry_.latches[6]);
        if (pCh >= '0' && pCh <= '8') {
            paramLine = "SYNTH " + juce::String(pss480::kSynthParamNames[pCh - '0']);
        } else if (pCh == '9') {
            paramLine = "SYS 9: KEY TRANSPOSE";
        } else if (pCh == 'A') {
            paramLine = "SYS A: MASTER TUNING";
        } else if (pCh == 'b') {
            paramLine = "SYS b: ACCOMP VOLUME";
        } else if (pCh == 'C') {
            paramLine = "SYS C: MIDI CHANNEL";
        } else if (pCh == 'd') {
            paramLine = "SYS d: MIDI MODE";
        } else if (pCh == 'E') {
            paramLine = "SYS E: MIDI CONTROL";
        } else {
            paramLine = "DIGITAL SYNTH EDIT";
        }
    } else if (rhythmLed) {
        paramLine = "VOICE " + vCode + "  " + vName;
    } else {
        paramLine = "RHYTHM " + pad2(telemetry_.rhythmNumber) + "  " + rName;
    }

    g.setColour(juce::Colour(0xFF152030));
    g.drawHorizontalLine(204, 188.0f, 426.0f);
    g.setFont(makeFont(10.0f, true, true));
    g.setColour(inParamEdit ? kAccentAmber : kScopeCyan);
    g.drawText(paramLine, 188, 208, 238, 18, juce::Justification::centredLeft, true);

    // --- Pod 2: Oscilloscope & Visual 2-Op FM Engine (x = 450..782) ---
    drawOscilloscopeAndFm(g, { 450.0f, 68.0f, 332.0f, 172.0f });

    // --- Pod 3: YM3419 RYP7 11-Pad Drum Monitor & Status (x = 790..1068) ---
    drawRyp7AndStatus(g, { 790.0f, 68.0f, 278.0f, 172.0f });

    // Subtle smoked-acrylic diagonal top sheen over the whole display window
    g.saveState();
    g.reduceClipRegion(glass.toNearestInt());
    juce::Path sheen;
    sheen.startNewSubPath(glass.getX(), glass.getY());
    sheen.lineTo(glass.getRight(), glass.getY());
    sheen.lineTo(glass.getRight(), glass.getY() + 22.0f);
    sheen.lineTo(glass.getX(), glass.getY() + 48.0f);
    sheen.closeSubPath();
    juce::ColourGradient sheenGrad(juce::Colours::white.withAlpha(0.045f), glass.getX(), glass.getY(),
                                   juce::Colours::transparentWhite, glass.getX(), glass.getY() + 48.0f, false);
    g.setGradientFill(sheenGrad);
    g.fillPath(sheen);
    g.restoreState();
}

void PSS480Panel::drawSevenSegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool showDp) const {
    // Authentic vintage 5-degree LED slant transform around digit center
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
    const float t = 4.6f;
    const float gap = 1.6f;

    auto drawSeg = [&](const juce::Path& path, bool on) {
        if (on) {
            // Multi-layer GaAsP red LED optical bloom + hot core
            g.setColour(kLedRedCore.withAlpha(0.14f));
            g.strokePath(path, juce::PathStrokeType(6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(kLedRedCore.withAlpha(0.32f));
            g.strokePath(path, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(kLedRedCore);
            g.fillPath(path);
            g.setColour(kLedRedHot.withAlpha(0.55f));
            g.strokePath(path, juce::PathStrokeType(0.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        } else {
            g.setColour(kLedRedDim);
            g.fillPath(path);
        }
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
    drawSeg(hSeg(x + gap, y + t * 0.5f, w - 2.0f * gap),             (segMask & 0x01) != 0); // a
    drawSeg(vSeg(x + w - t * 0.5f, y + gap, halfH - 2.0f * gap),     (segMask & 0x02) != 0); // b
    drawSeg(vSeg(x + w - t * 0.5f, midY + gap, halfH - 2.0f * gap),  (segMask & 0x04) != 0); // c
    drawSeg(hSeg(x + gap, y + h - t * 0.5f, w - 2.0f * gap),         (segMask & 0x08) != 0); // d
    drawSeg(vSeg(x + t * 0.5f, midY + gap, halfH - 2.0f * gap),      (segMask & 0x10) != 0); // e
    drawSeg(vSeg(x + t * 0.5f, y + gap, halfH - 2.0f * gap),         (segMask & 0x20) != 0); // f
    drawSeg(hSeg(x + gap, midY, w - 2.0f * gap),                     (segMask & 0x40) != 0); // g

    g.restoreState();

    // Unslanted circular decimal point LED
    const float dpX = r.getRight() - 4.5f;
    const float dpY = r.getBottom() - 7.5f;
    if (showDp) {
        g.setColour(kLedRedCore.withAlpha(0.32f));
        g.fillEllipse(dpX - 3.0f, dpY - 3.0f, 11.0f, 11.0f);
        g.setColour(kLedRedCore);
        g.fillEllipse(dpX, dpY, 5.0f, 5.0f);
        g.setColour(kLedRedHot);
        g.fillEllipse(dpX + 1.2f, dpY + 1.2f, 2.2f, 2.2f);
    } else {
        g.setColour(kLedRedDim);
        g.fillEllipse(dpX, dpY, 5.0f, 5.0f);
    }
}

void PSS480Panel::drawMiniWaveIcon(juce::Graphics& g, juce::Rectangle<float> r, uint8_t waveIdx, juce::Colour col) const {
    g.setColour(juce::Colour(0xFF070A10));
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(col.withAlpha(0.25f));
    g.drawHorizontalLine(static_cast<int>(r.getCentreY()), r.getX() + 2.0f, r.getRight() - 2.0f);

    juce::Path p;
    const int steps = 28;
    const float midY = r.getCentreY();
    const float amp = r.getHeight() * 0.38f;
    for (int i = 0; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        const float ph = u * juce::MathConstants<float>::twoPi;
        float s = std::sin(ph);
        switch (waveIdx & 3) {
        case 0: break;                                            // Full Sine
        case 1: s = (s >= 0.0f) ? (s * s) : -(s * s); break;      // Squared Sine
        case 2: s = (ph < juce::MathConstants<float>::pi) ? s : 0.0f; break; // Half Sine
        case 3: s = (ph < juce::MathConstants<float>::pi) ? (s * s) : 0.0f; break; // Squared Half Sine
        }
        const float px = r.getX() + 2.0f + u * (r.getWidth() - 4.0f);
        const float py = midY - s * amp;
        if (i == 0) p.startNewSubPath(px, py);
        else        p.lineTo(px, py);
    }
    g.setColour(col);
    g.strokePath(p, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void PSS480Panel::drawOscilloscopeAndFm(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0B0F17));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colour(0xFF232B3A));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);

    // --- Top: Phosphor-Cyan Oscilloscope with subtle area gradient fill ---
    auto scopeR = r.withHeight(82.0f).reduced(7.0f, 6.0f);
    g.setColour(juce::Colour(0xFF05080D));
    g.fillRoundedRectangle(scopeR, 4.0f);
    g.setColour(juce::Colour(0xFF16202F));
    g.drawRoundedRectangle(scopeR, 4.0f, 0.8f);

    // Fine oscilloscope graticule
    const float midY = scopeR.getCentreY();
    g.setColour(kScopeCyan.withAlpha(0.08f));
    g.drawHorizontalLine(static_cast<int>(midY), scopeR.getX() + 2.0f, scopeR.getRight() - 2.0f);
    for (int i = 1; i < 6; ++i) {
        const float gx = scopeR.getX() + scopeR.getWidth() * (i / 6.0f);
        g.drawVerticalLine(static_cast<int>(gx), scopeR.getY() + 2.0f, scopeR.getBottom() - 2.0f);
    }

    // Rising zero-crossing trigger stabilization
    int trig = 0;
    for (int i = 1; i < 96; ++i) {
        if (telemetry_.scope[i - 1] <= 0.0f && telemetry_.scope[i] > 0.002f) {
            trig = i;
            break;
        }
    }
    const int drawSamples = 160;
    juce::Path wave;
    juce::Path area;
    for (int i = 0; i < drawSamples; ++i) {
        const float px = scopeR.getX() + (scopeR.getWidth() * i) / static_cast<float>(drawSamples - 1);
        const float s = std::clamp(telemetry_.scope[trig + i] * 1.48f, -1.0f, 1.0f);
        const float py = midY - s * (scopeR.getHeight() * 0.43f);
        if (i == 0) {
            wave.startNewSubPath(px, py);
            area.startNewSubPath(px, midY);
            area.lineTo(px, py);
        } else {
            wave.lineTo(px, py);
            area.lineTo(px, py);
        }
    }
    area.lineTo(scopeR.getRight(), midY);
    area.closeSubPath();

    juce::ColourGradient areaGrad(kScopeCyan.withAlpha(0.18f), scopeR.getX(), scopeR.getY(),
                                  kScopeCyan.withAlpha(0.02f), scopeR.getX(), scopeR.getBottom(), false);
    g.setGradientFill(areaGrad);
    g.fillPath(area);

    g.setColour(kScopeCyan.withAlpha(0.24f));
    g.strokePath(wave, juce::PathStrokeType(4.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(kScopeCyan);
    g.strokePath(wave, juce::PathStrokeType(1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setFont(makeFont(8.2f, true, true));
    g.setColour(kTextMuted);
    g.drawText("YM3420 + RYP7 SCOPE", scopeR.reduced(5.0f, 2.0f).withHeight(12.0f).toNearestInt(),
               juce::Justification::centredLeft);

    // --- Bottom: Visual 2-Op FM Signal Architecture ---
    auto fmR = r.withTrimmedTop(86.0f).reduced(7.0f, 4.0f);

    int bestVoice = 0;
    float bestScore = -1.0f;
    for (int v = 0; v < 12; ++v) {
        const auto& fv = telemetry_.fmVoices[v];
        const float score = (fv.keyOn ? 2.0f : 0.0f) + fv.carEnvLevel + fv.modEnvLevel * 0.5f;
        if (score > bestScore) {
            bestScore = score;
            bestVoice = v;
        }
    }
    const auto& fv = telemetry_.fmVoices[bestVoice];

    const auto modBox = juce::Rectangle<float>(fmR.getX(), fmR.getY(), 144.0f, 52.0f);
    const auto carBox = juce::Rectangle<float>(fmR.getRight() - 144.0f, fmR.getY(), 144.0f, 52.0f);

    auto drawOpCard = [&](juce::Rectangle<float> box, const juce::String& title,
                          uint8_t waveIdx, uint8_t mul, uint8_t tl, int fb,
                          float envLevel, juce::Colour col) {
        g.setColour(juce::Colour(0xFF101622));
        g.fillRoundedRectangle(box, 4.5f);
        g.setColour(col.withAlpha(0.50f));
        g.drawRoundedRectangle(box, 4.5f, 1.0f);

        g.setFont(makeFont(8.5f, true, true));
        g.setColour(col);
        g.drawText(title, box.reduced(6.0f, 3.0f).withHeight(11.0f).toNearestInt(), juce::Justification::centredLeft);

        // Mini real-time vector waveform icon on right side of OP header
        drawMiniWaveIcon(g, { box.getRight() - 38.0f, box.getY() + 4.0f, 32.0f, 16.0f }, waveIdx, col);

        // Clean ASCII-only spec readout (zero mojibake!)
        juce::String spec = juce::String(waveShortName(waveIdx)) + "  x" + juce::String(static_cast<int>(mul))
                          + "  TL" + pad2(static_cast<int>(tl));
        if (fb >= 0) {
            spec += "  FB" + juce::String(fb);
        }
        g.setFont(makeFont(9.2f, true, true));
        g.setColour(kTextBright);
        g.drawText(spec, box.reduced(6.0f, 0.0f).withTrimmedTop(21.0f).withHeight(14.0f).toNearestInt(),
                   juce::Justification::centredLeft);

        // Smooth animated gradient EG level bar
        const auto barBg = box.reduced(6.0f, 0.0f).withTop(box.getBottom() - 11.0f).withHeight(6.0f);
        g.setColour(juce::Colour(0xFF1A2231));
        g.fillRoundedRectangle(barBg, 2.5f);
        if (envLevel > 0.005f) {
            const auto fillW = barBg.getWidth() * std::clamp(envLevel, 0.0f, 1.0f);
            juce::ColourGradient egGrad(col.darker(0.25f), barBg.getX(), barBg.getY(),
                                        col.brighter(0.25f), barBg.getX() + fillW, barBg.getY(), false);
            g.setGradientFill(egGrad);
            g.fillRoundedRectangle(barBg.withWidth(fillW), 2.5f);
        }
    };

    drawOpCard(modBox, "OP1 MOD", fv.modWave, fv.modMul, fv.modTl, fv.feedback, fv.modEnvLevel, kAccentAmber);
    drawOpCard(carBox, "OP2 CAR", fv.carWave, fv.carMul, fv.carTl, -1,          fv.carEnvLevel, kScopeCyan);

    // Glowing FM Routing Arrow (OP1 -> OP2)
    const float ay = modBox.getCentreY();
    g.setColour(kAccentAmber.withAlpha(0.90f));
    g.drawLine(modBox.getRight() + 3.0f, ay, carBox.getX() - 6.0f, ay, 2.0f);
    juce::Path arrow;
    arrow.addTriangle(carBox.getX() - 2.0f, ay, carBox.getX() - 10.0f, ay - 4.5f, carBox.getX() - 10.0f, ay + 4.5f);
    g.fillPath(arrow);

    // 12-Voice FM Polyphony Strip
    const auto polyR = fmR.withTop(fmR.getBottom() - 18.0f);
    g.setFont(makeFont(8.5f, true, true));
    g.setColour(kTextSecondary);
    g.drawText("FM POLY " + pad2(telemetry_.activeFmVoices) + "/12",
               polyR.withWidth(86.0f).toNearestInt(), juce::Justification::centredLeft);

    const float dotX0 = polyR.getX() + 90.0f;
    const float dotW = (polyR.getWidth() - 90.0f) / 12.0f;
    for (int v = 0; v < 12; ++v) {
        const auto& voice = telemetry_.fmVoices[v];
        const float lvl = std::clamp(voice.carEnvLevel, 0.0f, 1.0f);
        const auto dr = juce::Rectangle<float>(dotX0 + v * dotW + 1.5f, polyR.getY() + 3.0f, dotW - 3.0f, 11.0f);
        if (voice.keyOn || lvl > 0.03f) {
            const auto vc = voice.keyOn ? kScopeCyan : kAccentAmber.withAlpha(0.4f + 0.6f * lvl);
            g.setColour(vc.withAlpha(0.25f));
            g.fillRoundedRectangle(dr.expanded(1.0f), 2.5f);
            g.setColour(vc);
        } else {
            g.setColour(juce::Colour(0xFF1A2130));
        }
        g.fillRoundedRectangle(dr, 2.0f);
    }
}

void PSS480Panel::drawRyp7AndStatus(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0B0F17));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colour(0xFF232B3A));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);

    g.setFont(makeFont(8.5f, true, true));
    g.setColour(kAccentTeal);
    g.drawText("YM3419 RYP7 - 11 PCM DRUMS", r.reduced(8.0f, 5.0f).withHeight(12.0f).toNearestInt(),
               juce::Justification::centredLeft);

    // 4x3 sculpted drum pad matrix
    const float gx = r.getX() + 8.0f;
    const float gy = r.getY() + 21.0f;
    const float gap = 4.0f;
    const float cw = (r.getWidth() - 16.0f - gap * 3.0f) / 4.0f;
    const float ch = 27.0f;

    static constexpr int kPadOrder[11] = { 9, 1, 0, 5, 2, 3, 4, 10, 6, 7, 8 };
    for (int idx = 0; idx < 11; ++idx) {
        const int waveIdx = kPadOrder[idx];
        const int col = idx % 4;
        const int row = idx / 4;
        const juce::Rectangle<float> pr(gx + col * (cw + gap), gy + row * (ch + gap), cw, ch);
        const float glow = drumGlow_[waveIdx];

        // Category accent: Kick/Snare/Rim/Clap = Amber-Crimson, Hats/Cym = Cyan, Toms/Cowb = Teal
        const juce::Colour padCol = (row == 0) ? kAccentAmber : (row == 1 ? kScopeCyan : kAccentTeal);

        g.setColour(glow > 0.05f ? padCol.withAlpha(0.22f + 0.50f * glow) : juce::Colour(0xFF121722));
        g.fillRoundedRectangle(pr, 3.5f);

        // Top hit LED strip on each drum pad
        g.setColour(glow > 0.05f ? padCol : padCol.withAlpha(0.18f));
        g.fillRoundedRectangle(pr.getX() + 5.0f, pr.getY() + 2.5f, pr.getWidth() - 10.0f, 2.2f, 1.0f);

        g.setColour(glow > 0.05f ? padCol : juce::Colour(0xFF242D3E));
        g.drawRoundedRectangle(pr, 3.5f, glow > 0.05f ? 1.2f : 0.8f);

        g.setFont(makeFont(8.8f, true, true));
        g.setColour(glow > 0.05f ? kTextBright : kTextSecondary);
        g.drawText(pss480::kRyp7DrumNames[waveIdx], pr.withTrimmedTop(3.0f).toNearestInt(), juce::Justification::centred);
    }

    // 12th slot: Wave ROM Badge
    {
        const juce::Rectangle<float> pr(gx + 3 * (cw + gap), gy + 2 * (ch + gap), cw, ch);
        const juce::Colour rc = telemetry_.waveLoaded ? kEmeraldOnline : kAccentCrimson;
        g.setColour(rc.withAlpha(0.10f));
        g.fillRoundedRectangle(pr, 3.5f);
        g.setColour(rc.withAlpha(0.55f));
        g.drawRoundedRectangle(pr, 3.5f, 1.0f);
        g.setFont(makeFont(8.4f, true, true));
        g.setColour(rc);
        g.drawText(telemetry_.waveLoaded ? "128KB OK" : "NO WAVE", pr.toNearestInt(), juce::Justification::centred);
    }

    // Bottom 2x2 Hardware Status Chips
    const auto statR = juce::Rectangle<float>(r.getX() + 8.0f, r.getBottom() - 55.0f, r.getWidth() - 16.0f, 47.0f);
    const float sw = (statR.getWidth() - 6.0f) * 0.5f;
    const float sh = 21.0f;

    auto drawStatusChip = [&](float x, float y, float w, float h,
                              const juce::String& label, bool active, juce::Colour col) {
        const juce::Rectangle<float> cr(x, y, w, h);
        g.setColour(active ? col.withAlpha(0.18f) : juce::Colour(0xFF111621));
        g.fillRoundedRectangle(cr, 3.5f);
        g.setColour(active ? col.withAlpha(0.85f) : juce::Colour(0xFF252E3E));
        g.drawRoundedRectangle(cr, 3.5f, 1.0f);

        if (active) {
            g.setColour(col.withAlpha(0.32f));
            g.fillEllipse(cr.getX() + 3.5f, cr.getCentreY() - 5.0f, 10.0f, 10.0f);
        }
        g.setColour(active ? col : juce::Colour(0xFF343D4F));
        g.fillEllipse(cr.getX() + 6.0f, cr.getCentreY() - 2.5f, 5.0f, 5.0f);

        g.setFont(makeFont(8.5f, true, true));
        g.setColour(active ? kTextBright : kTextMuted);
        g.drawText(label, cr.withTrimmedLeft(15.0f).toNearestInt(), juce::Justification::centredLeft);
    };

    const bool symphOn = telemetry_.stereoSymphonic || ((telemetry_.latches[10] & 0x10) != 0);
    const bool abcSingle = (telemetry_.latches[8] & 0x40) != 0;
    const bool abcFinger = (telemetry_.latches[8] & 0x80) != 0;
    const juce::String abcText = abcFinger ? "ABC: FINGERED" : (abcSingle ? "ABC: SINGLE" : "ABC: OFF");

    drawStatusChip(statR.getX(),             statR.getY(),        sw, sh, "SYMPHONIC BBD", symphOn, kAccentCrimson);
    drawStatusChip(statR.getX() + sw + 6.0f, statR.getY(),        sw, sh, telemetry_.rhythmPlaying ? "RHYTHM: RUN" : "RHYTHM: STOP", telemetry_.rhythmPlaying, kAccentTeal);
    drawStatusChip(statR.getX(),             statR.getY() + 25.0f, sw, sh, abcText, abcSingle || abcFinger, kAccentAmber);
    drawStatusChip(statR.getX() + sw + 6.0f, statR.getY() + 25.0f, sw, sh, storeArmed_ ? "STORE ARMED!" : "SRAM 8KB OK", storeArmed_ || telemetry_.pgmLoaded, storeArmed_ ? kAccentCrimson : kEmeraldOnline);
}

void PSS480Panel::drawTactileButton(juce::Graphics& g, const TactileButton& b, bool hovered, bool pressed) const {
    const auto acc = accentColour(b.accent);
    const bool ledLit = isButtonLedLit(b);
    const bool isHeaderBtn = (b.bounds.getY() < 48.0f);
    const auto r = pressed ? b.bounds.translated(0.0f, 1.2f) : b.bounds;

    // Deep recessed switch well shadow
    g.setColour(juce::Colour(0xFF080A0F));
    g.fillRoundedRectangle(b.bounds.expanded(0.8f).translated(0.0f, 1.6f), isHeaderBtn ? 5.0f : 6.0f);

    // Sculpted keycap material colors
    juce::Colour topCol(0xFF353D4D);
    juce::Colour botCol(0xFF202531);
    if (b.kind == ButtonKind::PanelMatrix && b.row == 8 && b.col == 0) {
        topCol = juce::Colour(0xFFB5322C);
        botCol = juce::Colour(0xFF751B18);
    } else if (b.kind == ButtonKind::PanelMatrix && b.row == 1 && b.col == 5) {
        topCol = juce::Colour(0xFFB0781F);
        botCol = juce::Colour(0xFF734B11);
    } else if (b.kind == ButtonKind::StoreArm && storeArmed_) {
        topCol = juce::Colour(0xFFC42D27);
        botCol = juce::Colour(0xFF821916);
    } else if (isHeaderBtn) {
        topCol = juce::Colour(0xFF2B3241);
        botCol = juce::Colour(0xFF1C212C);
    }

    if (hovered) {
        topCol = topCol.brighter(0.16f);
        botCol = botCol.brighter(0.11f);
    }
    if (pressed) {
        topCol = topCol.darker(0.14f);
        botCol = botCol.darker(0.10f);
    }

    juce::ColourGradient capGrad(topCol, r.getX(), r.getY(), botCol, r.getX(), r.getBottom(), false);
    g.setGradientFill(capGrad);
    g.fillRoundedRectangle(r, isHeaderBtn ? 4.5f : 5.5f);

    // Subtle concave inner keyface depression (gives real physical Yamaha keycap feel)
    if (!isHeaderBtn) {
        const auto face = r.reduced(2.5f, 2.5f);
        juce::ColourGradient concave(botCol.withAlpha(0.30f), face.getX(), face.getY(),
                                     topCol.withAlpha(0.22f), face.getX(), face.getBottom(), false);
        g.setGradientFill(concave);
        g.fillRoundedRectangle(face, 3.8f);
    }

    // Top specular edge highlight
    g.setColour(juce::Colours::white.withAlpha(pressed ? 0.05f : 0.14f));
    g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 4.0f, r.getRight() - 4.0f);

    // Border (glowing accent when active)
    g.setColour(ledLit ? acc.withAlpha(0.95f) : (hovered ? acc.withAlpha(0.80f) : juce::Colour(0xFF495368)));
    g.drawRoundedRectangle(r, isHeaderBtn ? 4.5f : 5.5f, ledLit ? 1.4f : 0.95f);

    if (!isHeaderBtn) {
        // Signature colored Yamaha bottom accent bar
        g.setColour(acc.withAlpha(ledLit ? 1.0f : 0.65f));
        g.fillRoundedRectangle(r.getX() + 6.0f, r.getBottom() - 4.6f, r.getWidth() - 12.0f, 2.3f, 1.1f);
    }

    // Hardware recessed LED lens (if button owns an LED)
    const bool hasLed = (b.ledLatchIdx != -1);
    if (hasLed) {
        const float lx = r.getCentreX();
        const float ly = r.getY() + 7.5f;
        const juce::Colour ledCol = (b.accent == Accent::Teal) ? kScopeCyan
                                  : (b.accent == Accent::Amber ? kAccentAmber : kLedRedCore);
        if (ledLit) {
            g.setColour(ledCol.withAlpha(0.35f));
            g.fillRoundedRectangle(lx - 10.0f, ly - 3.6f, 20.0f, 7.2f, 3.2f);
            g.setColour(ledCol);
            g.fillRoundedRectangle(lx - 6.5f, ly - 1.8f, 13.0f, 3.6f, 1.6f);
            g.setColour(juce::Colours::white.withAlpha(0.65f));
            g.fillRoundedRectangle(lx - 3.5f, ly - 0.9f, 7.0f, 1.4f, 0.7f);
        } else {
            g.setColour(juce::Colour(0xFF131720));
            g.fillRoundedRectangle(lx - 6.5f, ly - 1.8f, 13.0f, 3.6f, 1.6f);
            g.setColour(juce::Colour(0xFF2A3140));
            g.drawRoundedRectangle(lx - 6.5f, ly - 1.8f, 13.0f, 3.6f, 1.6f, 0.6f);
        }
    }

    // Crisp vector icon glyphs + typography
    if (isHeaderBtn) {
        g.setFont(makeFont(9.6f, true));
        g.setColour(kTextBright);
        if (b.icon == IconGlyph::ChevronDown) {
            g.drawText(b.label, r.withTrimmedRight(14.0f).toNearestInt(), juce::Justification::centred);
            const float cx = r.getRight() - 11.0f;
            const float cy = r.getCentreY() + 0.5f;
            juce::Path chev;
            chev.startNewSubPath(cx - 3.5f, cy - 1.8f);
            chev.lineTo(cx, cy + 2.2f);
            chev.lineTo(cx + 3.5f, cy - 1.8f);
            g.setColour(acc);
            g.strokePath(chev, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        } else if (b.icon == IconGlyph::NoteChord) {
            g.drawText(b.label, r.withTrimmedLeft(12.0f).toNearestInt(), juce::Justification::centred);
            const float nx = r.getX() + 11.0f;
            const float ny = r.getCentreY();
            g.setColour(acc);
            g.fillEllipse(nx - 2.5f, ny + 1.0f, 5.0f, 3.8f);
            g.drawLine(nx + 2.0f, ny + 2.2f, nx + 2.0f, ny - 5.5f, 1.4f);
            g.drawLine(nx + 2.0f, ny - 5.5f, nx + 5.5f, ny - 3.8f, 1.4f);
        } else {
            g.drawText(b.label, r.toNearestInt(), juce::Justification::centred);
        }
    } else if (b.icon == IconGlyph::ArrowLeft || b.icon == IconGlyph::ArrowRight) {
        const float cx = r.getCentreX();
        const float cy = r.getY() + 18.0f;
        juce::Path tri;
        if (b.icon == IconGlyph::ArrowLeft) {
            tri.addTriangle(cx - 5.0f, cy, cx + 4.0f, cy - 5.5f, cx + 4.0f, cy + 5.5f);
        } else {
            tri.addTriangle(cx + 5.0f, cy, cx - 4.0f, cy - 5.5f, cx - 4.0f, cy + 5.5f);
        }
        g.setColour(kTextBright);
        g.fillPath(tri);
        g.setFont(makeFont(7.8f, true, true));
        g.setColour(kTextMuted);
        g.drawText(b.subLabel, r.withTrimmedTop(29.0f).withHeight(13.0f).toNearestInt(), juce::Justification::centred);
    } else if (b.icon == IconGlyph::TriangleDown || b.icon == IconGlyph::TriangleUp) {
        // Tactile rocker Data Entry switch (DOWN / UP) with balanced spacing
        const float cx = r.getCentreX();
        const float ty = r.getY() + 18.0f;
        const bool isDown = (b.icon == IconGlyph::TriangleDown);
        const float iconX = isDown ? (cx - 41.0f) : (cx - 32.0f);
        juce::Path tri;
        if (isDown) {
            tri.addTriangle(iconX - 5.0f, ty - 3.5f, iconX + 5.0f, ty - 3.5f, iconX, ty + 4.5f);
        } else {
            tri.addTriangle(iconX - 5.0f, ty + 4.5f, iconX + 5.0f, ty + 4.5f, iconX, ty - 3.5f);
        }
        g.setColour(kAccentAmber);
        g.fillPath(tri);

        g.setFont(makeFont(13.0f, true));
        g.setColour(kTextBright);
        g.drawText(b.label + (isDown ? " (-)" : " (+)"),
                   r.withTrimmedLeft(18.0f).withTrimmedTop(8.0f).withHeight(20.0f).toNearestInt(),
                   juce::Justification::centred);

        g.setFont(makeFont(8.2f, true, true));
        g.setColour(kTextSecondary);
        g.drawText(b.subLabel, r.withTrimmedTop(33.0f).withHeight(14.0f).toNearestInt(), juce::Justification::centred);
    } else if (b.subLabel.isEmpty()) {
        // Sculpted large keypad numerals (0..9)
        g.setFont(makeFont(19.0f, true, true));
        g.setColour(kTextBright);
        g.drawText(b.label, r.withTrimmedBottom(5.0f).toNearestInt(), juce::Justification::centred);
    } else {
        const float topPad = hasLed ? 15.0f : 12.0f;
        g.setFont(makeFont(b.label.length() >= 8 ? 9.5f : 10.2f, true));
        g.setColour(kTextBright);
        g.drawText(b.label, r.withTrimmedTop(topPad).withHeight(16.0f).toNearestInt(), juce::Justification::centred);

        g.setFont(makeFont(8.0f, true, true));
        g.setColour(ledLit ? kTextBright.withAlpha(0.92f) : kTextMuted);
        g.drawText(b.subLabel, r.withTrimmedTop(topPad + 16.0f).withHeight(13.0f).toNearestInt(), juce::Justification::centred);
    }
}

void PSS480Panel::drawStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xFF0C1017));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colour(0xFF2B3344));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);

    auto drawBar = [&](float y, float lvl, const char* ch) {
        g.setFont(makeFont(8.0f, true, true));
        g.setColour(kTextSecondary);
        g.drawText(ch, static_cast<int>(r.getX() + 4.0f), static_cast<int>(y - 1.0f), 10, 11, juce::Justification::centredLeft);

        const float bx = r.getX() + 15.0f;
        const float bw = r.getWidth() - 20.0f;
        const int segs = 12;
        const float sw = (bw - (segs - 1) * 1.4f) / segs;
        const float norm = std::clamp(lvl * 1.50f, 0.0f, 1.0f);
        const int lit = static_cast<int>(std::round(norm * segs));

        for (int i = 0; i < segs; ++i) {
            const juce::Colour col = (i >= 10) ? kAccentCrimson : (i >= 7 ? kAccentAmber : kEmeraldOnline);
            g.setColour(i < lit ? col : juce::Colour(0xFF1D2432));
            g.fillRoundedRectangle(bx + i * (sw + 1.4f), y + 1.0f, sw, 7.5f, 1.2f);
        }
    };

    drawBar(r.getY() + 4.0f,  smoothMeterL_, "L");
    drawBar(r.getY() + 16.0f, smoothMeterR_, "R");
}

void PSS480Panel::drawKeyboard(juce::Graphics& g) const {
    // Deep recessed keybed housing
    g.setColour(juce::Colour(0xFF090B10));
    g.fillRoundedRectangle(keyboardWellRect_.translated(0.0f, 1.5f), 8.0f);
    g.setColour(juce::Colour(0xFF12161E));
    g.fillRoundedRectangle(keyboardWellRect_, 8.0f);
    g.setColour(juce::Colour(0xFF343D4F));
    g.drawRoundedRectangle(keyboardWellRect_, 8.0f, 1.1f);

    // Subtle brushed keybed top rail with QWERTY & octave guide
    g.setFont(makeFont(8.0f, true, true));
    g.setColour(kTextMuted);
    g.drawText("49-KEY MATRIX (C2 - C6)   |   MOUSE GLISSANDO + QWERTY Z-M / Q-I   |   [ ] OCTAVE",
               28, 498, 720, 12, juce::Justification::centredLeft);
    g.setColour(kAccentCrimson);
    g.fillEllipse(958.0f, 502.0f, 5.0f, 5.0f);
    g.setColour(kTextSecondary);
    g.drawText("PLAYED / MIDI", 967, 498, 95, 12, juce::Justification::centredLeft);
    g.setColour(kScopeCyan);
    g.fillEllipse(1070.0f, 502.0f, 5.0f, 5.0f);
    g.setColour(kTextSecondary);
    g.drawText("YM3420 FM ENGINE", 1079, 498, 130, 12, juce::Justification::centredLeft);

    // Authentic deep crimson Yamaha keybed felt strip + shadow
    g.setColour(juce::Colour(0xFF8F1F23));
    g.fillRect(28.0f, 511.0f, 1184.0f, 5.0f);
    g.setColour(juce::Colour(0xFF470D10));
    g.fillRect(28.0f, 514.5f, 1184.0f, 1.5f);

    // Compute live FM sounding notes for dual-color engine visualization
    std::array<bool, 49> fmSounding{};
    for (int v = 0; v < 12; ++v) {
        const int n = fmVoiceToMidiNote(telemetry_.fmVoices[v]);
        if (n >= 36 && n <= 84) {
            fmSounding[n - 36] = true;
        }
    }

    // Draw 29 sculpted ivory white keys with realistic 3D front lip
    for (const auto& k : whiteKeys_) {
        const int idx = k.midiNote - 36;
        const bool userDown = telemetry_.activeKeys[idx] || (k.midiNote == mouseHeldMidiNote_);
        const bool fmDown = fmSounding[idx];
        const bool hovered = (k.midiNote == hoveredMidiNote_);

        const auto kr = userDown ? k.rect.translated(0.0f, 1.8f) : k.rect;
        const auto mainFace = kr.withTrimmedBottom(7.0f);
        const auto frontLip = kr.withTop(kr.getBottom() - 7.0f);

        juce::Colour topC(0xFFF6F7FA);
        juce::Colour botC(0xFFE0E4ED);
        juce::Colour lipC(0xFFB7BFCF);
        if (userDown) {
            topC = juce::Colour(0xFFFFBDB6);
            botC = kAccentCrimson;
            lipC = kAccentCrimson.darker(0.35f);
        } else if (fmDown) {
            topC = juce::Colour(0xFFC8FCF6);
            botC = kAccentTeal;
            lipC = kAccentTeal.darker(0.35f);
        } else if (hovered) {
            topC = juce::Colour(0xFFFFFFFF);
            botC = juce::Colour(0xFFEDF1F8);
        }

        juce::ColourGradient grad(topC, mainFace.getX(), mainFace.getY(), botC, mainFace.getX(), mainFace.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(kr, 3.0f);

        // 3D front bevel lip
        g.setColour(lipC);
        g.fillRoundedRectangle(frontLip, 2.5f);

        // Soft cast shadow from crimson felt strip onto key top
        juce::ColourGradient topSh(juce::Colours::black.withAlpha(0.24f), kr.getX(), kr.getY(),
                                   juce::Colours::transparentBlack, kr.getX(), kr.getY() + 10.0f, false);
        g.setGradientFill(topSh);
        g.fillRect(kr.withHeight(10.0f));

        g.setColour(juce::Colour(0xFF141821));
        g.drawRoundedRectangle(kr, 3.0f, 0.85f);

        // Octave markers on C2..C6
        if (k.midiNote % 12 == 0) {
            const int oct = (k.midiNote / 12) - 1;
            g.setFont(makeFont(9.5f, true, true));
            g.setColour(userDown ? kTextBright : juce::Colour(0xFF566075));
            g.drawText("C" + juce::String(oct),
                       mainFace.withTop(mainFace.getBottom() - 18.0f).withHeight(14.0f).toNearestInt(),
                       juce::Justification::centred);
        }
    }

    // Draw 20 faceted gloss-ebony black keys
    for (const auto& k : blackKeys_) {
        const int idx = k.midiNote - 36;
        const bool userDown = telemetry_.activeKeys[idx] || (k.midiNote == mouseHeldMidiNote_);
        const bool fmDown = fmSounding[idx];
        const bool hovered = (k.midiNote == hoveredMidiNote_);

        const auto kr = userDown ? k.rect.translated(0.0f, 1.8f) : k.rect;

        // Cast shadow onto adjacent white keys
        g.setColour(juce::Colours::black.withAlpha(0.42f));
        g.fillRoundedRectangle(kr.translated(2.0f, 3.5f), 2.5f);

        juce::Colour bodyTop(0xFF2D3340);
        juce::Colour bodyBot(0xFF0E1117);
        juce::Colour bevelCol(0xFF424B5E);
        if (userDown) {
            bodyTop = kAccentCrimson.brighter(0.18f);
            bodyBot = kAccentCrimson.darker(0.38f);
            bevelCol = juce::Colour(0xFFFF9B93);
        } else if (fmDown) {
            bodyTop = kAccentTeal.brighter(0.18f);
            bodyBot = kAccentTeal.darker(0.42f);
            bevelCol = kScopeCyan;
        } else if (hovered) {
            bodyTop = juce::Colour(0xFF3E4658);
            bodyBot = juce::Colour(0xFF1A1F2B);
            bevelCol = juce::Colour(0xFF57637A);
        }

        juce::ColourGradient grad(bodyTop, kr.getX(), kr.getY(), bodyBot, kr.getX(), kr.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(kr, 2.5f);

        // Raised sculpted key top face
        const auto topFace = kr.reduced(3.2f, 2.5f).withTrimmedBottom(12.0f);
        g.setColour(juce::Colours::white.withAlpha(userDown ? 0.24f : 0.12f));
        g.fillRoundedRectangle(topFace, 1.5f);

        // Angled front bevel catching studio light
        const auto frontBevel = juce::Rectangle<float>(kr.getX() + 2.5f, kr.getBottom() - 12.0f, kr.getWidth() - 5.0f, 9.5f);
        juce::ColourGradient fGrad(bevelCol.withAlpha(0.45f), frontBevel.getX(), frontBevel.getY(),
                                   bodyBot, frontBevel.getX(), frontBevel.getBottom(), false);
        g.setGradientFill(fGrad);
        g.fillRoundedRectangle(frontBevel, 1.5f);

        g.setColour(juce::Colour(0xFF06080C));
        g.drawRoundedRectangle(kr, 2.5f, 0.9f);
    }
}

} // namespace pss480ui
