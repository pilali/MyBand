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

    juce::Label title, instrumentLabel, effectsLabel, emptyLabel, inputLabel, outputLabel;
    juce::ComboBox inputBox;   // piste audio : entrée mono ou paire stéréo de l'interface
    juce::ComboBox outputBox;  // sortie principale ou paire de sorties séparée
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
    void updateInputBox();
    void inputChosen();
    void updateOutputBox();
    void outputChosen();
    void showAddEffectMenu();
    void bindKnob (Knob&, const juce::Identifier&, double min, double max, double def);

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
};

/** Le clavier à l'écran (« Touch Instrument »).

    Les touches gardent une taille fixe : agrandir la fenêtre affiche plus de touches.
    Le clavier commence toujours sur un Do, choisi avec les boutons d'octave.

    Quand le volet est ouvert, le clavier de l'ordinateur joue aussi (disposition AZERTY) :
    Q S D F G H J K L M = Do Ré Mi Fa Sol La Si Do Ré Mi à partir du Do le plus grave affiché,
    Z E T Y U O P = les dièses (Do♯ Ré♯ Fa♯ Sol♯ La♯ Do♯ Ré♯), W / X = octave − / +. */
class KeyboardPanel : public juce::Component,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    explicit KeyboardPanel (AppContext&);
    ~KeyboardPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** Touche de l'ordinateur pressée : true si elle joue une note (ou change d'octave). */
    bool handleKeyPress (const juce::KeyPress&);
    /** Une touche a été relâchée : coupe les notes correspondantes. */
    void handleKeyStateChanged();
    /** Coupe toutes les notes jouées au clavier de l'ordinateur. */
    void releaseComputerKeys();

    static constexpr float keyWidth = 57.0f;   // largeur d'une touche blanche

private:
    AppContext& ctx;
    /** Touches nommées à la française (Do3, Do4…). */
    struct FrenchKeyboard : public juce::MidiKeyboardComponent
    {
        using juce::MidiKeyboardComponent::MidiKeyboardComponent;
        juce::String getWhiteNoteText (int note) override   { return note % 12 == 0 ? "Do" + juce::String (note / 12 - 1) : juce::String(); }
    };

    FrenchKeyboard keyboard;
    juce::TextButton octaveDown { "< Octave" }, octaveUp { "Octave >" };
    juce::Label info;
    int baseOctave = 3;                         // Do le plus grave affiché : note MIDI 12 × (baseOctave + 1)
    std::map<int, int> heldKeys;                // code de touche → note jouée

    int lowestNote() const   { return 12 * (baseOctave + 1); }
    void setBaseOctave (int);
    void updateRange();
    void updateInfo();
    void timerCallback() override   { handleKeyStateChanged(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { updateInfo(); }
};
