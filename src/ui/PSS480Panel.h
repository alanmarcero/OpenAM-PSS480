#pragma once

#include "PluginProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <memory>
#include <vector>

namespace pss480ui {

class PSS480Panel : public juce::Component {
public:
    static constexpr int kLogicalW = 1240;
    static constexpr int kLogicalH = 680;

    explicit PSS480Panel(OpenPSS480AudioProcessor& processor);
    ~PSS480Panel() override;

    void refreshTelemetry();
    void showStatusToast(const juce::String& message, bool isError = false);

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;

private:
    enum class ButtonKind {
        PanelMatrix,    // Hardware panel button matrix (row, col)
        KeyMatrix,      // Hardware keyboard matrix row 10 (UP/DOWN)
        KeyMatrixReset, // Hold both UP(10,6) & DOWN(10,7)
        StoreArm,       // Smart STORE arm/cancel toggle
        UserBank,       // Bank 1..5 (triggers STORE+Bank if armed, else recalls Bank)
        VoiceBrowser,   // Opens 100-voice popup catalog
        RhythmBrowser,  // Opens 100-rhythm popup catalog
        StepVoiceUp,    // Quick voice/rhythm +1
        StepVoiceDown,  // Quick voice/rhythm -1
        LoadRom,        // Opens file chooser for ZIP/BIN/SYX
        TestChord,      // Auditions Cmaj9 chord
        ResetHw         // Warm/Factory reset menu
    };

    enum class Accent {
        Slate,
        Crimson,
        Teal,
        Amber,
        Silver
    };

    enum class IconGlyph {
        None,
        ChevronDown,
        ArrowLeft,
        ArrowRight,
        TriangleDown,
        TriangleUp,
        PlayStop,
        NoteChord
    };

    struct TactileButton {
        juce::Rectangle<float> bounds;
        juce::String label;
        juce::String subLabel;
        ButtonKind kind = ButtonKind::PanelMatrix;
        Accent accent = Accent::Slate;
        IconGlyph icon = IconGlyph::None;
        int row = -1;
        int col = -1;
        int ledLatchIdx = -1; // 0..11, -2=Symphonic, -3=StoreArmed, -4=UserBank, -5=RhythmRun
        uint8_t ledBitMask = 0;
        bool momentaryHold = false;
    };

    struct KeyRect {
        int midiNote = 60;
        bool isBlack = false;
        juce::Rectangle<float> rect;
    };

    class MachinedKnobLookAndFeel : public juce::LookAndFeel_V4 {
    public:
        void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                              float sliderPosProportional, float rotaryStartAngle,
                              float rotaryEndAngle, juce::Slider& slider) override;
        void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                  const juce::Colour& backgroundColour,
                                  bool shouldDrawButtonAsHighlighted,
                                  bool shouldDrawButtonAsDown) override;
    };

    OpenPSS480AudioProcessor& processor_;
    OpenPSS480AudioProcessor::Telemetry telemetry_{};

    // Pre-rendered static matte ABS + brushed anodized chassis plate for fast crisp rendering
    juce::Image chassisCache_;

    std::vector<TactileButton> buttons_;
    std::vector<KeyRect> whiteKeys_;
    std::vector<KeyRect> blackKeys_;
    juce::Rectangle<float> keyboardWellRect_;

    // Interactive hover / press state
    int hoveredBtnIdx_ = -1;
    int pressedBtnIdx_ = -1;
    int mouseHeldMidiNote_ = -1;
    int hoveredMidiNote_ = -1;
    bool storeArmed_ = false;
    int storeArmTicks_ = 0;

    // Transient status toast
    juce::String toastText_;
    bool toastIsError_ = false;
    int toastTicks_ = 0;

    // Smooth visual peaks for LEDs & drum pads
    std::array<float, 11> drumGlow_{};
    float smoothMeterL_ = 0.0f;
    float smoothMeterR_ = 0.0f;
    int animFrame_ = 0;

    // APVTS Studio Mixer Controls (declared before attachments!)
    MachinedKnobLookAndFeel knobLaf_;
    juce::Slider masterSlider_;
    juce::Slider fmSlider_;
    juce::Slider drumSlider_;
    juce::TextButton lpfButton_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> masterAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> fmAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> drumAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> lpfAttach_;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    void buildChassisCache();
    void buildLayout();
    void buildButtons();
    void buildKeyboardGeometry();

    int hitTestButton(juce::Point<float> p) const;
    int hitTestKey(juce::Point<float> p) const;
    bool isButtonLedLit(const TactileButton& b) const;

    void handleButtonDown(int idx);
    void handleButtonUp(int idx);
    void openVoiceCatalogMenu();
    void openRhythmCatalogMenu();
    void openRomChooser();
    void openResetMenu();

    // High-craft vector renderers
    void drawTopHeaderDynamic(juce::Graphics& g) const;
    void drawSpeakerDynamic(juce::Graphics& g, juce::Rectangle<float> r, float level, bool isLeft) const;
    void drawDisplayBay(juce::Graphics& g) const;
    void drawSevenSegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool showDp) const;
    void drawOscilloscopeAndFm(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawMiniWaveIcon(juce::Graphics& g, juce::Rectangle<float> r, uint8_t waveIdx, juce::Colour col) const;
    void drawRyp7AndStatus(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawTactileButton(juce::Graphics& g, const TactileButton& b, bool hovered, bool pressed) const;
    void drawStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawKeyboard(juce::Graphics& g) const;

    static juce::Colour accentColour(Accent a);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PSS480Panel)
};

} // namespace pss480ui
