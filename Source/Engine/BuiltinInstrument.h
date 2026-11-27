#pragma once

#include <JuceHeader.h>

/** Instruments intégrés (synthèse pure, aucun échantillon) pour que MyBand
    soit utilisable sans aucun plugin installé : piano, piano électrique,
    orgue, synthé lead, nappe, basse et batterie (mapping General MIDI). */
class BuiltinInstrument : public juce::AudioProcessor
{
public:
    explicit BuiltinInstrument (const juce::String& presetName);
    ~BuiltinInstrument() override = default;

    static juce::StringArray getPresetNames();

    juce::String getPresetName() const     { return presetName; }

    //==============================================================================
    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    const juce::String getName() const override        { return presetName; }
    double getTailLengthSeconds() const override       { return 2.0; }
    bool acceptsMidi() const override                  { return true; }
    bool producesMidi() const override                 { return false; }
    bool isMidiEffect() const override                 { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override                    { return false; }
    int getNumPrograms() override                      { return 1; }
    int getCurrentProgram() override                   { return 0; }
    void setCurrentProgram (int) override              {}
    const juce::String getProgramName (int) override   { return presetName; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    /** Paramètres de synthèse d'un preset. */
    struct Params
    {
        enum class Engine { additive, fm, organ, subtractive, drums };
        Engine engine = Engine::subtractive;
        float attack = 0.005f, decay = 0.3f, sustain = 0.7f, release = 0.2f;
        float cutoff = 4000.0f, filterEnv = 0.0f, resonance = 0.2f;
        float detune = 0.0f;           // en demi-tons, pour les oscillateurs supplémentaires
        int numOscillators = 1;
        float subLevel = 0.0f;         // sous-oscillateur (une octave plus bas)
        float gain = 0.25f;
        bool keyTrackedDecay = false;  // piano : les aigus s'éteignent plus vite

        /** Réglages d'un kit de batterie synthétisé (mapping General MIDI). */
        struct DrumKit
        {
            float kickPitch = 55, kickSweep = 140, kickSweepRate = 35, kickDecay = 7, kickClick = 0.25f, kickDrive = 1.5f;
            float snarePitch = 190, snareToneDecay = 18, snareNoiseDecay = 13, snareNoiseCut = 7000,
                  snareTone = 0.6f, snareNoise = 0.9f, snareAttack = 0;           // snareAttack > 0 : balais
            float hatCut = 7000, hatClosedDecay = 60, hatOpenDecay = 7, hatMetallic = 0, hatLevel = 0.7f;
            float tomScale = 1, tomDecay = 8;
            float cymbalCut = 4000, crashDecay = 2.5f, rideDecay = 4, cymbalLevel = 1;
            float clapCut = 1800, clapLevel = 1.6f;
            float lofi = 0, toneCut = 20000;
        };

        DrumKit kit;
    };

    static Params paramsForPreset (const juce::String& presetName);

private:
    juce::String presetName;
    Params params;
    std::unique_ptr<juce::Synthesiser> synth;
    float toneState[2] {}, held[2] {};
    int holdCounter = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BuiltinInstrument)
};
