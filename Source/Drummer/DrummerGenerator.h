#pragma once

#include "DrummerStyles.h"
#include "Model/Project.h"

namespace Drummer
{
    /** Réglages d'une région de batteur (stockés comme propriétés de la REGION). */
    struct Params
    {
        juce::String style { "leo" };
        float complexity = 0.45f;   // simple → complexe
        float loudness = 0.6f;      // doux → fort
        float fills = 0.5f;         // fréquence et longueur des fills
        float swing = 0.0f;         // 0 = droit, 1 = ternaire
        float feel = 0.0f;          // -1 = en avant, +1 = en arrière (s'ajoute au style)
        float humanize = 0.6f;      // 0 = quantifié, 1 = très humain
        bool percussion = false;
        int cymbal = 0;             // 0 = auto, 1 = charleston, 2 = ride
        int seed = 1;

        static Params fromRegion (const juce::ValueTree& region);
        void writeTo (juce::ValueTree& region, juce::UndoManager*) const;
        static Params defaultsFor (const Style&);
    };

    /** Découpage d'une mesure en pulsations (unités en doubles-croches). */
    struct Meter
    {
        struct Pulse
        {
            int start = 0, length = 4;
            char role = 'K';   // K = appui (grosse caisse), S = contretemps (caisse claire), X = temps faible
        };

        int numerator = 4, denominator = 4;
        int bar16 = 16;            // longueur de la mesure en doubles-croches
        bool compound = false;     // 6/8, 9/8, 12/8 : pulsation à la noire pointée
        std::vector<Pulse> pulses;

        double beatsPerBar() const { return bar16 / 4.0; }
        static Meter analyse (int numerator, int denominator);
    };

    /** Génère les notes (General MIDI, canal 10 implicite) d'une région de batteur.
        Les positions renvoyées sont relatives au début de la région, en temps (noires).
        La génération est déterministe : mêmes réglages ⇒ mêmes notes. */
    std::vector<NoteData> generate (const Params&, int numerator, int denominator, double tempo,
                                    double regionStartBeat, double regionLengthBeats);
}
