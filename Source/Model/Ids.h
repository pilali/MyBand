#pragma once

#include <JuceHeader.h>

/** Identifiants des nœuds et propriétés du modèle (ValueTree).

    PROJECT
      ├─ SECTIONS
      │    └─ SECTION          (id, name, bars) : parties du morceau, à la suite depuis la mesure 1
      ├─ TRACKS
      │    └─ TRACK            (id, name, type = "audio" | "midi", volume, pan, …)
      │         ├─ INSTRUMENT  (kind = "builtin" | "plugin", preset | desc + state)
      │         ├─ EFFECTS
      │         │    └─ PLUGIN (desc, state, bypass)
      │         └─ REGION      (start, length, offset, file | NOTE…)
      │              └─ NOTE   (pitch, start, length, velocity)
*/
namespace IDs
{
   #define MYBAND_ID(name) inline const juce::Identifier name { #name };

    // Nœuds
    MYBAND_ID (PROJECT)
    MYBAND_ID (TRACKS)
    MYBAND_ID (TRACK)
    MYBAND_ID (REGION)
    MYBAND_ID (NOTE)
    MYBAND_ID (INSTRUMENT)
    MYBAND_ID (EFFECTS)
    MYBAND_ID (PLUGIN)
    MYBAND_ID (SECTIONS)
    MYBAND_ID (SECTION)

    // Projet
    MYBAND_ID (name)
    MYBAND_ID (tempo)
    MYBAND_ID (numerator)
    MYBAND_ID (denominator)
    MYBAND_ID (key)
    MYBAND_ID (cycleEnabled)
    MYBAND_ID (cycleStart)
    MYBAND_ID (cycleEnd)
    MYBAND_ID (masterVolume)
    MYBAND_ID (metronome)
    MYBAND_ID (nextId)
    MYBAND_ID (version)

    // Piste
    MYBAND_ID (id)
    MYBAND_ID (type)
    MYBAND_ID (colour)
    MYBAND_ID (volume)
    MYBAND_ID (pan)
    MYBAND_ID (mute)
    MYBAND_ID (solo)
    MYBAND_ID (monitor)
    MYBAND_ID (inputChannel)   // piste audio : premier canal d'entrée physique (0 = entrée 1)
    MYBAND_ID (inputStereo)    // piste audio : paire stéréo (inputChannel, inputChannel + 1)
    MYBAND_ID (armed)          // piste armée pour l'enregistrement (plusieurs à la fois possibles)
    MYBAND_ID (outputChannel)  // -1 = sortie principale, sinon premier canal de la paire de sortie séparée
    MYBAND_ID (reverbSend)
    MYBAND_ID (echoSend)

    // Région
    MYBAND_ID (start)
    MYBAND_ID (length)
    MYBAND_ID (offset)
    MYBAND_ID (file)
    MYBAND_ID (sourceBpm)
    MYBAND_ID (gain)
    MYBAND_ID (looped)
    MYBAND_ID (contentLength)
    MYBAND_ID (loopStart)
    MYBAND_ID (autoLimiter)
    MYBAND_ID (bars)

    // Note
    MYBAND_ID (pitch)
    MYBAND_ID (velocity)

    // Instrument / plugin
    MYBAND_ID (kind)
    MYBAND_ID (preset)
    MYBAND_ID (desc)
    MYBAND_ID (state)
    MYBAND_ID (bypass)
    MYBAND_ID (pluginFiles)

    // Batteur virtuel (propriétés d'une région de batteur et de sa piste)
    MYBAND_ID (drummer)
    MYBAND_ID (complexity)
    MYBAND_ID (loudness)
    MYBAND_ID (fills)
    MYBAND_ID (swing)
    MYBAND_ID (feel)
    MYBAND_ID (humanize)
    MYBAND_ID (percussion)
    MYBAND_ID (cymbal)
    MYBAND_ID (seed)

   #undef MYBAND_ID
}

namespace TrackTypes
{
    inline const juce::String audio { "audio" };
    inline const juce::String midi  { "midi" };
}
