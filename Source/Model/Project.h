#pragma once

#include "Ids.h"

/** Données d'une note MIDI, utilisées pour importer/créer des régions. */
struct NoteData
{
    int pitch = 60;
    double start = 0.0;   // en temps (noires), relatif au début de la région
    double length = 1.0;
    int velocity = 100;
};

/** Le morceau : un ValueTree + un gestionnaire d'annulation.
    Toute l'interface lit/écrit ici ; le moteur audio écoute les changements. */
class Project
{
public:
    Project();

    juce::ValueTree state;
    juce::UndoManager undo;

    //==============================================================================
    void resetToNew();
    bool saveTo (const juce::File& file);
    bool loadFrom (const juce::File& file, juce::String& error);

    juce::File getFile() const               { return currentFile; }
    juce::String getName() const;

    /** Dossier des fichiers de plugins (modèles, IR…) : « <morceau> - Fichiers » à côté du fichier
        du morceau, ou un dossier par défaut tant que le morceau n'est pas enregistré. */
    juce::File getPluginFilesFolder() const  { return pluginFilesFolderFor (currentFile); }
    static juce::File pluginFilesFolderFor (const juce::File& songFile);

    /** Appelé juste avant l'écriture du fichier (le moteur y sauve l'état des plugins). */
    std::function<void()> onBeforeSave;

    //==============================================================================
    double getTempo() const                  { return state.getProperty (IDs::tempo, 120.0); }
    void setTempo (double bpm);
    int getNumerator() const                 { return state.getProperty (IDs::numerator, 4); }
    int getDenominator() const               { return state.getProperty (IDs::denominator, 4); }
    double getBeatsPerBar() const            { return getNumerator() * 4.0 / getDenominator(); }

    /** Fin du morceau en temps (fin de la dernière région). */
    double getEndBeat() const;

    /** Fin du morceau en tenant compte des parties (export, batteur couvrant tout le morceau). */
    double getSongEndBeat() const;

    //==============================================================================
    juce::ValueTree getTracks() const        { return state.getChildWithName (IDs::TRACKS); }
    juce::ValueTree findTrack (int trackId) const;
    juce::ValueTree findRegionTrack (const juce::ValueTree& region) const { return region.getParent(); }

    juce::ValueTree addTrack (const juce::String& type, const juce::String& name,
                              const juce::String& builtinPreset = {}, int index = -1);
    void deleteTrack (const juce::ValueTree& track);

    juce::ValueTree addAudioRegion (juce::ValueTree track, const juce::File& file,
                                    double startBeat, double lengthBeats,
                                    double sourceBpm, bool looped, const juce::String& name);

    juce::ValueTree addMidiRegion (juce::ValueTree track, double startBeat, double lengthBeats,
                                   const juce::String& name, const std::vector<NoteData>& notes = {},
                                   bool looped = false);

    juce::ValueTree addNote (juce::ValueTree region, const NoteData&);

    /** Coupe une région à la position donnée (absolue, en temps). */
    void splitRegion (juce::ValueTree region, double atBeat);

    /** Active ou coupe le bouclage. La boucle reprend la portion visible de la région :
        pour l'audio, la fenêtre [offset, offset + longueur) du fichier ; pour le MIDI,
        les notes visibles, ramenées au début de la région. */
    void setRegionLooped (juce::ValueTree region, bool shouldLoop);
    juce::ValueTree duplicateRegion (juce::ValueTree region);

    int createNewId();

    static bool isMidiTrack (const juce::ValueTree& t)  { return t[IDs::type].toString() == TrackTypes::midi; }
    static juce::Colour getTrackColour (const juce::ValueTree& t);
    static juce::String presetForCategory (const juce::String& category);

private:
    juce::File currentFile;

    /** Copie les fichiers de plugins mémorisés (chemins relatifs) d'un dossier à un autre. */
    void copyPluginFiles (const juce::File& from, const juce::File& to) const;
    static juce::ValueTree createEmptyProjectTree();
};
