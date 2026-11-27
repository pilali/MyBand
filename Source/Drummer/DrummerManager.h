#pragma once

#include "DrummerGenerator.h"

/** Maintient les notes des régions de batteur à jour.

    Une région de batteur est une REGION MIDI portant la propriété `drummer` et ses réglages.
    Dès qu'un réglage, la position, la longueur, le tempo ou la signature change, ses notes
    sont régénérées (sans passer par l'historique d'annulation : la génération étant
    déterministe, annuler un réglage redonne exactement le même jeu). */
class DrummerManager : private juce::ValueTree::Listener,
                       private juce::AsyncUpdater
{
public:
    explicit DrummerManager (Project&);
    ~DrummerManager() override;

    static bool isDrummerRegion (const juce::ValueTree& region);
    static bool isDrummerTrack (const juce::ValueTree& track);

    /** Crée une piste de batteur avec une première région (avec annulation). */
    static juce::ValueTree createDrummerTrack (Project&, const juce::String& styleId, double lengthBeats);

    /** Crée une région de batteur sur une piste ; reprend les réglages de la région précédente. */
    static juce::ValueTree createDrummerRegion (Project&, juce::ValueTree track, double startBeat, double lengthBeats);

    /** Choisit un batteur pour une région (réglages par défaut du style + kit de la piste). */
    static void setDrummer (Project&, juce::ValueTree region, const juce::String& styleId);

    /** Fige la région : elle devient une région MIDI ordinaire, éditable dans le piano roll. */
    static void convertToMidi (Project&, juce::ValueTree region);

    void regenerate (juce::ValueTree region);
    void regenerateAllNow();
    void flush() { handleUpdateNowIfNeeded(); }

private:
    Project& project;
    juce::Array<juce::ValueTree> pending;
    bool regenerateAll = false, busy = false;

    void handleAsyncUpdate() override;
    void collect (const juce::ValueTree& tree);

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
};
