#pragma once

#include <JuceHeader.h>

/** Charge les fichiers audio en mémoire et met en cache :
    - le fichier décodé à sa fréquence d'origine ;
    - des versions rééchantillonnées (fréquence du périphérique × calage au tempo) ;
    - des « peaks » pour dessiner les formes d'onde.

    Thread-safe ; les buffers sont immuables une fois créés et partagés via shared_ptr. */
class AudioClipCache
{
public:
    explicit AudioClipCache (juce::AudioFormatManager& fm) : formatManager (fm) {}

    struct Clip
    {
        juce::AudioBuffer<float> buffer;
        double sampleRate = 44100.0;
        double bpm = 0.0;  // tempo lu dans les métadonnées (Apple Loops, ACID…), 0 si inconnu

        double getLengthSeconds() const { return buffer.getNumSamples() / sampleRate; }
    };

    struct Peaks
    {
        std::vector<float> mins, maxs;   // un couple min/max par bloc de samplesPerPeak échantillons
        int samplesPerPeak = 256;
        double sampleRate = 44100.0;
        juce::int64 numSamples = 0;
    };

    using ClipPtr = std::shared_ptr<const Clip>;
    using BufferPtr = std::shared_ptr<const juce::AudioBuffer<float>>;
    using PeaksPtr = std::shared_ptr<const Peaks>;

    ClipPtr getClip (const juce::File& file);

    /** Renvoie le fichier étiré d'un facteur `lengthRatio` (longueur sortie / longueur source). */
    BufferPtr getResampled (const juce::File& file, double lengthRatio);

    PeaksPtr getPeaks (const juce::File& file);

    /** Lit le tempo dans les métadonnées d'un fichier sans le décoder entièrement. */
    double readBpmFromMetadata (const juce::File& file);

    void clearResampled();

private:
    juce::AudioFormatManager& formatManager;
    juce::CriticalSection lock;
    std::map<juce::String, ClipPtr> clips;
    std::map<juce::String, BufferPtr> resampled;
    std::map<juce::String, PeaksPtr> peaks;

    static double bpmFromMetadata (const juce::StringPairArray&);
};
