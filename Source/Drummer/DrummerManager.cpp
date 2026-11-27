#include "DrummerManager.h"

using namespace juce;

DrummerManager::DrummerManager (Project& p) : project (p)
{
    project.state.addListener (this);
}

DrummerManager::~DrummerManager()
{
    project.state.removeListener (this);
}

bool DrummerManager::isDrummerRegion (const ValueTree& r)
{
    return r.hasType (IDs::REGION) && r.hasProperty (IDs::drummer);
}

bool DrummerManager::isDrummerTrack (const ValueTree& t)
{
    return t.hasType (IDs::TRACK) && t.hasProperty (IDs::drummer);
}

//==============================================================================
ValueTree DrummerManager::createDrummerTrack (Project& p, const String& styleId, double lengthBeats)
{
    const auto& style = Drummer::findStyle (styleId);
    auto track = p.addTrack (TrackTypes::midi, "Batteur", style.kit);
    track.setProperty (IDs::drummer, style.id, &p.undo);
    track.setProperty (IDs::reverbSend, 0.12, &p.undo);

    auto region = createDrummerRegion (p, track, 0.0, lengthBeats);
    setDrummer (p, region, style.id);
    return track;
}

ValueTree DrummerManager::createDrummerRegion (Project& p, ValueTree track, double startBeat, double lengthBeats)
{
    // reprend les réglages de la région la plus proche avant celle-ci, sinon ceux du batteur de la piste
    ValueTree previous;
    for (auto r : track)
        if (isDrummerRegion (r) && (double) r[IDs::start] <= startBeat
             && (! previous.isValid() || (double) r[IDs::start] > (double) previous[IDs::start]))
            previous = r;

    auto params = previous.isValid() ? Drummer::Params::fromRegion (previous)
                                     : Drummer::Params::defaultsFor (Drummer::findStyle (track[IDs::drummer].toString()));
    params.seed = Random::getSystemRandom().nextInt (1 << 20) + 1;

    auto region = p.addMidiRegion (track, startBeat, lengthBeats, Drummer::findStyle (params.style).name);
    params.writeTo (region, &p.undo);
    return region;
}

void DrummerManager::setDrummer (Project& p, ValueTree region, const String& styleId)
{
    const auto& style = Drummer::findStyle (styleId);
    auto current = Drummer::Params::fromRegion (region);
    auto params = Drummer::Params::defaultsFor (style);

    // on garde ce que l'utilisateur a réglé sur le pavé et les fills, le style apporte son swing
    if (region.hasProperty (IDs::complexity))
    {
        params.complexity = current.complexity;
        params.loudness = current.loudness;
        params.fills = current.fills;
        params.percussion = current.percussion;
    }

    params.seed = current.seed;
    params.writeTo (region, &p.undo);
    region.setProperty (IDs::name, style.name, &p.undo);

    auto track = region.getParent();
    if (track.isValid())
    {
        track.setProperty (IDs::drummer, style.id, &p.undo);

        // le kit suit le batteur, sauf si la piste utilise un plugin de batterie
        auto inst = track.getChildWithName (IDs::INSTRUMENT);
        if (inst.isValid() && inst[IDs::kind].toString() == "builtin")
            inst.setProperty (IDs::preset, style.kit, &p.undo);
    }
}

void DrummerManager::convertToMidi (Project& p, ValueTree region)
{
    for (auto id : { IDs::drummer, IDs::complexity, IDs::loudness, IDs::fills, IDs::swing, IDs::feel,
                     IDs::humanize, IDs::percussion, IDs::cymbal, IDs::seed })
        region.removeProperty (id, &p.undo);

    region.setProperty (IDs::contentLength, region[IDs::length], &p.undo);
}

//==============================================================================
void DrummerManager::regenerate (ValueTree region)
{
    if (! isDrummerRegion (region) || ! region.getParent().isValid())
        return;

    const ScopedValueSetter<bool> svs (busy, true);
    const auto params = Drummer::Params::fromRegion (region);
    const double start = region[IDs::start];
    const double length = region[IDs::length];

    auto notes = Drummer::generate (params, project.getNumerator(), project.getDenominator(),
                                    project.getTempo(), start, length);

    region.setProperty (IDs::offset, 0.0, nullptr);
    region.setProperty (IDs::looped, false, nullptr);
    region.setProperty (IDs::contentLength, length, nullptr);
    region.removeAllChildren (nullptr);

    for (auto& n : notes)
    {
        ValueTree note (IDs::NOTE);
        note.setProperty (IDs::pitch, n.pitch, nullptr);
        note.setProperty (IDs::start, n.start, nullptr);
        note.setProperty (IDs::length, n.length, nullptr);
        note.setProperty (IDs::velocity, n.velocity, nullptr);
        region.appendChild (note, nullptr);
    }
}

void DrummerManager::regenerateAllNow()
{
    for (auto track : project.getTracks())
        for (auto r : track)
            if (isDrummerRegion (r))
                regenerate (r);
}

void DrummerManager::handleAsyncUpdate()
{
    if (regenerateAll)
    {
        regenerateAll = false;
        pending.clear();
        regenerateAllNow();
        return;
    }

    auto todo = pending;
    pending.clear();

    for (auto& r : todo)
        regenerate (r);
}

void DrummerManager::collect (const ValueTree& tree)
{
    if (isDrummerRegion (tree))
    {
        pending.addIfNotAlreadyThere (tree);
        triggerAsyncUpdate();
        return;
    }

    for (auto child : tree)
        if (child.hasType (IDs::TRACKS) || child.hasType (IDs::TRACK) || child.hasType (IDs::REGION))
            collect (child);
}

void DrummerManager::valueTreePropertyChanged (ValueTree& tree, const Identifier& prop)
{
    if (busy)
        return;

    if (tree.hasType (IDs::PROJECT) && (prop == IDs::tempo || prop == IDs::numerator || prop == IDs::denominator))
    {
        regenerateAll = true;
        triggerAsyncUpdate();
        return;
    }

    if (! tree.hasType (IDs::REGION) || prop == IDs::name || prop == IDs::id)
        return;

    // une région qui vient d'être convertie en MIDI ne doit plus être touchée
    if (isDrummerRegion (tree))
        collect (tree);
}

void DrummerManager::valueTreeChildAdded (ValueTree&, ValueTree& child)
{
    if (! busy && (child.hasType (IDs::TRACKS) || child.hasType (IDs::TRACK) || child.hasType (IDs::REGION)))
        collect (child);
}
