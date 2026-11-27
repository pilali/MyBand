#include "Project.h"
#include "Utf8.h"
#include "SongSections.h"

using namespace juce;

Project::Project()
{
    state = createEmptyProjectTree();
    SongSections::ensureSections (*this);
}

ValueTree Project::createEmptyProjectTree()
{
    ValueTree p (IDs::PROJECT);
    p.setProperty (IDs::version, 1, nullptr);
    p.setProperty (IDs::name, "Mon morceau", nullptr);
    p.setProperty (IDs::tempo, 120.0, nullptr);
    p.setProperty (IDs::numerator, 4, nullptr);
    p.setProperty (IDs::denominator, 4, nullptr);
    p.setProperty (IDs::key, "C", nullptr);
    p.setProperty (IDs::cycleEnabled, false, nullptr);
    p.setProperty (IDs::cycleStart, 0.0, nullptr);
    p.setProperty (IDs::cycleEnd, 16.0, nullptr);
    p.setProperty (IDs::masterVolume, 0.8, nullptr);
    p.setProperty (IDs::metronome, false, nullptr);
    p.setProperty (IDs::nextId, 1, nullptr);
    p.appendChild (ValueTree (IDs::SECTIONS), nullptr);
    p.appendChild (ValueTree (IDs::TRACKS), nullptr);
    return p;
}

void Project::resetToNew()
{
    auto fresh = createEmptyProjectTree();
    state.copyPropertiesAndChildrenFrom (fresh, nullptr);
    currentFile = File();

    SongSections::ensureSections (*this);
    addTrack (TrackTypes::midi, "Piano", "Piano");
    undo.clearUndoHistory();
}

String Project::getName() const
{
    if (currentFile != File())
        return currentFile.getFileNameWithoutExtension();

    return state[IDs::name].toString();
}

File Project::pluginFilesFolderFor (const File& songFile)
{
    if (songFile != File())
        return songFile.getSiblingFile (songFile.getFileNameWithoutExtension() + " - Fichiers");

    return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("MyBand").getChildFile ("Fichiers de plugins");
}

void Project::copyPluginFiles (const File& from, const File& to) const
{
    // Les chemins relatifs des nœuds de plugins (propriété pluginFiles) désignent des fichiers
    // du dossier du projet : quand le projet change de place, ils doivent le suivre.
    std::function<void (const ValueTree&)> visit = [&] (const ValueTree& node)
    {
        const auto files = JSON::parse (node[IDs::pluginFiles].toString());

        if (auto* obj = files.getDynamicObject())
        {
            for (auto& p : obj->getProperties())
            {
                const auto path = p.value.toString();
                if (path.isEmpty() || File::isAbsolutePath (path))
                    continue;

                const auto src = from.getChildFile (path);
                const auto dst = to.getChildFile (path);

                if (src.existsAsFile() && ! dst.existsAsFile())
                {
                    dst.getParentDirectory().createDirectory();
                    src.copyFileTo (dst);
                }
            }
        }

        for (const auto& child : node)
            visit (child);
    };

    visit (state);
}

bool Project::saveTo (const File& file)
{
    if (onBeforeSave)
        onBeforeSave();

    const auto oldFolder = getPluginFilesFolder();
    const auto newFolder = pluginFilesFolderFor (file);

    if (oldFolder != newFolder)
        copyPluginFiles (oldFolder, newFolder);

    state.setProperty (IDs::name, file.getFileNameWithoutExtension(), nullptr);

    if (auto xml = state.createXml())
    {
        if (xml->writeTo (file))
        {
            currentFile = file;
            return true;
        }
    }

    return false;
}

bool Project::loadFrom (const File& file, String& error)
{
    auto xml = parseXML (file);

    if (xml == nullptr)
    {
        error = "Impossible de lire le fichier.";
        return false;
    }

    auto loaded = ValueTree::fromXml (*xml);

    if (! loaded.hasType (IDs::PROJECT))
    {
        error = "Ce fichier n'est pas un morceau MyBand.";
        return false;
    }

    if (! loaded.getChildWithName (IDs::TRACKS).isValid())
        loaded.appendChild (ValueTree (IDs::TRACKS), nullptr);

    state.copyPropertiesAndChildrenFrom (loaded, nullptr);
    SongSections::ensureSections (*this);   // morceaux antérieurs aux parties : une partie couvre le contenu
    currentFile = file;
    undo.clearUndoHistory();
    return true;
}

void Project::setTempo (double bpm)
{
    state.setProperty (IDs::tempo, jlimit (40.0, 300.0, bpm), &undo);
}

double Project::getEndBeat() const
{
    double end = 0.0;

    for (auto track : getTracks())
        for (auto region : track)
            if (region.hasType (IDs::REGION))
                end = jmax (end, (double) region[IDs::start] + (double) region[IDs::length]);

    return end;
}

double Project::getSongEndBeat() const
{
    return jmax (getEndBeat(), SongSections::getSongEndBeat (*this));
}

ValueTree Project::findTrack (int trackId) const
{
    for (auto t : getTracks())
        if ((int) t[IDs::id] == trackId)
            return t;

    return {};
}

int Project::createNewId()
{
    const int next = state.getProperty (IDs::nextId, 1);
    state.setProperty (IDs::nextId, next + 1, nullptr);
    return next;
}

String Project::presetForCategory (const String& category)
{
    auto c = category.toLowerCase();

    if (c.contains ("drum") || c.contains ("batterie") || c.contains ("beat") || c.contains ("percussion"))
        return "Batterie";
    if (c.contains ("bass"))
        return "Basse";
    if (c.contains ("synth"))
        return "Synthé Lead"_u;
    if (c.contains ("pad") || c.contains ("nappe") || c.contains ("string") || c.contains ("cordes"))
        return "Nappe";
    if (c.contains ("organ") || c.contains ("orgue"))
        return "Orgue";
    if (c.contains ("electric") || c.contains ("électrique"_u) || c.contains ("rhodes"))
        return "Piano électrique"_u;

    return "Piano";
}

Colour Project::getTrackColour (const ValueTree& t)
{
    if (t.hasProperty (IDs::colour))
        return Colour::fromString (t[IDs::colour].toString());

    if (isMidiTrack (t))
    {
        const auto preset = t.getChildWithName (IDs::INSTRUMENT)[IDs::preset].toString();
        if (t.hasProperty (IDs::drummer) || preset.startsWith ("Batterie") || preset.startsWith ("Boîte"_u))
            return Colour (0xffe0b03a);

        return Colour (0xff4cc35a);
    }

    return Colour (0xff2f8fe8);
}

ValueTree Project::addTrack (const String& type, const String& name, const String& builtinPreset, int index)
{
    ValueTree t (IDs::TRACK);
    t.setProperty (IDs::id, createNewId(), nullptr);
    t.setProperty (IDs::name, name, nullptr);
    t.setProperty (IDs::type, type, nullptr);
    t.setProperty (IDs::volume, 0.8, nullptr);
    t.setProperty (IDs::pan, 0.0, nullptr);
    t.setProperty (IDs::mute, false, nullptr);
    t.setProperty (IDs::solo, false, nullptr);
    t.setProperty (IDs::monitor, false, nullptr);
    t.setProperty (IDs::reverbSend, 0.15, nullptr);
    t.setProperty (IDs::echoSend, 0.0, nullptr);

    if (type == TrackTypes::midi)
    {
        ValueTree inst (IDs::INSTRUMENT);
        inst.setProperty (IDs::kind, "builtin", nullptr);
        inst.setProperty (IDs::preset, builtinPreset.isNotEmpty() ? builtinPreset : String ("Piano"), nullptr);
        t.appendChild (inst, nullptr);
    }

    t.appendChild (ValueTree (IDs::EFFECTS), nullptr);

    getTracks().addChild (t, index, &undo);
    return t;
}

void Project::deleteTrack (const ValueTree& track)
{
    getTracks().removeChild (track, &undo);
}

ValueTree Project::addAudioRegion (ValueTree track, const File& file, double startBeat, double lengthBeats,
                                   double sourceBpm, bool looped, const String& name)
{
    ValueTree r (IDs::REGION);
    r.setProperty (IDs::id, createNewId(), nullptr);
    r.setProperty (IDs::name, name, nullptr);
    r.setProperty (IDs::start, startBeat, nullptr);
    r.setProperty (IDs::length, lengthBeats, nullptr);
    r.setProperty (IDs::offset, 0.0, nullptr);
    r.setProperty (IDs::file, file.getFullPathName(), nullptr);
    r.setProperty (IDs::sourceBpm, sourceBpm, nullptr);
    r.setProperty (IDs::contentLength, lengthBeats, nullptr);
    r.setProperty (IDs::gain, 1.0, nullptr);
    r.setProperty (IDs::looped, looped, nullptr);
    track.appendChild (r, &undo);
    return r;
}

ValueTree Project::addMidiRegion (ValueTree track, double startBeat, double lengthBeats,
                                  const String& name, const std::vector<NoteData>& notes, bool looped)
{
    ValueTree r (IDs::REGION);
    r.setProperty (IDs::id, createNewId(), nullptr);
    r.setProperty (IDs::name, name, nullptr);
    r.setProperty (IDs::start, startBeat, nullptr);
    r.setProperty (IDs::length, lengthBeats, nullptr);
    r.setProperty (IDs::offset, 0.0, nullptr);
    r.setProperty (IDs::contentLength, lengthBeats, nullptr);
    r.setProperty (IDs::looped, looped, nullptr);

    for (auto& n : notes)
    {
        ValueTree note (IDs::NOTE);
        note.setProperty (IDs::pitch, n.pitch, nullptr);
        note.setProperty (IDs::start, n.start, nullptr);
        note.setProperty (IDs::length, n.length, nullptr);
        note.setProperty (IDs::velocity, n.velocity, nullptr);
        r.appendChild (note, nullptr);
    }

    track.appendChild (r, &undo);
    return r;
}

ValueTree Project::addNote (ValueTree region, const NoteData& n)
{
    ValueTree note (IDs::NOTE);
    note.setProperty (IDs::pitch, n.pitch, nullptr);
    note.setProperty (IDs::start, n.start, nullptr);
    note.setProperty (IDs::length, n.length, nullptr);
    note.setProperty (IDs::velocity, n.velocity, nullptr);
    region.appendChild (note, &undo);
    return note;
}

void Project::splitRegion (ValueTree region, double atBeat)
{
    const double start = region[IDs::start];
    const double length = region[IDs::length];

    if (atBeat <= start + 0.01 || atBeat >= start + length - 0.01)
        return;

    auto track = region.getParent();
    auto right = region.createCopy();
    right.setProperty (IDs::id, createNewId(), nullptr);
    right.setProperty (IDs::start, atBeat, nullptr);
    right.setProperty (IDs::length, start + length - atBeat, nullptr);
    right.setProperty (IDs::offset, (double) region[IDs::offset] + (atBeat - start), nullptr);

    region.setProperty (IDs::length, atBeat - start, &undo);
    track.appendChild (right, &undo);
}

void Project::setRegionLooped (ValueTree region, bool shouldLoop)
{
    if (shouldLoop == (bool) region[IDs::looped])
        return;

    if (shouldLoop)
    {
        const double length = region[IDs::length];
        const double offset = region[IDs::offset];

        if (region.hasProperty (IDs::file))
        {
            region.setProperty (IDs::loopStart, offset, &undo);
        }
        else
        {
            for (int i = region.getNumChildren(); --i >= 0;)
            {
                auto n = region.getChild (i);
                const double ns = (double) n[IDs::start] - offset;

                if (ns < 0.0 || ns >= length)
                {
                    region.removeChild (i, &undo);
                    continue;
                }

                n.setProperty (IDs::start, ns, &undo);
                if (ns + (double) n[IDs::length] > length)
                    n.setProperty (IDs::length, length - ns, &undo);
            }

            region.setProperty (IDs::offset, 0.0, &undo);
            region.removeProperty (IDs::loopStart, &undo);
        }

        region.setProperty (IDs::contentLength, length, &undo);
    }

    region.setProperty (IDs::looped, shouldLoop, &undo);
}

ValueTree Project::duplicateRegion (ValueTree region)
{
    auto track = region.getParent();
    auto copy = region.createCopy();
    copy.setProperty (IDs::id, createNewId(), nullptr);
    copy.setProperty (IDs::start, (double) region[IDs::start] + (double) region[IDs::length], nullptr);
    track.appendChild (copy, &undo);
    return copy;
}
