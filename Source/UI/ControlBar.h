#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

/** Écran « LCD » central : position (mesure.temps), tempo, signature, tonalité. */
class LcdDisplay : public juce::Component, private juce::Timer
{
public:
    explicit LcdDisplay (AppContext&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    AppContext& ctx;
    juce::Rectangle<int> posArea, tempoArea, sigArea, keyArea;
    double dragStartTempo = 0;
    bool draggingTempo = false;
    void timerCallback() override { repaint(); }
    void resized() override;
};

/** Barre supérieure façon GarageBand. */
class ControlBar : public juce::Component, private juce::Timer
{
public:
    explicit ControlBar (AppContext&);

    void paint (juce::Graphics&) override;
    void resized() override;

    std::function<void()> onSongMenu, onSettings, onToggleLoops, onToggleKeyboard,
                          onToggleEditor, onToggleInspector;
    std::function<bool()> isLoopsVisible, isKeyboardVisible, isEditorVisible, isInspectorVisible;

    juce::Component& getSongButton() { return songButton; }
    juce::Component& getSettingsButton() { return settingsButton; }

private:
    AppContext& ctx;
    juce::TextButton songButton { "Morceaux" };
    IconButton undoButton { "Annuler", Icons::undo() },
               redoButton { "Rétablir"_u, Icons::redo() },
               toStartButton { "Retour au début"_u, Icons::toStart() },
               playButton { "Lecture / Stop (espace)", Icons::play(), Theme::play },
               recordButton { "Enregistrer (R)", Icons::record(), Theme::record },
               metronomeButton { "Métronome (K)"_u, Icons::metronome() },
               cycleButton { "Cycle (C)", Icons::cycle(), Theme::cycle },
               keyboardButton { "Clavier", Icons::keyboard() },
               editorButton { "Éditeur"_u, Icons::pianoRoll() },
               inspectorButton { "Réglages de piste (instruments, effets)"_u, Icons::sliders() },
               loopsButton { "Boucles", Icons::loops() },
               settingsButton { "Réglages"_u, Icons::settings() };
    juce::Slider masterVolume;
    LcdDisplay lcd;

    void timerCallback() override;
};
