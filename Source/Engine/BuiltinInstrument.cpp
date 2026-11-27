#include "BuiltinInstrument.h"
#include "Utf8.h"

using namespace juce;

namespace
{
    constexpr float twoPi = MathConstants<float>::twoPi;

    /** Dent de scie à bande limitée (polyBLEP). */
    inline float polyBlep (float t, float dt)
    {
        if (t < dt)        { t /= dt; return t + t - t * t - 1.0f; }
        if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
        return 0.0f;
    }

    /** Filtre passe-bas à variables d'état (TPT), stable même avec modulation rapide. */
    struct SimpleLowPass
    {
        float ic1 = 0, ic2 = 0;
        void reset() { ic1 = ic2 = 0; }

        float process (float x, float cutoff, float resonance, float sampleRate)
        {
            const float g = std::tan (MathConstants<float>::pi * jlimit (20.0f, sampleRate * 0.45f, cutoff) / sampleRate);
            const float k = 2.0f - 2.0f * jlimit (0.0f, 0.95f, resonance);
            const float a1 = 1.0f / (1.0f + g * (g + k));
            const float a2 = g * a1;
            const float a3 = g * a2;
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return v2;
        }
    };

    struct AnySound : public SynthesiserSound
    {
        bool appliesToNote (int) override    { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    //==============================================================================
    class BuiltinVoice : public SynthesiserVoice
    {
    public:
        explicit BuiltinVoice (const BuiltinInstrument::Params& p) : params (p) {}

        bool canPlaySound (SynthesiserSound*) override { return true; }

        void startNote (int midiNote, float vel, SynthesiserSound*, int) override
        {
            note = midiNote;
            velocity = vel;
            frequency = (float) MidiMessage::getMidiNoteInHertz (midiNote);
            time = 0.0f;
            phases.fill (0.0f);
            for (int i = 0; i < (int) phases.size(); ++i)
                phases[(size_t) i] = random.nextFloat();  // départ décorrélé pour les unissons

            modPhase = 0.0f;
            filter.reset();
            filter2.reset();
            released = false;
            releaseLevel = 0.0f;
            releaseTime = 0.0f;
            level = 0.0f;

            if (params.engine == BuiltinInstrument::Params::Engine::drums)
                setupDrum (midiNote);
        }

        void stopNote (float, bool allowTailOff) override
        {
            if (! allowTailOff)
            {
                clearCurrentNote();
                return;
            }

            if (params.engine == BuiltinInstrument::Params::Engine::drums)
                return;  // les sons de batterie vont jusqu'au bout

            if (! released)
            {
                released = true;
                releaseLevel = level;
                releaseTime = 0.0f;
            }
        }

        void pitchWheelMoved (int) override {}
        void controllerMoved (int, int) override {}

        void renderNextBlock (AudioBuffer<float>& out, int startSample, int numSamples) override
        {
            if (! isVoiceActive())
                return;

            const float sr = (float) getSampleRate();
            const float dt = 1.0f / sr;

            for (int i = 0; i < numSamples; ++i)
            {
                float sample = 0.0f;

                if (params.engine == BuiltinInstrument::Params::Engine::drums)
                {
                    sample = renderDrum (sr);

                    if (time > drumLength)
                    {
                        clearCurrentNote();
                        return;
                    }
                }
                else
                {
                    const float env = envelope (dt);

                    if (env <= 0.0f && released)
                    {
                        clearCurrentNote();
                        return;
                    }

                    sample = renderTone (sr) * env;
                }

                sample *= params.gain * velocity;

                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                    out.addSample (ch, startSample + i, sample);

                time += dt;
            }
        }

    private:
        const BuiltinInstrument::Params& params;
        int note = 60;
        float velocity = 1.0f, frequency = 440.0f, time = 0.0f;
        std::array<float, 4> phases {};
        float modPhase = 0.0f;
        bool released = false;
        float level = 0.0f, releaseLevel = 0.0f, releaseTime = 0.0f;
        SimpleLowPass filter, filter2;
        Random random;

        // Batterie
        enum class Drum { kick, snare, clap, hatClosed, hatOpen, tom, crash, ride, rim };
        Drum drum = Drum::kick;
        float drumLength = 0.5f, drumPitch = 100.0f;

        //==============================================================================
        float envelope (float dt)
        {
            float decay = params.decay;

            if (params.keyTrackedDecay)
                decay *= std::pow (2.0f, (60 - note) / 24.0f) * 3.0f;

            if (! released)
            {
                if (time < params.attack)
                    level = time / params.attack;
                else
                {
                    const float t = time - params.attack;
                    level = params.sustain + (1.0f - params.sustain) * std::exp (-t / jmax (0.001f, decay));
                }
                return level;
            }

            releaseTime += dt;
            level = releaseLevel * std::exp (-releaseTime / jmax (0.001f, params.release * 0.3f));
            return level < 0.0005f ? 0.0f : level;
        }

        float renderTone (float sr)
        {
            using E = BuiltinInstrument::Params::Engine;
            float s = 0.0f;
            const float inc = frequency / sr;

            switch (params.engine)
            {
                case E::additive:
                {
                    // piano : partiels légèrement inharmoniques, les harmoniques s'éteignent plus vite
                    static constexpr float amps[] = { 1.0f, 0.45f, 0.25f, 0.12f };
                    for (int h = 0; h < 4; ++h)
                    {
                        const float partial = (float) (h + 1) * (1.0f + 0.0004f * (float) (h * h));
                        const float a = amps[h] * std::exp (-time * (1.0f + (float) h * 2.5f));
                        s += a * std::sin (twoPi * phases[(size_t) h]);
                        phases[(size_t) h] += inc * partial;
                        phases[(size_t) h] -= std::floor (phases[(size_t) h]);
                    }
                    s *= 0.6f;
                    // petite attaque de marteau
                    s += (random.nextFloat() * 2.0f - 1.0f) * 0.15f * std::exp (-time * 120.0f);
                    break;
                }

                case E::fm:
                {
                    // piano électrique : FM 1:1 avec indice qui décroît
                    const float index = 2.2f * std::exp (-time * 3.0f) * velocity + 0.2f;
                    const float mod = std::sin (twoPi * modPhase) * index;
                    s = std::sin (twoPi * phases[0] + mod);
                    // « tine » aigu
                    s += 0.15f * std::sin (twoPi * phases[1]) * std::exp (-time * 8.0f);
                    modPhase += inc;          modPhase -= std::floor (modPhase);
                    phases[0] += inc;         phases[0] -= std::floor (phases[0]);
                    phases[1] += inc * 14.0f; phases[1] -= std::floor (phases[1]);
                    break;
                }

                case E::organ:
                {
                    static constexpr float ratios[] = { 0.5f, 1.0f, 2.0f, 3.0f };
                    static constexpr float amps[]   = { 0.6f, 1.0f, 0.5f, 0.3f };
                    for (int h = 0; h < 4; ++h)
                    {
                        s += amps[h] * std::sin (twoPi * phases[(size_t) h]);
                        phases[(size_t) h] += inc * ratios[h];
                        phases[(size_t) h] -= std::floor (phases[(size_t) h]);
                    }
                    s *= 0.4f;
                    break;
                }

                case E::subtractive:
                default:
                {
                    const int n = jlimit (1, 3, params.numOscillators);
                    for (int o = 0; o < n; ++o)
                    {
                        const float det = (o == 0) ? 0.0f : (o == 1 ? params.detune : -params.detune);
                        const float d = inc * std::pow (2.0f, det / 12.0f);
                        auto& ph = phases[(size_t) o];
                        s += (2.0f * ph - 1.0f) - polyBlep (ph, d);
                        ph += d;
                        ph -= std::floor (ph);
                    }
                    s /= (float) n;

                    if (params.subLevel > 0.0f)
                    {
                        auto& ph = phases[3];
                        s += params.subLevel * (ph < 0.5f ? 1.0f : -1.0f);
                        ph += inc * 0.5f;
                        ph -= std::floor (ph);
                    }

                    const float env = std::exp (-time / jmax (0.01f, params.decay));
                    const float cutoff = params.cutoff * (1.0f + params.filterEnv * env) * (0.6f + 0.4f * velocity);
                    s = filter.process (s, cutoff, params.resonance, sr);
                    break;
                }
            }

            return s;
        }

        //==============================================================================
        void setupDrum (int n)
        {
            switch (n)
            {
                case 35: case 36:                  drum = Drum::kick;      drumLength = 0.45f; drumPitch = 55.0f; break;
                case 37:                           drum = Drum::rim;       drumLength = 0.08f; drumPitch = 900.0f; break;
                case 38: case 40:                  drum = Drum::snare;     drumLength = 0.30f; drumPitch = 190.0f; break;
                case 39:                           drum = Drum::clap;      drumLength = 0.30f; break;
                case 42: case 44:                  drum = Drum::hatClosed; drumLength = 0.06f; break;
                case 46:                           drum = Drum::hatOpen;   drumLength = 0.40f; break;
                case 41: case 43:                  drum = Drum::tom;       drumLength = 0.45f; drumPitch = 90.0f;  break;
                case 45: case 47:                  drum = Drum::tom;       drumLength = 0.40f; drumPitch = 130.0f; break;
                case 48: case 50:                  drum = Drum::tom;       drumLength = 0.35f; drumPitch = 180.0f; break;
                case 49: case 52: case 55: case 57: drum = Drum::crash;    drumLength = 1.60f; break;
                case 51: case 53: case 59:         drum = Drum::ride;      drumLength = 1.00f; break;
                default:                           drum = Drum::tom;       drumLength = 0.3f;
                                                   drumPitch = (float) MidiMessage::getMidiNoteInHertz (n) * 0.5f; break;
            }
        }

        float noise() { return random.nextFloat() * 2.0f - 1.0f; }

        float renderDrum (float sr)
        {
            const float t = time;
            float s = 0.0f;

            auto sine = [&] (float f)
            {
                phases[0] += f / sr;
                phases[0] -= std::floor (phases[0]);
                return std::sin (twoPi * phases[0]);
            };

            switch (drum)
            {
                case Drum::kick:
                {
                    const float f = drumPitch + 140.0f * std::exp (-t * 35.0f);
                    s = sine (f) * std::exp (-t * 7.0f) * 1.4f;
                    s += noise() * 0.25f * std::exp (-t * 300.0f);
                    s = std::tanh (s * 1.5f);
                    break;
                }
                case Drum::snare:
                {
                    const float tone = sine (drumPitch + 60.0f * std::exp (-t * 40.0f)) * std::exp (-t * 18.0f);
                    const float n = filter.process (noise(), 7000.0f, 0.1f, sr) * std::exp (-t * 13.0f);
                    s = tone * 0.6f + n * 0.9f;
                    break;
                }
                case Drum::clap:
                {
                    float env = std::exp (-t * 18.0f);
                    for (float burst : { 0.0f, 0.011f, 0.022f })
                        if (t >= burst && t < burst + 0.01f)
                            env = jmax (env, std::exp (-(t - burst) * 200.0f));
                    s = filter.process (noise(), 1800.0f, 0.5f, sr) * env * 1.6f;
                    break;
                }
                case Drum::hatClosed:
                case Drum::hatOpen:
                {
                    const float decay = (drum == Drum::hatClosed) ? 60.0f : 7.0f;
                    const float x = noise();
                    const float hp = x - filter.process (x, 7000.0f, 0.0f, sr);
                    s = hp * std::exp (-t * decay) * 0.7f;
                    break;
                }
                case Drum::tom:
                {
                    const float f = drumPitch * (1.0f + 0.5f * std::exp (-t * 20.0f));
                    s = sine (f) * std::exp (-t * 8.0f);
                    break;
                }
                case Drum::crash:
                case Drum::ride:
                {
                    const float x = noise();
                    const float hp = x - filter.process (x, drum == Drum::crash ? 4000.0f : 6000.0f, 0.0f, sr);
                    const float decay = (drum == Drum::crash) ? 2.5f : 4.0f;
                    s = hp * std::exp (-t * decay) * (drum == Drum::crash ? 0.55f : 0.35f);
                    if (drum == Drum::ride)
                        s += sine (3200.0f) * 0.05f * std::exp (-t * 3.0f);
                    break;
                }
                case Drum::rim:
                {
                    s = (sine (drumPitch) * 0.6f + noise() * 0.4f) * std::exp (-t * 60.0f);
                    break;
                }
            }

            // fondu de sortie pour éviter les clics
            const float fade = jlimit (0.0f, 1.0f, (drumLength - t) / 0.02f);
            return s * fade * 2.5f;
        }
    };
}

//==============================================================================
BuiltinInstrument::BuiltinInstrument (const String& name)
    : AudioProcessor (BusesProperties().withOutput ("Sortie", AudioChannelSet::stereo(), true)),
      presetName (name),
      params (paramsForPreset (name))
{
    const int numVoices = params.engine == Params::Engine::drums ? 24 : 16;

    for (int i = 0; i < numVoices; ++i)
        synth.addVoice (new BuiltinVoice (params));

    synth.addSound (new AnySound());
}

StringArray BuiltinInstrument::getPresetNames()
{
    return { "Piano", "Piano électrique"_u, "Orgue", "Synthé Lead"_u, "Nappe", "Basse", "Batterie" };
}

BuiltinInstrument::Params BuiltinInstrument::paramsForPreset (const String& name)
{
    Params p;
    using E = Params::Engine;

    if (name == "Piano")
    {
        p.engine = E::additive; p.attack = 0.002f; p.decay = 0.8f; p.sustain = 0.0f; p.release = 0.4f;
        p.keyTrackedDecay = true; p.gain = 0.35f;
    }
    else if (name == "Piano électrique"_u)
    {
        p.engine = E::fm; p.attack = 0.002f; p.decay = 1.5f; p.sustain = 0.15f; p.release = 0.5f; p.gain = 0.3f;
    }
    else if (name == "Orgue")
    {
        p.engine = E::organ; p.attack = 0.01f; p.decay = 0.1f; p.sustain = 1.0f; p.release = 0.08f; p.gain = 0.22f;
    }
    else if (name == "Synthé Lead"_u)
    {
        p.engine = E::subtractive; p.numOscillators = 2; p.detune = 0.12f; p.attack = 0.005f; p.decay = 0.25f;
        p.sustain = 0.8f; p.release = 0.15f; p.cutoff = 2200.0f; p.filterEnv = 2.0f; p.resonance = 0.35f; p.gain = 0.22f;
    }
    else if (name == "Nappe")
    {
        p.engine = E::subtractive; p.numOscillators = 3; p.detune = 0.18f; p.attack = 0.6f; p.decay = 1.0f;
        p.sustain = 0.9f; p.release = 1.4f; p.cutoff = 1600.0f; p.filterEnv = 0.3f; p.resonance = 0.1f; p.gain = 0.18f;
    }
    else if (name == "Basse")
    {
        p.engine = E::subtractive; p.numOscillators = 1; p.subLevel = 0.6f; p.attack = 0.003f; p.decay = 0.18f;
        p.sustain = 0.6f; p.release = 0.08f; p.cutoff = 450.0f; p.filterEnv = 4.0f; p.resonance = 0.3f; p.gain = 0.35f;
    }
    else if (name == "Batterie")
    {
        p.engine = E::drums; p.gain = 0.5f;
    }

    return p;
}

void BuiltinInstrument::prepareToPlay (double sampleRate, int)
{
    synth.setCurrentPlaybackSampleRate (sampleRate);
}

void BuiltinInstrument::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    buffer.clear();
    synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());
}
