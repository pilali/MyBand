#pragma once

#include <JuceHeader.h>
#include "Utf8.h"

/** Les batteurs virtuels : chacun a un genre, un kit par défaut et une « personnalité »
    (placement, notes fantômes, syncopes, fills…) qui guide le générateur. */
namespace Drummer
{
    enum class Genre { popRock, funk, hipHop, electro, jazz, ballad, hardRock };

    struct Style
    {
        juce::String id, name, genre, description, kit;
        juce::Colour colour;
        Genre kind = Genre::popRock;

        float swing = 0.0f;          // swing par défaut (0..1)
        bool swing16 = false;        // swing sur les doubles-croches (sinon sur les croches)
        float feelMs = 0.0f;         // > 0 : joue en arrière du temps, < 0 : en avant
        float jitterMs = 5.0f;       // imprécision rythmique maximale (humanisation à 100 %)
        float velocityJitter = 1.0f; // variabilité des nuances
        float ghostNotes = 0.0f;     // notes fantômes à la caisse claire
        float kickBusy = 0.5f;       // goût pour les grosses caisses syncopées
        float openHat = 0.3f;        // charleston ouvert
        float fillBusy = 0.5f;       // densité des fills
        bool fourOnFloor = false;    // grosse caisse sur chaque temps
        bool electronicFills = false;// roulements de caisse claire plutôt que toms
        int percussionNote = 54;     // tambourin, shaker, claps…
    };

    const std::vector<Style>& getStyles();
    const Style& findStyle (const juce::String& id);

    /** Kits de batterie intégrés (noms de presets de BuiltinInstrument). */
    juce::StringArray getKitNames();
    bool isDrumKit (const juce::String& presetName);
}
