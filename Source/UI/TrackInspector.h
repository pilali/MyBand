#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

/** Réglages de la piste sélectionnée : instrument (intégré ou plugin), chaîne d'effets
    (plugins VST3/AU/LV2), volume, panoramique, envois réverbération et écho. */
class TrackInspector : public juce::Component,
                       private juce::ChangeListener,
                       private juce::ValueTree::Listener
{
public:
    explicit TrackInspector (AppContext&);
    ~TrackInspector() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    AppContext& ctx;
    juce::ValueTree track;

    juce::Label title, instrumentLabel, effectsLabel, emptyLabel;
    juce::TextButton instrumentButton, showInstrumentButton { "Interface" }, addEffectButton { "+ Ajouter un effet" };

    struct Knob : public juce::Component
    {
        Knob (const juce::String& name);
        void resized() override;
        juce::Slider slider;
        juce::Label label;
    };

    Knob volume { "Volume" }, pan { "Panoramique" }, reverb { "Réverbération"_u }, echo { "Écho"_u };

    struct EffectRow : public juce::Component
    {
        EffectRow (TrackInspector&, juce::ValueTree node);
        void paint (juce::Graphics&) override;
        void resized() override;
        TrackInspector& owner;
        juce::ValueTree node;
        juce::ToggleButton enabled;
        juce::TextButton edit { "Interface" }, remove { "Retirer" }, up { "↑"_u };
    };

    juce::OwnedArray<EffectRow> effectRows;

    void setTrack (const juce::ValueTree&);
    void rebuild();
    void showInstrumentMenu();
    void showAddEffectMenu();
    void bindKnob (Knob&, const juce::Identifier&, double min, double max, double def);

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
};

/** Le clavier à l'écran (« Touch Instrument »). */
class KeyboardPanel : public juce::Component, private juce::ChangeListener
{
public:
    explicit KeyboardPanel (AppContext&);
    ~KeyboardPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    AppContext& ctx;
    juce::MidiKeyboardComponent keyboard;
    juce::TextButton octaveDown { "< Octave" }, octaveUp { "Octave >" };
    juce::Label info;
    int baseOctave = 3;

    void updateInfo();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { updateInfo(); }
};
