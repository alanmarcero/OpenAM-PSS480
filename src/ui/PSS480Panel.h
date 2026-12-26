#pragma once

#include "PluginProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace pss480ui {

// Skips the widget's own handling of a right-click or Alt-click.
// ControlMouseListener opens the parameter menu for that click.
template <typename Widget>
class MenuClickGuard final : public Widget {
public:
    std::function<void()> onDoubleClickReset;

    void mouseDown(const juce::MouseEvent& e) override {
        menuClick_ = e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown();
        if (!menuClick_) Widget::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!menuClick_) Widget::mouseDrag(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) {
            menuClick_ = false;
            return;
        }
        if (!std::exchange(menuClick_, false)) Widget::mouseUp(e);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
            return;
        if (onDoubleClickReset)
            onDoubleClickReset();
        Widget::mouseDoubleClick(e);
    }

private:
    bool menuClick_ = false;
};

class PSS480Panel : public juce::Component {
public:
    static constexpr int kLogicalW = 1320;
    static constexpr int kLogicalH = 720;

    explicit PSS480Panel(OpenPSS480AudioProcessor& processor);
    ~PSS480Panel() override;

    void refreshTelemetry();
    void showStatusToast(const juce::String& message, bool isError = false);

    // Optional headless preview override used by OpenPSS480Shot --demo-ui when proprietary ROMs are absent.
    void setPreviewTelemetry(const OpenPSS480AudioProcessor::Telemetry& preview, bool enabled);
    bool isPreviewTelemetryActive() const noexcept { return previewTelemetryActive_; }
    const OpenPSS480AudioProcessor::Telemetry& activeTelemetry() const noexcept { return telemetry_; }
    void setScrollWheelEnabled(bool enabled);
    bool isPortamentoHeld() const noexcept { return portaHeld_; }
    void setPortamentoHeld(bool held);
    void releasePerformanceInputs();

    std::function<void(const juce::String&, const juce::String&, int, bool, bool, const juce::String&)> onHoverInfo;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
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

    enum class CapStyle {
        HeaderDark,     // Slim top VSTi utility button
        DarkBar,        // Matte charcoal 1988 PSS-480 micro-bar keycap (Synth, Param, MIDI)
        KeypadDark,     // Sculpted 1988 PSS-480 dark numeric keycap with warm-gold top accent strip
        LightGrey,      // Cool light-grey rectangular cap (Auto Accomp, Sync Start, Sync Break, Banks, Value)
        CoralRed,       // Iconic coral-magenta cap (START/STOP, STORE)
        WarmGold,       // Golden-yellow cap (INTRO/FILL, DEMO, STYLE)
        MintTeal,       // Mint-teal cap (VOICE)
        EffectSwitch    // Sleek dark switch paired with side red jewel LED
    };

    enum class IconGlyph {
        None,
        ChevronDown,
        ArrowLeft,
        ArrowRight,
        Minus,
        Plus,
        NoteChord
    };

    struct TactileButton {
        juce::Rectangle<float> bounds;   // Full clickable hit target (includes silkscreen label + cap)
        juce::Rectangle<float> capRect;  // Molded physical keycap rect (empty => uses bounds)
        juce::String label;
        juce::String subLabel;
        ButtonKind kind = ButtonKind::PanelMatrix;
        CapStyle cap = CapStyle::DarkBar;
        IconGlyph icon = IconGlyph::None;
        int row = -1;
        int col = -1;
        int ledLatchIdx = -1; // 0..11, -2=Symphonic, -3=StoreArmed, -4=UserBank, -5=RhythmRun, -6=ActiveParam, -7=DemoRun
        uint8_t ledBitMask = 0;
        bool momentaryHold = false;
        bool labelAboveCap = false; // Authentic 1988 PSS-480 silkscreen printed on chassis above slim bar cap
        bool blankCap = false;      // Blank molded hardware bar cap (label rendered externally, e.g. VOICE/STYLE)
    };

    struct KeyRect {
        int midiNote = 60;
        bool isBlack = false;
        juce::Rectangle<float> rect;
    };

    enum class ActiveWheel {
        None,
        Mod
    };

    class HardwareSliderLookAndFeel : public juce::LookAndFeel_V4 {
    public:
        void setCondensedTypeface(juce::Typeface::Ptr face) { condensedFace_ = std::move(face); }
        void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                              float sliderPos, float minSliderPos, float maxSliderPos,
                              juce::Slider::SliderStyle style, juce::Slider& slider) override;
        void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;
    private:
        juce::Typeface::Ptr condensedFace_;
    };

    OpenPSS480AudioProcessor& processor_;
    OpenPSS480AudioProcessor::Telemetry telemetry_{};
    bool previewTelemetryActive_ = false;
    OpenPSS480AudioProcessor::Telemetry previewTelemetry_{};

    // Embedded SIL OFL typefaces owned by the panel instance (avoids DLL unload static teardown hazards)
    juce::Typeface::Ptr faceCondensed_;
    juce::Typeface::Ptr faceSemiCondensed_;
    juce::Typeface::Ptr faceLogo_;

    // Pre-rendered matte ABS chassis, horizontal speaker louvers, and static silkscreen graphics
    juce::Image chassisCache_;
    float chassisScale_ = 0.0f;

    std::vector<TactileButton> buttons_;
    std::vector<KeyRect> whiteKeys_;
    std::vector<KeyRect> blackKeys_;
    juce::Rectangle<float> keyboardWellRect_;
    juce::Rectangle<float> modWheelRect_;
    juce::Rectangle<float> voiceReadoutHitRect_;
    juce::Rectangle<float> rhythmReadoutHitRect_;

    // Interactive state
    int hoveredBtnIdx_ = -1;
    int pressedBtnIdx_ = -1;
    int mouseHeldMidiNote_ = -1;
    int hoveredMidiNote_ = -1;
    bool keyDragActive_ = false;
    bool popupMenuOpen_ = false;
    bool isDestroying_ = false;
    bool voiceReadoutHovered_ = false;
    bool rhythmReadoutHovered_ = false;
    ActiveWheel activeWheel_ = ActiveWheel::None;
    ActiveWheel hoveredWheel_ = ActiveWheel::None;
    float wheelDragStartY_ = 0.0f;
    float wheelDragStartVal_ = 0.0f;
    float modWheelUi_ = 0.0f;
    bool portaHeld_ = false;
    bool storeArmed_ = false;
    int storeArmTicks_ = 0;

    // Transient status toast
    juce::String toastText_;
    bool toastIsError_ = false;
    int toastTicks_ = 0;

    // Smooth visual peaks for meters & RYP7 drum lamps
    std::array<float, 11> drumGlow_{};
    float smoothMeterL_ = 0.0f;
    float smoothMeterR_ = 0.0f;
    int animFrame_ = 0;
    bool hasPaintedTelemetry_ = false;
    bool prevHadAudio_ = false;

    // APVTS authentic horizontal slide controls (declared before attachments)
    struct ControlMouseListener final : public juce::MouseListener {
        PSS480Panel& owner;
        explicit ControlMouseListener(PSS480Panel& o) : owner(o) {}
        void mouseEnter(const juce::MouseEvent& e) override { owner.notifyControlHover(e.eventComponent, true); }
        void mouseExit(const juce::MouseEvent& e) override { owner.notifyControlHover(e.eventComponent, false); }
        void mouseDown(const juce::MouseEvent& e) override {
            if (e.mods.isPopupMenu() || e.mods.isAltDown()) owner.openControlMenu(e.eventComponent);
        }
    } controlListener_{ *this };

    void notifyControlHover(juce::Component* comp, bool entered);
    void openControlMenu(juce::Component* comp);
    void updateHoverReadout();

    bool scrollWheelEnabled_ = true;
    HardwareSliderLookAndFeel sliderLaf_;
    MenuClickGuard<juce::Slider> masterSlider_;
    MenuClickGuard<juce::Slider> fmSlider_;
    MenuClickGuard<juce::Slider> drumSlider_;
    MenuClickGuard<juce::ToggleButton> lpfSwitch_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> masterAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> fmAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> drumAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> lpfAttach_;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    juce::Font makeCondensedFont(float height) const;
    juce::Font makeSemiFont(float height) const;
    juce::Font makeLogoFont(float height) const;

    void buildChassisCache(float scale);
    void buildLayout();
    void buildButtons();
    void buildKeyboardGeometry();

    int hitTestButton(juce::Point<float> p) const;
    int hitTestKey(juce::Point<float> p) const;
    ActiveWheel hitTestWheel(juce::Point<float> p) const;
    bool isButtonLedLit(const TactileButton& b) const;

    void handleButtonDown(int idx);
    void handleButtonUp(int idx);
    void releaseActiveMouseInteractions();
    void openVoiceCatalogMenu(juce::Rectangle<float> anchorRect);
    void openRhythmCatalogMenu(juce::Rectangle<float> anchorRect);
    void openRomChooser();
    void openResetMenu(juce::Rectangle<float> anchorRect);

    void drawTopHeaderDynamic(juce::Graphics& g) const;
    void drawStereoMeters(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawSpeakerDynamic(juce::Graphics& g, juce::Rectangle<float> r, float level) const;
    void drawDisplayBay(juce::Graphics& g) const;
    void drawSevenSegDigit(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool hasDp, bool showDp) const;
    void drawMixerReadouts(juce::Graphics& g) const;
    void drawFmSchematic(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawMiniWaveIcon(juce::Graphics& g, juce::Rectangle<float> r, uint8_t waveIdx, juce::Colour col) const;
    void drawOscilloscope(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawRyp7Matrix(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawHardwareStatusDeck(juce::Graphics& g, juce::Rectangle<float> r) const;
    void drawTactileButton(juce::Graphics& g, const TactileButton& b, bool hovered, bool pressed) const;
    void drawPitchModWheels(juce::Graphics& g) const;
    void drawSingleWheel(juce::Graphics& g, juce::Rectangle<float> r, float valueNorm,
                         bool hovered, bool active, juce::Colour barCol) const;
    void drawKeyboard(juce::Graphics& g) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PSS480Panel)
};

} // namespace pss480ui
