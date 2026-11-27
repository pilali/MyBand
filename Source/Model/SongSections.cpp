#include "SongSections.h"

using namespace juce;

namespace SongSections
{
namespace
{
    constexpr double eps = 1.0e-6;
    int editDepth = 0;   // > 0 pendant une opération : l'allongement automatique se tait

    struct ScopedEdit
    {
        ScopedEdit()  { ++editDepth; }
        ~ScopedEdit() { --editDepth; }
    };

    double beatsPerBar (const Project& p)    { return p.getBeatsPerBar(); }

    String letterName (int n)
    {
        String s;
        for (++n; n > 0; n = (n - 1) / 26)
            s = String::charToString ((juce_wchar) ('A' + (n - 1) % 26)) + s;
        return s;
    }

    /** Premier nom « Partie X » libre. */
    String nextFreeName (const Project& p)
    {
        StringArray used;
        for (auto s : getSections (p))
            used.add (s[IDs::name].toString());

        for (int i = 0;; ++i)
        {
            auto name = "Partie " + letterName (i);
            if (! used.contains (name))
                return name;
        }
    }

    ValueTree makeSection (Project& p, const String& name, int bars)
    {
        ValueTree s (IDs::SECTION);
        s.setProperty (IDs::id, p.createNewId(), nullptr);
        s.setProperty (IDs::name, name, nullptr);
        s.setProperty (IDs::bars, jlimit (1, maxBars, bars), nullptr);
        return s;
    }

    Array<ValueTree> allRegions (const Project& p)
    {
        Array<ValueTree> regions;
        for (auto track : p.getTracks())
            for (auto r : track)
                if (r.hasType (IDs::REGION))
                    regions.add (r);
        return regions;
    }

    /** Coupe les régions à cheval sur ce temps. */
    void splitAt (Project& p, double beat)
    {
        for (auto r : allRegions (p))
        {
            const double start = r[IDs::start];
            const double end = start + (double) r[IDs::length];
            if (start < beat - eps && end > beat + eps)
                p.splitRegion (r, beat);
        }
    }

    /** Régions qui commencent dans [from, to). */
    Array<ValueTree> regionsIn (const Project& p, double from, double to)
    {
        Array<ValueTree> result;
        for (auto r : allRegions (p))
        {
            const double start = r[IDs::start];
            if (start >= from - eps && start < to - eps)
                result.add (r);
        }
        return result;
    }

    void shiftFrom (Project& p, double from, double delta)
    {
        for (auto r : regionsIn (p, from, 1.0e12))
            r.setProperty (IDs::start, jmax (0.0, (double) r[IDs::start] + delta), &p.undo);
    }

    /** Garde la même partie choisie après une opération (le cycle suit ses nouvelles limites). */
    struct KeepSelection
    {
        explicit KeepSelection (Project& proj) : p (proj)
        {
            selected = getSection (p, getSelectedIndex (p));
        }

        ~KeepSelection()
        {
            const int index = indexOf (p, selected);
            if (selected.isValid() && index >= 0)
                select (p, index);
            else if (selected.isValid())
                select (p, jmin (formerIndex, getNumSections (p) - 1));
        }

        Project& p;
        ValueTree selected;
        int formerIndex = getSelectedIndex (p);   // initialisé avant le corps du constructeur
    };
}

//==============================================================================
ValueTree getSections (const Project& p)              { return p.state.getChildWithName (IDs::SECTIONS); }
int getNumSections (const Project& p)                 { return getSections (p).getNumChildren(); }
ValueTree getSection (const Project& p, int index)    { return getSections (p).getChild (index); }
int indexOf (const Project& p, const ValueTree& s)    { return getSections (p).indexOf (s); }
int getBars (const ValueTree& s)                      { return jlimit (1, maxBars, (int) s.getProperty (IDs::bars, defaultBars)); }

int getFirstBar (const Project& p, int index)
{
    int bar = 1;
    for (int i = 0; i < index; ++i)
        bar += getBars (getSection (p, i));
    return bar;
}

double getStartBeat (const Project& p, int index)     { return (getFirstBar (p, index) - 1) * beatsPerBar (p); }
double getLengthBeats (const Project& p, int index)   { return getBars (getSection (p, index)) * beatsPerBar (p); }
double getEndBeat (const Project& p, int index)       { return getStartBeat (p, index) + getLengthBeats (p, index); }
double getSongEndBeat (const Project& p)              { return getStartBeat (p, getNumSections (p)); }

Colour sectionColour (int index)
{
    static const Colour colours[] = { Colour (0xff64d2ff), Colour (0xffbf5af2), Colour (0xff30d158),
                                      Colour (0xffff9f0a), Colour (0xffff375f), Colour (0xff5e5ce6) };
    return colours[(size_t) index % std::size (colours)];
}

int indexAtBeat (const Project& p, double beat)
{
    const int n = getNumSections (p);
    for (int i = 0; i < n; ++i)
        if (beat < getEndBeat (p, i) - eps)
            return i;
    return n - 1;
}

void ensureSections (Project& p)
{
    auto sections = getSections (p);

    if (! sections.isValid())
    {
        sections = ValueTree (IDs::SECTIONS);
        p.state.addChild (sections, 0, nullptr);
    }

    if (sections.getNumChildren() > 0)
        return;

    const int contentBars = (int) std::ceil (p.getEndBeat() / beatsPerBar (p) - eps);
    sections.appendChild (makeSection (p, "Partie A", jmax (defaultBars, contentBars)), nullptr);
}

//==============================================================================
int getSelectedIndex (const Project& p)
{
    if (! (bool) p.state[IDs::cycleEnabled])
        return -1;

    const double cs = p.state[IDs::cycleStart];
    const double ce = p.state[IDs::cycleEnd];

    for (int i = 0; i < getNumSections (p); ++i)
        if (std::abs (getStartBeat (p, i) - cs) < eps && std::abs (getEndBeat (p, i) - ce) < eps)
            return i;

    return -1;
}

void select (Project& p, int index)
{
    if (index < 0 || index >= getNumSections (p))
    {
        p.state.setProperty (IDs::cycleEnabled, false, &p.undo);
        return;
    }

    p.state.setProperty (IDs::cycleStart, getStartBeat (p, index), &p.undo);
    p.state.setProperty (IDs::cycleEnd, getEndBeat (p, index), &p.undo);
    p.state.setProperty (IDs::cycleEnabled, true, &p.undo);
}

//==============================================================================
void setBars (Project& p, int index, int bars)
{
    auto section = getSection (p, index);
    bars = jlimit (1, maxBars, bars);
    if (! section.isValid() || bars == getBars (section))
        return;

    const ScopedEdit edit;
    p.undo.beginNewTransaction ("Longueur de la partie");
    const KeepSelection keep (p);

    const double start = getStartBeat (p, index);
    const double oldEnd = getEndBeat (p, index);
    const double newEnd = start + bars * beatsPerBar (p);
    const bool isLast = index == getNumSections (p) - 1;

    if (! isLast)
        splitAt (p, oldEnd);

    if (newEnd < oldEnd)
    {
        // ce qui dépasse de la partie raccourcie disparaît (annulable)
        splitAt (p, newEnd);
        for (auto r : regionsIn (p, newEnd, isLast ? 1.0e12 : oldEnd))
            r.getParent().removeChild (r, &p.undo);
    }

    if (! isLast)
        shiftFrom (p, oldEnd, newEnd - oldEnd);

    section.setProperty (IDs::bars, bars, &p.undo);
}

void addSection (Project& p)
{
    const ScopedEdit edit;
    p.undo.beginNewTransaction ("Nouvelle partie");

    // le contenu au-delà de la dernière partie (s'il y en a) reste à sa place, la nouvelle partie démarre à la fin
    auto section = makeSection (p, nextFreeName (p), defaultBars);
    getSections (p).appendChild (section, &p.undo);
    select (p, getNumSections (p) - 1);
}

void duplicateSection (Project& p, int index)
{
    auto section = getSection (p, index);
    if (! section.isValid())
        return;

    const ScopedEdit edit;
    p.undo.beginNewTransaction ("Dupliquer la partie");

    const double start = getStartBeat (p, index);
    const double end = getEndBeat (p, index);
    const double length = end - start;

    splitAt (p, start);
    splitAt (p, end);

    const auto originals = regionsIn (p, start, end);
    shiftFrom (p, end, length);

    for (auto r : originals)
    {
        auto copy = r.createCopy();
        copy.setProperty (IDs::id, p.createNewId(), nullptr);
        copy.setProperty (IDs::start, (double) r[IDs::start] + length, nullptr);
        r.getParent().appendChild (copy, &p.undo);
    }

    auto clone = makeSection (p, nextFreeName (p), getBars (section));
    getSections (p).addChild (clone, index + 1, &p.undo);
    select (p, index + 1);
}

void deleteSection (Project& p, int index)
{
    if (getNumSections (p) <= 1 || ! getSection (p, index).isValid())
        return;

    const ScopedEdit edit;
    p.undo.beginNewTransaction ("Supprimer la partie");
    const bool wasSelected = getSelectedIndex (p) == index;

    const double start = getStartBeat (p, index);
    const double end = getEndBeat (p, index);

    splitAt (p, start);
    splitAt (p, end);

    for (auto r : regionsIn (p, start, end))
        r.getParent().removeChild (r, &p.undo);

    shiftFrom (p, end, start - end);
    getSections (p).removeChild (index, &p.undo);

    if (wasSelected)
        select (p, jmin (index, getNumSections (p) - 1));
}

void moveSection (Project& p, int from, int to)
{
    const int n = getNumSections (p);
    if (from < 0 || from >= n || to < 0 || to >= n || from == to)
        return;

    const ScopedEdit edit;
    p.undo.beginNewTransaction ("Déplacer la partie");
    const KeepSelection keep (p);

    // seules les parties entre les deux positions changent de place
    const int lo = jmin (from, to), hi = jmax (from, to);
    for (int i = lo; i <= hi; ++i)
        splitAt (p, getStartBeat (p, i));
    splitAt (p, getEndBeat (p, hi));

    std::vector<std::pair<ValueTree, Array<ValueTree>>> moved;
    for (int i = lo; i <= hi; ++i)
        moved.push_back ({ getSection (p, i), regionsIn (p, getStartBeat (p, i), getEndBeat (p, i)) });

    std::vector<double> oldStarts;
    for (int i = lo; i <= hi; ++i)
        oldStarts.push_back (getStartBeat (p, i));

    getSections (p).moveChild (from, to, &p.undo);

    for (size_t k = 0; k < moved.size(); ++k)
    {
        const double delta = getStartBeat (p, indexOf (p, moved[k].first)) - oldStarts[k];
        if (std::abs (delta) > eps)
            for (auto r : moved[k].second)
                r.setProperty (IDs::start, (double) r[IDs::start] + delta, &p.undo);
    }
}

void renameSection (Project& p, int index, const String& name)
{
    auto section = getSection (p, index);
    if (! section.isValid() || name.trim().isEmpty() || name == section[IDs::name].toString())
        return;

    p.undo.beginNewTransaction ("Renommer la partie");
    section.setProperty (IDs::name, name.trim(), &p.undo);
}

//==============================================================================
AutoExtender::AutoExtender (Project& p) : project (p)
{
    project.state.addListener (this);
}

AutoExtender::~AutoExtender()
{
    project.state.removeListener (this);
}

void AutoExtender::check (const ValueTree& region)
{
    if (editDepth > 0 || project.undo.isPerformingUndoRedo() || ! region.hasType (IDs::REGION))
        return;

    const int n = getNumSections (project);
    if (n == 0)
        return;

    const double end = (double) region[IDs::start] + (double) region[IDs::length];
    const double songEnd = getSongEndBeat (project);

    if (end > songEnd + eps)
    {
        auto last = getSection (project, n - 1);
        const int extra = (int) std::ceil ((end - songEnd) / beatsPerBar (project) - eps);
        const bool wasSelected = getSelectedIndex (project) == n - 1;
        last.setProperty (IDs::bars, jmin (maxBars, getBars (last) + extra), &project.undo);
        if (wasSelected)
            select (project, n - 1);
    }
}

void AutoExtender::valueTreePropertyChanged (ValueTree& tree, const Identifier& prop)
{
    if (prop == IDs::start || prop == IDs::length)
        check (tree);
}

void AutoExtender::valueTreeChildAdded (ValueTree&, ValueTree& child)
{
    check (child);
}
}
