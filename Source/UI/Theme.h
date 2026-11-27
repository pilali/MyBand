#pragma once

#include <JuceHeader.h>

/** Palette et look & feel inspirés de GarageBand pour iPad (thème sombre). */
namespace Theme
{
    const juce::Colour background   { 0xff1c1c1e };
    const juce::Colour panel        { 0xff2c2c2e };
    const juce::Colour panelLight   { 0xff3a3a3c };
    const juce::Colour toolbarTop   { 0xff48484a };
    const juce::Colour toolbarBot   { 0xff2c2c2e };
    const juce::Colour lane         { 0xff242426 };
    const juce::Colour laneAlt      { 0xff28282a };
    const juce::Colour grid         { 0xff353537 };
    const juce::Colour gridBar      { 0xff4a4a4c };
    const juce::Colour text         { 0xfff2f2f7 };
    const juce::Colour textDim      { 0xff98989f };
    const juce::Colour accent       { 0xffff9f0a };   // orange (sélection, cycle)
    const juce::Colour record       { 0xffff453a };
    const juce::Colour play         { 0xff30d158 };
    const juce::Colour selection    { 0xffffffff };
    const juce::Colour lcd          { 0xff101012 };
    const juce::Colour lcdText      { 0xffe5e5ea };
    const juce::Colour cycle        { 0xffffd60a };

    juce::Font font (float height, bool bold = false);
}

class MyBandLookAndFeel : public juce::LookAndFeel_V4
{
public:
    MyBandLookAndFeel();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPosProportional,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
};

/** Icônes vectorielles. */
namespace Icons
{
    juce::Path play();
    juce::Path stop();
    juce::Path record();
    juce::Path toStart();
    juce::Path cycle();
    juce::Path metronome();
    juce::Path loops();
    juce::Path keyboard();
    juce::Path pianoRoll();
    juce::Path settings();
    juce::Path plus();
    juce::Path undo();
    juce::Path redo();
    juce::Path tracks();
    juce::Path waveform();
    juce::Path drums();
    juce::Path mic();
    juce::Path sliders();
    juce::Path pencil();
    juce::Path magnet();
    juce::Path speaker();
}

/** Bouton qui dessine une icône (Path), avec état « on » optionnel coloré. */
class IconButton : public juce::Button
{
public:
    IconButton (const juce::String& name, juce::Path icon, juce::Colour onColour = Theme::accent);

    void setIcon (juce::Path p)            { icon = std::move (p); repaint(); }
    void setIconColour (juce::Colour c)    { iconColour = c; repaint(); }

    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;

private:
    juce::Path icon;
    juce::Colour onColour, iconColour { Theme::text };
};
