#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"
#include "Drummer/DrummerManager.h"

/** Éditeur d'une région de batteur virtuel. */
class DrummerEditor : public juce::Component,
                      private juce::ValueTree::Listener
{
public:
    explicit DrummerEditor (AppContext&);
    ~DrummerEditor() override;

    void setRegion (const juce::ValueTree&);
    juce::ValueTree getRegion() const { return region; }

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Pavé XY : complexité (horizontal) et intensité (vertical). */
    class XYPad : public juce::Component
    {
    public:
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void setValues (float x, float y)   { vx = x; vy = y; repaint(); }

        std::function<void()> onDragStart;
        std::function<void (float, float)> onChange;
        juce::Colour colour { Theme::cycle };

    private:
        float vx = 0.5f, vy = 0.5f;
        juce::Rectangle<float> padArea() const;
        void update (juce::Point<float>);
    };

private:
    AppContext& ctx;
    juce::ValueTree region;

    struct Card : public juce::Component, public juce::SettableTooltipClient
    {
        Card (DrummerEditor&, const Drummer::Style&);
        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent&) override;
        DrummerEditor& owner;
        const Drummer::Style& style;
    };

    juce::OwnedArray<Card> cards;
    juce::Label title, description, kitLabel, emptyLabel;
    juce::ComboBox kitBox, cymbalBox;
    XYPad pad;

    struct LabelledSlider : public juce::Component
    {
        LabelledSlider (const juce::String& name, const juce::String& left, const juce::String& right);
        void resized() override;
        juce::Slider slider;
        juce::Label label, leftLabel, rightLabel;
    };

    LabelledSlider fills { "Remplissages (fills)", "Rares", "Fréquents"_u },
                   swing { "Swing", "Droit", "Ternaire" },
                   feel { "Placement", "En avant", "En arrière"_u },
                   humanize { "Humanisation", "Machine", "Humain" };
    juce::ToggleButton percussion { "Percussions" };
    juce::TextButton variationButton { "Nouvelle variation" }, convertButton { "Convertir en région MIDI"_u };

    void refresh();
    void bindSlider (LabelledSlider&, const juce::Identifier&, double min, double max, double def);
    juce::String currentStyleId() const;

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeParentChanged (juce::ValueTree&) override;
};
