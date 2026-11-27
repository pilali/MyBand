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
        enum class Drum { kick, snare, clap, hatClosed, hatPedal, hatOpen, tom, crash, ride, rideBell, rim,
                          tambourine, cowbell, shaker };
        Drum drum = Drum::kick;
        float drumLength = 0.5f, drumPitch = 100.0f;
        std::array<float, 6> metalPhases {};

    public:
        /** Le charleston fermé étouffe le charleston ouvert, comme sur une vraie batterie. */
        void chokeOpenHat()
        {
            if (isVoiceActive() && params.engine == BuiltinInstrument::Params::Engine::drums && drum == Drum::hatOpen)
                drumLength = jmin (drumLength, time + 0.025f);
        }

    private:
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
            const auto& k = params.kit;
            auto len = [] (float decayRate) { return jlimit (0.05f, 4.0f, 5.0f / jmax (0.1f, decayRate)); };

            switch (n)
            {
                case 35: case 36: drum = Drum::kick;  drumLength = len (k.kickDecay); drumPitch = k.kickPitch * (n == 35 ? 0.9f : 1.0f); break;
                case 37:          drum = Drum::rim;   drumLength = 0.08f; drumPitch = 900.0f; break;
                case 38: case 40: drum = Drum::snare; drumLength = len (jmin (k.snareToneDecay, k.snareNoiseDecay)) + k.snareAttack;
                                  drumPitch = k.snarePitch; break;
                case 39:          drum = Drum::clap;  drumLength = 0.3f; break;
                case 42:          drum = Drum::hatClosed; drumLength = len (k.hatClosedDecay); break;
                case 44:          drum = Drum::hatPedal;  drumLength = len (k.hatClosedDecay * 1.3f); break;
                case 46:          drum = Drum::hatOpen;   drumLength = len (k.hatOpenDecay); break;
                case 41: case 43: drum = Drum::tom; drumLength = len (k.tomDecay * 0.9f); drumPitch = 90.0f * k.tomScale;  break;
                case 45: case 47: drum = Drum::tom; drumLength = len (k.tomDecay);        drumPitch = 130.0f * k.tomScale; break;
                case 48: case 50: drum = Drum::tom; drumLength = len (k.tomDecay * 1.1f); drumPitch = 180.0f * k.tomScale; break;
                case 49: case 52: case 55: case 57: drum = Drum::crash; drumLength = len (k.crashDecay); break;
                case 51: case 59: drum = Drum::ride;     drumLength = len (k.rideDecay); break;
                case 53:          drum = Drum::rideBell; drumLength = 1.5f; break;
                case 54:          drum = Drum::tambourine; drumLength = 0.25f; break;
                case 56:          drum = Drum::cowbell;  drumLength = 0.35f; break;
                case 69: case 70: case 82: drum = Drum::shaker; drumLength = 0.16f; break;
                default:          drum = Drum::tom; drumLength = 0.3f;
                                  drumPitch = (float) MidiMessage::getMidiNoteInHertz (n) * 0.5f; break;
            }
        }

        float noise() { return random.nextFloat() * 2.0f - 1.0f; }

        /** Bruit métallique façon boîte à rythmes : six oscillateurs carrés inharmoniques. */
        float metal (float sr)
        {
            static constexpr float freqs[] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
            float s = 0.0f;
            for (size_t i = 0; i < 6; ++i)
            {
                metalPhases[i] += freqs[i] * 2.0f / sr;
                metalPhases[i] -= std::floor (metalPhases[i]);
                s += metalPhases[i] < 0.5f ? 1.0f : -1.0f;
            }
            return s / 6.0f;
        }

        float renderDrum (float sr)
        {
            const auto& k = params.kit;
            const float t = time;
            float s = 0.0f;

            auto sine = [&] (float f, size_t i = 0)
            {
                phases[i] += f / sr;
                phases[i] -= std::floor (phases[i]);
                return std::sin (twoPi * phases[i]);
            };

            auto highPass = [&] (float x, float cut) { return x - filter.process (x, cut, 0.0f, sr); };

            switch (drum)
            {
                case Drum::kick:
                {
                    const float f = drumPitch + k.kickSweep * std::exp (-t * k.kickSweepRate);
                    s = sine (f) * std::exp (-t * k.kickDecay) * 1.4f;
                    s += noise() * k.kickClick * std::exp (-t * 300.0f);
                    s = std::tanh (s * k.kickDrive);
                    break;
                }
                case Drum::snare:
                {
                    const float tone = sine (drumPitch + 60.0f * std::exp (-t * 40.0f)) * std::exp (-t * k.snareToneDecay);
                    float n = filter.process (noise(), k.snareNoiseCut, 0.1f, sr) * std::exp (-t * k.snareNoiseDecay);
                    if (k.snareAttack > 0.0f)   // balais : attaque frottée
                        n *= jmin (1.0f, t / k.snareAttack) * (0.7f + 0.3f * std::sin (t * 180.0f));
                    s = tone * k.snareTone + n * k.snareNoise;
                    break;
                }
                case Drum::clap:
                {
                    float env = std::exp (-t * 18.0f);
                    for (float burst : { 0.0f, 0.011f, 0.022f })
                        if (t >= burst && t < burst + 0.01f)
                            env = jmax (env, std::exp (-(t - burst) * 200.0f));
                    s = filter.process (noise(), k.clapCut, 0.5f, sr) * env * k.clapLevel;
                    break;
                }
                case Drum::hatClosed:
                case Drum::hatPedal:
                case Drum::hatOpen:
                {
                    const float decay = drum == Drum::hatOpen ? k.hatOpenDecay : (drum == Drum::hatPedal ? k.hatClosedDecay * 1.3f : k.hatClosedDecay);
                    const float x = noise() * (1.0f - k.hatMetallic) + metal (sr) * k.hatMetallic * 1.5f;
                    s = highPass (x, k.hatCut) * std::exp (-t * decay) * k.hatLevel * (drum == Drum::hatPedal ? 0.55f : 1.0f);
                    break;
                }
                case Drum::tom:
                {
                    const float f = drumPitch * (1.0f + 0.5f * std::exp (-t * 20.0f));
                    s = sine (f) * std::exp (-t * k.tomDecay);
                    s += noise() * 0.1f * std::exp (-t * 80.0f);
                    break;
                }
                case Drum::crash:
                case Drum::ride:
                {
                    const float x = noise() * (1.0f - k.hatMetallic * 0.5f) + metal (sr) * k.hatMetallic * 0.7f;
                    const float hp = highPass (x, drum == Drum::crash ? k.cymbalCut : k.cymbalCut * 1.5f);
                    const float decay = drum == Drum::crash ? k.crashDecay : k.rideDecay;
                    s = hp * std::exp (-t * decay) * (drum == Drum::crash ? 0.55f : 0.32f) * k.cymbalLevel;
                    if (drum == Drum::ride)
                        s += (sine (3200.0f) * 0.05f + highPass (noise(), 9000.0f) * 0.25f * std::exp (-t * 60.0f)) * std::exp (-t * 3.0f);
                    break;
                }
                case Drum::rideBell:
                {
                    s = (sine (720.0f, 0) * 0.5f + sine (1080.0f, 1) * 0.35f + sine (1625.0f, 2) * 0.2f) * std::exp (-t * 3.0f) * 0.45f;
                    s += highPass (noise(), 6000.0f) * 0.15f * std::exp (-t * 8.0f);
                    break;
                }
                case Drum::rim:
                {
                    s = (sine (drumPitch) * 0.6f + noise() * 0.4f) * std::exp (-t * 60.0f);
                    break;
                }
                case Drum::tambourine:
                {
                    const float jingle = 0.75f + 0.25f * std::sin (twoPi * 33.0f * t);
                    s = highPass (noise(), 7500.0f) * std::exp (-t * 16.0f) * jingle * 0.9f;
                    break;
                }
                case Drum::cowbell:
                {
                    const float a = sine (562.0f, 0) > 0 ? 1.0f : -1.0f;
                    const float b = sine (845.0f, 1) > 0 ? 1.0f : -1.0f;
                    s = filter.process ((a + b) * 0.5f, 2600.0f, 0.4f, sr) * std::exp (-t * 11.0f) * 0.55f;
                    break;
                }
                case Drum::shaker:
                {
                    const float env = t < 0.012f ? t / 0.012f : std::exp (-(t - 0.012f) * 38.0f);
                    s = highPass (noise(), 6500.0f) * env * 0.7f;
                    break;
                }
            }

            // fondu de sortie pour éviter les clics
            const float fade = jlimit (0.0f, 1.0f, (drumLength - t) / 0.02f);
            return s * fade * 2.5f;
        }
    };

    class DrumSynth : public Synthesiser
    {
    public:
        void noteOn (int channel, int note, float velocity) override
        {
            if (note == 42 || note == 44)
                for (auto* v : voices)
                    if (auto* bv = dynamic_cast<BuiltinVoice*> (v))
                        bv->chokeOpenHat();

            Synthesiser::noteOn (channel, note, velocity);
        }
    };
}

//==============================================================================
BuiltinInstrument::BuiltinInstrument (const String& name)
    : AudioProcessor (BusesProperties().withOutput ("Sortie", AudioChannelSet::stereo(), true)),
      presetName (name),
      params (paramsForPreset (name))
{
    const bool drums = params.engine == Params::Engine::drums;
    synth = drums ? std::make_unique<DrumSynth>() : std::make_unique<Synthesiser>();

    for (int i = 0; i < (drums ? 32 : 16); ++i)
        synth->addVoice (new BuiltinVoice (params));

    synth->addSound (new AnySound());
}

StringArray BuiltinInstrument::getPresetNames()
{
    return { "Piano", "Piano électrique"_u, "Orgue", "Synthé Lead"_u, "Nappe", "Basse",
             "Batterie", "Batterie Vintage", "Batterie Jazz", "Batterie Lo-Fi", "Boîte à rythmes 808"_u, "Boîte à rythmes Électro"_u };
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
    else if (name == "Batterie" || name.startsWith ("Batterie ") || name.startsWith ("Boîte à rythmes"_u))
    {
        p.engine = E::drums; p.gain = 0.3f;
        auto& k = p.kit;

        if (name == "Batterie Vintage")
        {
            k.kickPitch = 62; k.kickSweep = 90; k.kickDecay = 9; k.kickClick = 0.12f; k.kickDrive = 1.2f;
            k.snarePitch = 210; k.snareToneDecay = 14; k.snareNoiseDecay = 10; k.snareNoiseCut = 4500; k.snareTone = 0.8f;
            k.hatCut = 5500; k.hatClosedDecay = 45; k.cymbalCut = 3000; k.crashDecay = 2.0f; k.toneCut = 9000;
        }
        else if (name == "Batterie Jazz")
        {
            k.kickPitch = 70; k.kickSweep = 60; k.kickDecay = 10; k.kickClick = 0.05f; k.kickDrive = 1.0f;
            k.snareTone = 0.25f; k.snareNoise = 0.8f; k.snareNoiseCut = 3500; k.snareNoiseDecay = 8; k.snareAttack = 0.012f;
            k.hatCut = 6000; k.hatLevel = 0.5f; k.tomScale = 1.25f; k.cymbalCut = 5000; k.rideDecay = 2.2f;
            k.cymbalLevel = 1.1f; k.toneCut = 12000;
        }
        else if (name == "Batterie Lo-Fi")
        {
            k.kickDrive = 2.2f; k.snareNoiseCut = 5000; k.hatCut = 5000; k.lofi = 1.0f; k.toneCut = 4500;
        }
        else if (name == "Boîte à rythmes 808"_u)
        {
            k.kickPitch = 48; k.kickSweep = 60; k.kickSweepRate = 18; k.kickDecay = 1.6f; k.kickClick = 0.05f; k.kickDrive = 1.1f;
            k.snarePitch = 180; k.snareTone = 0.7f; k.snareNoiseCut = 9000; k.snareNoiseDecay = 16;
            k.hatMetallic = 1.0f; k.hatCut = 8000; k.hatClosedDecay = 45; k.hatOpenDecay = 6;
            k.tomScale = 0.8f; k.tomDecay = 4; k.clapCut = 1200; k.clapLevel = 1.8f; k.cymbalCut = 6000;
        }
        else if (name == "Boîte à rythmes Électro"_u)
        {
            k.kickPitch = 52; k.kickSweep = 220; k.kickSweepRate = 45; k.kickDecay = 5; k.kickClick = 0.4f; k.kickDrive = 2.5f;
            k.snarePitch = 200; k.snareTone = 0.45f; k.snareNoise = 1.1f; k.snareNoiseCut = 10000; k.snareNoiseDecay = 11;
            k.hatCut = 9500; k.hatClosedDecay = 70; k.hatOpenDecay = 5; k.clapCut = 1500; k.clapLevel = 2.0f; k.cymbalCut = 7000;
        }
    }

    return p;
}

void BuiltinInstrument::prepareToPlay (double sampleRate, int)
{
    synth->setCurrentPlaybackSampleRate (sampleRate);
}

void BuiltinInstrument::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    buffer.clear();
    synth->renderNextBlock (buffer, midi, 0, buffer.getNumSamples());

    const auto& k = params.kit;
    if (params.engine != Params::Engine::drums || (k.lofi <= 0.0f && k.toneCut >= 19000.0f))
        return;

    // couleur du kit : passe-bas doux et, pour le Lo-Fi, sous-échantillonnage + réduction de résolution
    const float coeff = std::exp (-MathConstants<float>::twoPi * k.toneCut / (float) getSampleRate());
    const int numCh = jmin (2, buffer.getNumChannels());

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const bool hold = k.lofi > 0.0f && (holdCounter++ % 3) != 0;

        for (int ch = 0; ch < numCh; ++ch)
        {
            float x = buffer.getSample (ch, i);

            if (k.lofi > 0.0f)
            {
                if (! hold)
                    held[ch] = std::round (x * 48.0f) / 48.0f;
                x = held[ch];
            }

            toneState[ch] = x + coeff * (toneState[ch] - x);
            buffer.setSample (ch, i, toneState[ch]);
        }
    }
}
