#pragma once

#include <JuceHeader.h>
#include "Model/Project.h"

/** Une boucle de la bibliothèque. */
struct LoopInfo
{
    juce::File file;
    juce::String name, category;
    double bpm = 0.0;       // 0 = inconnu (la boucle ne sera pas calée au tempo)
    bool isMidi = false;
};

/** Bibliothèque de boucles : scanne un ou plusieurs dossiers (WAV, AIFF, CAF/Apple Loops,
    FLAC, MP3, OGG et fichiers MIDI). La catégorie d'une boucle est le nom de son dossier
    parent ; le tempo est lu dans le nom (« 120bpm ») ou dans les métadonnées du fichier. */
class LoopLibrary : public juce::ChangeBroadcaster,
                    private juce::Thread
{
public:
    LoopLibrary (juce::AudioFormatManager&, juce::ApplicationProperties&);
    ~LoopLibrary() override;

    juce::Array<juce::File> getFolders() const;
    void addFolder (const juce::File&);
    void removeFolder (const juce::File&);

    void rescan();
    bool isScanning() const      { return isThreadRunning(); }

    std::vector<LoopInfo> getLoops() const;
    juce::StringArray getCategories() const;

    static juce::File getDefaultFolder();
    static double bpmFromName (const juce::String& fileName);
    static juce::String cleanName (const juce::String& fileName);

    /** Lit une boucle MIDI : notes en temps (noires) et longueur arrondie à la mesure. */
    static bool readMidiLoop (const juce::File&, std::vector<NoteData>& notes, double& lengthBeats);

    /** Crée le pack de boucles de démonstration si le dossier par défaut est vide. */
    static void createDemoLoopsIfNeeded();

private:
    juce::AudioFormatManager& formatManager;
    juce::ApplicationProperties& properties;
    mutable juce::CriticalSection lock;
    std::vector<LoopInfo> loops;
    juce::Array<juce::File> folders;

    void run() override;
    void saveFolders();
};
