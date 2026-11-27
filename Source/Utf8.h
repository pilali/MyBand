#pragma once

#include <JuceHeader.h>

/** Littéral de chaîne UTF-8 : "Réglages"_u
    juce::String (const char*) suppose de l'ASCII ; les textes accentués de l'interface
    doivent donc être décodés explicitement en UTF-8. */
inline juce::String operator""_u (const char* text, std::size_t length)
{
    return juce::String::fromUTF8 (text, (int) length);
}
