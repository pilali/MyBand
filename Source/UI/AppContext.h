#pragma once

#include <JuceHeader.h>
#include "Model/Project.h"
#include "Engine/AudioEngine.h"
#include "Engine/PluginHost.h"
#include "Library/LoopLibrary.h"

/** État d'édition partagé par les vues (sélection, zoom, magnétisme). */
class EditState : public juce::ChangeBroadcaster
{
public:
    int selectedTrackId = -1;
    juce::ValueTree selectedRegion;
    juce::ValueTree editedRegion;    // région ouverte dans l'éditeur (piano roll)
    double pixelsPerBeat = 28.0;
    bool snap = true;

    void selectTrack (int id)
    {
        if (selectedTrackId != id) { selectedTrackId = id; sendChangeMessage(); }
    }

    void selectRegion (const juce::ValueTree& r)
    {
        selectedRegion = r;
        if (r.isValid())
            selectedTrackId = r.getParent()[IDs::id];
        sendChangeMessage();
    }
};

/** Tout ce dont les composants d'interface ont besoin. */
struct AppContext
{
    Project& project;
    AudioEngine& engine;
    PluginHost& plugins;
    LoopLibrary& loops;
    juce::AudioDeviceManager& deviceManager;
    juce::ApplicationProperties& properties;
    EditState edit;

    std::function<void (const juce::ValueTree& region)> openEditor;   // ouvre le piano roll
    std::function<void()> showTrackInspector;

    double snapBeat (double beat, double grid = 0.25) const
    {
        if (! edit.snap)
            return beat;
        return std::round (beat / grid) * grid;
    }

    double beatsPerBar() const { return project.getBeatsPerBar(); }
};
