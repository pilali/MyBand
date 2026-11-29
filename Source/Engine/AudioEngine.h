#pragma once

#include <JuceHeader.h>
#include "Model/Project.h"
#include "AudioClipCache.h"
#include "PluginHost.h"
#include "Limiter.h"

/** Le moteur audio de MyBand.

    - Écoute le modèle (ValueTree) et en compile un « snapshot » immuable, en échantillons,
      que le thread audio lit sans toucher au modèle.
    - Possède un TrackPlayer par piste : instrument (intégré ou plugin), chaîne d'effets,
      volume/pan/mute/solo, envois réverb/écho.
    - Gère le transport (lecture, cycle, enregistrement audio et MIDI), le métronome,
      la pré-écoute des boucles et l'export hors-ligne du mixage.

    Règle de threading : tout ce que lit le thread audio est protégé par `graphLock`,
    que le thread principal ne prend que brièvement (échanges de pointeurs). Les opérations
    coûteuses (chargement de plugins, rééchantillonnage) sont faites hors du verrou. */
class AudioEngine : public juce::AudioIODeviceCallback,
                    public juce::AudioPlayHead,
                    private juce::ValueTree::Listener,
                    private juce::AsyncUpdater
{
public:
    AudioEngine (Project&, PluginHost&, juce::AudioDeviceManager&, juce::AudioFormatManager&);
    ~AudioEngine() override;

    AudioClipCache clipCache;
    juce::MidiKeyboardState keyboardState;

    //==============================================================================
    // Transport
    void play();
    void stop();
    void togglePlay()                          { if (isPlaying()) stop(); else play(); }
    void toggleRecord();
    void returnToStart()                       { setPositionBeats (0.0); }
    bool isPlaying() const                     { return playing.load(); }
    bool isRecording() const                   { return recording.load(); }
    double getPositionBeats() const;
    void setPositionBeats (double beats);

    void setSelectedTrack (int trackId)        { selectedTrack = trackId; }
    int getSelectedTrack() const               { return selectedTrack.load(); }

    float getTrackLevel (int trackId) const;
    float getMasterLevel() const               { return masterLevel.load(); }

    //==============================================================================
    // Pré-écoute de la bibliothèque de boucles
    void startPreviewAudio (const juce::File& file, double sourceBpm);
    void startPreviewMidi (const std::vector<NoteData>& notes, double lengthBeats, const juce::String& preset);
    void stopPreview();

    //==============================================================================
    // Plugins
    juce::AudioProcessor* getInstrumentProcessor (int trackId) const;
    juce::AudioProcessor* getEffectProcessor (int trackId, const juce::ValueTree& pluginNode) const;
    juce::String getTrackLoadError (int trackId) const;

    /** Sauve l'état de chaque plugin dans le modèle (avant enregistrement du morceau). */
    void storePluginStates();

    //==============================================================================
    // Export hors-ligne (renderToFile s'exécute sur un thread de travail)
    void beginOfflineRender();
    bool renderToFile (const juce::File& file, int bitDepth,
                       const std::function<bool (double)>& progressCallback, juce::String& error);
    void endOfflineRender();

    double getSampleRate() const               { return sampleRate > 0 ? sampleRate : 44100.0; }

    //==============================================================================
    // Compensation de latence à l'enregistrement
    /** Latences d'entrée et de sortie annoncées par le pilote (en échantillons). */
    int getInputLatency() const                { return inputLatency.load(); }
    int getOutputLatency() const               { return outputLatency.load(); }

    /** Correction manuelle ajoutée à l'aller-retour annoncé par le pilote (en ms, peut être négative). */
    void setLatencyCorrectionMs (double ms)    { latencyCorrectionMs = ms; }
    double getLatencyCorrectionMs() const      { return latencyCorrectionMs.load(); }

    /** Décalage appliqué aux prises audio : entrée + sortie + correction manuelle, jamais négatif. */
    juce::int64 getAudioRecordingOffset() const;
    /** Décalage appliqué aux prises MIDI : ce que l'on entend sort avec la latence de sortie. */
    juce::int64 getMidiRecordingOffset() const;

    //==============================================================================
    // Entrées audio
    static constexpr int maxInputChannels = 64;

    /** Active dans le périphérique les canaux d'entrée physiques demandés par une piste
        (redémarre le périphérique seulement s'ils ne l'étaient pas). Thread principal. */
    void ensureInputEnabled (int firstChannel, bool stereo);

    //==============================================================================
    // Sorties audio
    static constexpr int maxOutputChannels = 64;

    /** Paire stéréo (premier canal physique) qui reçoit le mixage principal. Thread principal. */
    void setMasterOutput (int firstChannel);
    int getMasterOutput() const                { return masterOutput.load(); }
    juce::File getRecordingsFolder() const;

    std::function<void (const juce::String&)> onError;

    /** Force la recompilation immédiate (sinon asynchrone). */
    void rebuildNow()                          { handleUpdateNowIfNeeded(); }

    //==============================================================================
    // AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

    // AudioPlayHead (pour les plugins synchronisés au tempo)
    juce::Optional<PositionInfo> getPosition() const override;

private:
    //==============================================================================
    struct CompiledAudioRegion
    {
        AudioClipCache::BufferPtr buffer;
        juce::int64 start = 0, end = 0, offset = 0;
        juce::int64 loopStart = 0, loopLength = 0;   // fenêtre bouclée du fichier, en échantillons
        bool looped = false;
        float gain = 1.0f;
    };

    struct MidiEvent
    {
        juce::int64 time;
        int note, velocity;
        bool isOn;
    };

    struct CompiledTrack
    {
        int trackId = 0;
        std::vector<CompiledAudioRegion> audio;
        std::vector<MidiEvent> midi;
    };

    struct Snapshot
    {
        double sampleRate = 0.0, samplesPerBeat = 0.0, tempo = 120.0;
        int numerator = 4, denominator = 4;
        bool cycleEnabled = false;
        juce::int64 cycleStart = 0, cycleEnd = 0;
        std::vector<CompiledTrack> tracks;
    };

    struct Effect
    {
        juce::ValueTree node;
        juce::String key;
        std::unique_ptr<juce::AudioProcessor> processor;
        std::atomic<bool> bypass { false };
    };

    struct TrackPlayer
    {
        int trackId = 0;
        bool isMidi = false;
        std::atomic<float> volume { 0.8f }, pan { 0.0f }, reverbSend { 0.0f }, echoSend { 0.0f };
        std::atomic<bool> mute { false }, solo { false }, monitor { false };
        std::atomic<int> inputChannel { 0 };          // canal d'entrée physique
        std::atomic<bool> inputStereo { false };
        std::atomic<bool> armed { false };            // armée pour l'enregistrement
        std::atomic<int> outputChannel { -1 };        // -1 = sortie principale, sinon paire physique séparée
        std::atomic<float> level { 0.0f };

        juce::ValueTree instrumentNode;
        juce::String instrumentKey;
        std::unique_ptr<juce::AudioProcessor> instrument;
        std::vector<std::unique_ptr<Effect>> effects;
        juce::String loadError;

        juce::AudioBuffer<float> buffer;
        juce::MidiBuffer midi;
        const CompiledTrack* compiled = nullptr;
        float lastGainL = 0.0f, lastGainR = 0.0f;

        // limiteur automatique de piste, avant le fader : plafond -0,3 dBFS
        Limiter limiter { 0.966f, 1.0, 60.0 };
        bool limiterActive = false;
    };

    //==============================================================================
    Project& project;
    PluginHost& pluginHost;
    juce::AudioDeviceManager& deviceManager;

    juce::CriticalSection graphLock;
    std::vector<std::unique_ptr<TrackPlayer>> players;
    std::unique_ptr<Snapshot> snapshot;

    double sampleRate = 0.0;
    int blockSize = 512;

    std::atomic<bool> playing { false }, recording { false }, offline { false };
    std::atomic<bool> needsAllNotesOff { false };
    std::atomic<juce::int64> position { 0 };
    std::atomic<int> selectedTrack { -1 };
    std::atomic<float> masterVolume { 0.8f }, masterLevel { 0.0f };
    std::atomic<bool> autoLimiter { true };

    // limiteur automatique de la sortie principale : plafond -1 dBFS
    Limiter masterLimiter { 0.891f, 1.5, 80.0 };
    bool masterLimiterActive = false;
    std::atomic<bool> metronomeOn { false };

    juce::MidiMessageCollector midiCollector;
    juce::MidiBuffer liveMidi, chunkMidi, emptyMidi;
    juce::AudioBuffer<float> masterBuffer, reverbBus, echoBus, previewScratch;

    // Effets de master (envois)
    juce::Reverb reverb;
    juce::AudioBuffer<float> echoLine;
    int echoWritePos = 0;

    // Métronome
    int clickSamplesLeft = 0;
    float clickPhase = 0.0f, clickFreq = 1000.0f;

    // Pré-écoute
    AudioClipCache::BufferPtr previewBuffer;
    std::vector<MidiEvent> previewEvents;
    std::unique_ptr<juce::AudioProcessor> previewSynth;
    juce::int64 previewLength = 0, previewPos = 0;

    // Enregistrement : une prise par piste armée (ou la piste sélectionnée)
    struct Take
    {
        int trackId = -1;
        bool isMidi = false;
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
        juce::File file;
        int inputChannel = 0;
        bool stereo = false;
        juce::int64 offset = 0;     // compensation de latence (échantillons)
        juce::int64 skipLeft = 0;   // audio : échantillons d'entrée encore à ignorer
    };

    juce::TimeSliceThread writerThread { "MyBand Recorder" };
    std::vector<Take> takes;
    bool recordHasMidi = false;
    juce::int64 recordStart = 0, recordedSamples = 0;
    std::vector<std::pair<juce::int64, juce::MidiMessage>> recordedMidi;   // positions brutes (non recalées)
    std::atomic<int> inputLatency { 0 }, outputLatency { 0 };
    std::atomic<double> latencyCorrectionMs { 0.0 };

    // canal physique → index dans les entrées actives passées au callback (-1 = canal inactif)
    std::array<int, maxInputChannels> inputMap {};

    /** Pointeur sur le canal d'entrée physique `physical` dans ce morceau de bloc, ou nullptr. */
    const float* getInput (const float* const* inputs, int numInputs, int physical, int offset) const;

    // Sorties : index actif → canal physique, et les deux sorties actives de la sortie principale
    std::array<int, maxOutputChannels> outputPhysical {};
    std::atomic<int> masterOutL { 0 }, masterOutR { 1 };
    std::atomic<int> masterOutput { 0 };          // premier canal physique de la paire principale
    juce::AudioBuffer<float> directBuffer;        // sorties séparées, indexées par canal physique
    juce::uint64 directUsed = 0;                  // canaux de directBuffer remplis dans ce bloc
    juce::uint64 outputActive = 0;                // canaux de sortie physiques actifs

    void updateOutputMap (juce::AudioIODevice*);
    void ensureOutputsEnabled();

    //==============================================================================
    void renderBlock (juce::AudioBuffer<float>& out, int numSamples,
                      const float* const* inputs, int numInputs, bool live);
    void renderChunk (juce::AudioBuffer<float>& out, int outOffset, int numSamples, juce::int64 pos,
                      const float* const* inputs, int numInputs, int inputOffset, bool live);
    void addAudioRegions (TrackPlayer&, juce::int64 pos, int numSamples);
    void addMidiEvents (TrackPlayer&, juce::int64 pos, int numSamples);
    void renderMetronome (juce::AudioBuffer<float>& out, int outOffset, int numSamples, juce::int64 pos);
    void renderPreview (juce::AudioBuffer<float>& out, int outOffset, int numSamples);
    void processMasterEffects (juce::AudioBuffer<float>& out, int outOffset, int numSamples);

    void finishRecording();
    void prepareAll();

    // Compilation du modèle
    void handleAsyncUpdate() override;
    std::unique_ptr<Snapshot> compileSnapshot (double sr);
    void syncPlayers (std::unique_ptr<Snapshot> newSnapshot);
    void applyTrackParams (TrackPlayer&, const juce::ValueTree& track);
    TrackPlayer* findPlayer (int trackId) const;
    std::unique_ptr<juce::AudioProcessor> createProcessor (const juce::ValueTree& node, juce::String& error);
    void destroyProcessors (std::vector<std::unique_ptr<juce::AudioProcessor>>&);

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override              { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override       { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override               { triggerAsyncUpdate(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
