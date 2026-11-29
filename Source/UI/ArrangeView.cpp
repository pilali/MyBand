#include "ArrangeView.h"
#include "Utf8.h"
#include "Engine/BuiltinInstrument.h"
#include "Drummer/DrummerManager.h"
#include "Model/SongSections.h"
#include "SectionsPanel.h"
#include "Platform.h"

using namespace juce;

namespace
{
    Path iconForTrack (const ValueTree& track)
    {
        if (! Project::isMidiTrack (track))
            return Icons::waveform();

        const auto preset = track.getChildWithName (IDs::INSTRUMENT)[IDs::preset].toString();
        return (DrummerManager::isDrummerTrack (track) || Drummer::isDrumKit (preset)) ? Icons::drums() : Icons::keyboard();
    }

    String instrumentLabel (const ValueTree& track)
    {
        if (! Project::isMidiTrack (track))
            return "Enregistreur audio";

        auto inst = track.getChildWithName (IDs::INSTRUMENT);
        const auto name = inst.isValid() ? PluginHost::getDisplayName (inst) : String ("Aucun instrument");

        if (DrummerManager::isDrummerTrack (track))
            return Drummer::findStyle (track[IDs::drummer].toString()).name + "  ·  "_u + name;

        return name;
    }

    /** Décodage d'une boucle glissée depuis le navigateur. */
    struct LoopDrag
    {
        File file;
        double bpm = 0;
        String category;
        bool isMidi = false;

        static bool parse (const var& description, LoopDrag& out)
        {
            auto lines = StringArray::fromLines (description.toString());
            if (lines.size() < 5 || lines[0] != "myband-loop")
                return false;
            out.file = File (lines[1]);
            out.bpm = lines[2].getDoubleValue();
            out.category = lines[3];
            out.isMidi = lines[4] == "1";
            return true;
        }
    };

    bool isSupportedFile (const String& path)
    {
        const auto ext = File (path).getFileExtension().toLowerCase();
        return StringArray { ".wav", ".aif", ".aiff", ".caf", ".flac", ".mp3", ".ogg", ".mid", ".midi" }.contains (ext);
    }
}

//==============================================================================
// TrackHeader

TrackHeader::TrackHeader (AppContext& c, ValueTree t) : track (t), ctx (c)
{
    track.addListener (this);

    muteButton.setClickingTogglesState (true);
    soloButton.setClickingTogglesState (true);
    monitorButton.setClickingTogglesState (true);
    muteButton.setColour (TextButton::buttonOnColourId, Colour (0xff64d2ff));
    soloButton.setColour (TextButton::buttonOnColourId, Theme::cycle);
    muteButton.setTooltip ("Muet");
    soloButton.setTooltip ("Solo");

    muteButton.onClick = [this] { track.setProperty (IDs::mute, muteButton.getToggleState(), &ctx.project.undo); };
    soloButton.onClick = [this] { track.setProperty (IDs::solo, soloButton.getToggleState(), &ctx.project.undo); };
    monitorButton.onClick = [this] { track.setProperty (IDs::monitor, monitorButton.getToggleState(), nullptr); };
    armButton.setClickingTogglesState (true);
    armButton.onClick = [this] { track.setProperty (IDs::armed, armButton.getToggleState(), nullptr); };

    volume.setSliderStyle (Slider::LinearHorizontal);
    volume.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    volume.setRange (0.0, 1.2);
    volume.setDoubleClickReturnValue (true, 0.8);
    volume.setTooltip ("Volume de la piste");
    volume.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Volume"); };
    volume.onValueChange = [this] { track.setProperty (IDs::volume, volume.getValue(), &ctx.project.undo); };

    addAndMakeVisible (muteButton);
    addAndMakeVisible (soloButton);
    addAndMakeVisible (volume);
    addAndMakeVisible (armButton);

    if (! Project::isMidiTrack (track))
        addAndMakeVisible (monitorButton);

    updateFromModel();
}

TrackHeader::~TrackHeader()
{
    track.removeListener (this);
}

void TrackHeader::updateFromModel()
{
    muteButton.setToggleState (track[IDs::mute], dontSendNotification);
    soloButton.setToggleState (track[IDs::solo], dontSendNotification);
    monitorButton.setToggleState (track[IDs::monitor], dontSendNotification);
    armButton.setToggleState (track[IDs::armed], dontSendNotification);
    if (! volume.isMouseButtonDown())
        volume.setValue (track.getProperty (IDs::volume, 0.8), dontSendNotification);
    repaint();
}

void TrackHeader::valueTreePropertyChanged (ValueTree&, const Identifier&)
{
    updateFromModel();
}

void TrackHeader::updateLevel()
{
    const float l = ctx.engine.getTrackLevel (track[IDs::id]);
    if (std::abs (l - level) > 0.005f)
    {
        level = l;
        repaint (getLocalBounds().removeFromBottom (5));
    }
}

void TrackHeader::paint (Graphics& g)
{
    const bool selected = (int) track[IDs::id] == ctx.edit.selectedTrackId;
    const auto colour = Project::getTrackColour (track);

    g.setColour (selected ? Theme::panelLight : Theme::panel);
    g.fillRect (getLocalBounds());

    if (selected)
    {
        g.setColour (colour);
        g.fillRect (0, 0, 4, getHeight());
    }

    // icône d'instrument
    auto icon = iconArea.toFloat();
    g.setGradientFill (ColourGradient (colour.brighter (0.25f), icon.getX(), icon.getY(),
                                       colour.darker (0.35f), icon.getX(), icon.getBottom(), false));
    g.fillRoundedRectangle (icon, 10.0f);
    auto p = iconForTrack (track);
    g.setColour (Colours::white);
    g.fillPath (p, p.getTransformToScaleToFit (icon.reduced (icon.getWidth() * 0.24f), true));

    auto text = nameArea;
    g.setColour (Theme::text);
    g.setFont (Theme::font (15.0f, true));
    g.drawText (track[IDs::name].toString(), text.removeFromTop (20), Justification::centredLeft, true);
    g.setFont (Theme::font (12.0f));

    const bool failed = ctx.engine.getTrackLoadError (track[IDs::id]).isNotEmpty();
    g.setColour (failed ? Theme::record : Theme::textDim);
    g.drawText ((failed ? String ("(échec) "_u) : String()) + instrumentLabel (track),
                text.withHeight (16), Justification::centredLeft, true);

    // vu-mètre
    auto meter = getLocalBounds().removeFromBottom (5).reduced (iconArea.getRight() + 8, 1).toFloat();
    meter.setLeft ((float) nameArea.getX());
    g.setColour (Theme::grid);
    g.fillRoundedRectangle (meter, 1.5f);
    const float lvl = jlimit (0.0f, 1.0f, std::sqrt (level));
    g.setColour (level > 0.95f ? Theme::record : Theme::play);
    g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * lvl), 1.5f);

    g.setColour (Colours::black.withAlpha (0.5f));
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
}

void TrackHeader::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    iconArea = r.removeFromLeft (r.getHeight()).reduced (2);
    r.removeFromLeft (10);
    nameArea = r.withHeight (38);

    auto row = r.removeFromBottom (26);
    muteButton.setBounds (row.removeFromLeft (26));
    row.removeFromLeft (3);
    soloButton.setBounds (row.removeFromLeft (26));
    row.removeFromLeft (3);
    armButton.setBounds (row.removeFromLeft (26));
    row.removeFromLeft (3);
    if (monitorButton.isVisible())
    {
        monitorButton.setBounds (row.removeFromLeft (26));
        row.removeFromLeft (3);
    }
    volume.setBounds (row);
}

void TrackHeader::mouseDown (const MouseEvent& e)
{
    ctx.edit.selectTrack (track[IDs::id]);

    if (e.mods.isPopupMenu())
    {
        showMenu();
        return;
    }

    Platform::armLongPress (*this, e, [this] { showMenu(); });   // écrans tactiles : appui long = clic droit

    if (iconArea.contains (e.getPosition()) && ctx.showTrackInspector)
        ctx.showTrackInspector();
}

void TrackHeader::mouseDoubleClick (const MouseEvent& e)
{
    if (nameArea.contains (e.getPosition()))
        rename();
}

void TrackHeader::rename()
{
    auto* w = new AlertWindow ("Renommer la piste", {}, MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", track[IDs::name].toString());
    w->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
    w->addButton ("Annuler", 0, KeyPress (KeyPress::escapeKey));
    ValueTree t = track;
    auto* undo = &ctx.project.undo;
    w->enterModalState (true, ModalCallbackFunction::create ([w, t, undo] (int r) mutable
    {
        if (r == 1 && w->getTextEditorContents ("name").isNotEmpty())
        {
            undo->beginNewTransaction ("Renommer");
            t.setProperty (IDs::name, w->getTextEditorContents ("name"), undo);
        }
    }), true);
}

void TrackHeader::showMenu()
{
    PopupMenu m;
    m.addItem (1, "Renommer…"_u);
    m.addItem (2, "Dupliquer la piste");
    m.addItem (4, "Réglages de la piste…"_u);

    PopupMenu colours;
    const std::pair<const char*, uint32> palette[] = {
        { "Bleu", 0xff2f8fe8 }, { "Vert", 0xff4cc35a }, { "Jaune", 0xffe0b03a }, { "Orange", 0xffff9f0a },
        { "Rouge", 0xffff453a }, { "Violet", 0xffbf5af2 }, { "Turquoise", 0xff40c8e0 }, { "Gris", 0xff8e8e93 } };
    for (int i = 0; i < 8; ++i)
        colours.addColouredItem (100 + i, palette[i].first, Colour (palette[i].second));
    m.addSubMenu ("Couleur", colours);
    m.addSeparator();
    m.addItem (3, "Supprimer la piste");

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [this, palette] (int r)
    {
        auto& project = ctx.project;

        if (r == 1)
            rename();
        else if (r == 2)
        {
            project.undo.beginNewTransaction ("Dupliquer la piste");
            auto copy = track.createCopy();
            copy.setProperty (IDs::id, project.createNewId(), nullptr);
            copy.setProperty (IDs::name, track[IDs::name].toString() + " 2", nullptr);
            for (auto child : copy)
                if (child.hasType (IDs::REGION))
                    child.setProperty (IDs::id, project.createNewId(), nullptr);
            auto tracks = project.getTracks();
            tracks.addChild (copy, tracks.indexOf (track) + 1, &project.undo);
        }
        else if (r == 3)
        {
            project.undo.beginNewTransaction ("Supprimer la piste");
            project.deleteTrack (track);
        }
        else if (r == 4 && ctx.showTrackInspector)
            ctx.showTrackInspector();
        else if (r >= 100)
        {
            project.undo.beginNewTransaction ("Couleur");
            track.setProperty (IDs::colour, Colour (palette[r - 100].second).toString(), &project.undo);
        }
    });
}

//==============================================================================
// TimelineRuler

TimelineRuler::TimelineRuler (ArrangeView& o) : owner (o) {}

void TimelineRuler::paint (Graphics& g)
{
    auto& ctx = owner.ctx;
    g.fillAll (Theme::panel);

    const double ppb = ctx.edit.pixelsPerBeat;
    const double bpb = ctx.beatsPerBar();
    const double firstBeat = owner.xToBeat (0);
    const double lastBeat = owner.xToBeat ((float) getWidth());

    // étiquette toutes les N mesures selon le zoom
    int labelEvery = 1;
    while (labelEvery * bpb * ppb < 40)
        labelEvery *= 2;

    g.setFont (Theme::font (12.0f, true));

    for (auto bar = (int) std::floor (firstBeat / bpb); bar * bpb <= lastBeat; ++bar)
    {
        if (bar < 0) continue;
        const float x = owner.beatToX (bar * bpb);
        const bool labelled = bar % labelEvery == 0;
        g.setColour (labelled ? Theme::textDim : Theme::grid);
        g.fillRect (x, labelled ? getHeight() - 12.0f : getHeight() - 6.0f, 1.0f, labelled ? 12.0f : 6.0f);

        if (labelled)
        {
            g.setColour (Theme::text);
            g.drawText (String (bar + 1), (int) x + 4, getHeight() - 18, 40, 14, Justification::centredLeft);
        }

        if (ppb * bpb > 60)
            for (int b = 1; b < (int) bpb; ++b)
            {
                g.setColour (Theme::grid);
                g.fillRect (owner.beatToX (bar * bpb + b), getHeight() - 4.0f, 1.0f, 4.0f);
            }
    }

    // parties du morceau
    {
        auto& p = ctx.project;
        const int selected = SongSections::getSelectedIndex (p);
        g.setFont (Theme::font (11.0f, true));

        for (int i = 0; i < SongSections::getNumSections (p); ++i)
        {
            const float x1 = owner.beatToX (SongSections::getStartBeat (p, i));
            const float x2 = owner.beatToX (SongSections::getEndBeat (p, i));
            if (x2 < 0 || x1 > (float) getWidth())
                continue;

            auto band = Rectangle<float> (x1 + 1.0f, 2.0f, x2 - x1 - 2.0f, (float) sectionStripHeight - 3.0f);
            const auto colour = SongSections::sectionColour (i);
            g.setColour (colour.withAlpha (i == selected ? 0.75f : 0.32f));
            g.fillRoundedRectangle (band, 3.0f);

            g.setColour (i == selected ? Colours::black : Theme::text);
            auto label = band.reduced (5.0f, 0.0f);
            if (label.getX() < 4.0f)   // le nom reste visible quand la partie commence hors de l'écran
                label.setLeft (jmin (4.0f, label.getRight()));
            g.drawText (SongSections::getSection (p, i)[IDs::name].toString(), label, Justification::centredLeft, true);
        }

        // au-delà de la fin du morceau
        const float endX = owner.beatToX (SongSections::getSongEndBeat (p));
        if (endX < (float) getWidth())
        {
            g.setColour (Colours::black.withAlpha (0.25f));
            g.fillRect (jmax (0.0f, endX), 0.0f, (float) getWidth() - jmax (0.0f, endX), (float) getHeight() - 1.0f);
        }
    }

    // zone de cycle
    const bool cycleOn = ctx.project.state[IDs::cycleEnabled];
    const double cs = ctx.project.state[IDs::cycleStart];
    const double ce = ctx.project.state[IDs::cycleEnd];
    auto cycleRect = Rectangle<float> (owner.beatToX (cs), (float) cycleTop, (float) ((ce - cs) * ppb), (float) cycleHeight);
    g.setColour (cycleOn ? Theme::cycle : Theme::cycle.withAlpha (0.18f));
    g.fillRoundedRectangle (cycleRect, 3.0f);

    // tête de lecture
    const float px = owner.beatToX (ctx.engine.getPositionBeats());
    Path tri;
    tri.addTriangle (px - 6, (float) getHeight() - 12, px + 6, (float) getHeight() - 12, px, (float) getHeight());
    g.setColour (Colours::white);
    g.fillPath (tri);

    g.setColour (Colours::black);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TimelineRuler::mouseDown (const MouseEvent& e)
{
    auto& ctx = owner.ctx;
    const double beat = owner.xToBeat ((float) e.x);
    const double cs = ctx.project.state[IDs::cycleStart];
    const double ce = ctx.project.state[IDs::cycleEnd];
    const float xs = owner.beatToX (cs), xe = owner.beatToX (ce);

    dragStartBeat = beat;
    origCycleStart = cs;
    origCycleEnd = ce;

    // bande des parties : un clic choisit la partie, clic droit pour son menu
    if (e.y < sectionStripHeight)
    {
        mode = DragMode::none;
        const int index = beat < SongSections::getSongEndBeat (ctx.project) ? SongSections::indexAtBeat (ctx.project, beat) : -1;

        if (index >= 0)
            Platform::armLongPress (*this, e, [this, index] { showSectionMenu (index); });

        if (e.mods.isPopupMenu())
        {
            if (index >= 0)
                showSectionMenu (index);
            return;
        }

        ctx.project.undo.beginNewTransaction ("Choisir la partie");
        const bool alreadySelected = index >= 0 && SongSections::getSelectedIndex (ctx.project) == index;
        SongSections::select (ctx.project, alreadySelected ? -1 : index);

        if (index >= 0 && ! alreadySelected)
        {
            const double start = SongSections::getStartBeat (ctx.project, index);
            const double pos = ctx.engine.getPositionBeats();
            if (pos < start || pos >= SongSections::getEndBeat (ctx.project, index))
                ctx.engine.setPositionBeats (start);
        }

        owner.repaintLanes();
        return;
    }

    if (e.y < cycleTop + cycleHeight + 2)
    {
        ctx.project.undo.beginNewTransaction ("Cycle");
        if (std::abs (e.x - xs) < 6)        mode = DragMode::cycleStart;
        else if (std::abs (e.x - xe) < 6)   mode = DragMode::cycleEnd;
        else if (e.x > xs && e.x < xe)      mode = DragMode::cycleMove;
        else                                mode = DragMode::cycleNew;

        ctx.project.state.setProperty (IDs::cycleEnabled, true, &ctx.project.undo);
        return;
    }

    mode = DragMode::seek;
    ctx.engine.setPositionBeats (jmax (0.0, ctx.snapBeat (beat, owner.gridSize())));
    owner.repaintLanes();
}

void TimelineRuler::mouseDrag (const MouseEvent& e)
{
    auto& ctx = owner.ctx;
    const double beat = jmax (0.0, owner.xToBeat ((float) e.x));
    const double bar = ctx.beatsPerBar();
    auto& st = ctx.project.state;
    auto* um = &ctx.project.undo;

    auto snapBar = [&] (double b) { return jmax (0.0, std::round (b / bar) * bar); };

    switch (mode)
    {
        case DragMode::none:
            return;
        case DragMode::seek:
            ctx.engine.setPositionBeats (ctx.snapBeat (beat, owner.gridSize()));
            break;
        case DragMode::cycleStart:
            st.setProperty (IDs::cycleStart, jmin (snapBar (beat), origCycleEnd - bar), um);
            break;
        case DragMode::cycleEnd:
            st.setProperty (IDs::cycleEnd, jmax (snapBar (beat), origCycleStart + bar), um);
            break;
        case DragMode::cycleMove:
        {
            const double delta = snapBar (beat - dragStartBeat + origCycleStart) - origCycleStart;
            st.setProperty (IDs::cycleStart, origCycleStart + delta, um);
            st.setProperty (IDs::cycleEnd, origCycleEnd + delta, um);
            break;
        }
        case DragMode::cycleNew:
        {
            const double a = std::floor (jmin (beat, dragStartBeat) / bar) * bar;
            const double b = std::ceil (jmax (beat, dragStartBeat) / bar) * bar;
            st.setProperty (IDs::cycleStart, a, um);
            st.setProperty (IDs::cycleEnd, jmax (b, a + bar), um);
            break;
        }
    }

    owner.repaintLanes();
}

void TimelineRuler::mouseDoubleClick (const MouseEvent& e)
{
    if (e.y < sectionStripHeight)
        SectionsPanel::showFor (owner.ctx, owner.sectionsButton);
}

void TimelineRuler::showSectionMenu (int index)
{
    auto& p = owner.ctx.project;
    PopupMenu m;
    m.addSectionHeader (SongSections::getSection (p, index)[IDs::name].toString());
    m.addItem (1, "Renommer…"_u);
    m.addItem (2, "Dupliquer");
    m.addItem (3, "Supprimer", SongSections::getNumSections (p) > 1);
    m.addSeparator();
    m.addItem (4, "Parties du morceau…"_u);

    m.showMenuAsync (PopupMenu::Options(), [this, index] (int r)
    {
        auto& proj = owner.ctx.project;

        if (r == 1)
        {
            auto* w = new AlertWindow ("Renommer la partie", {}, MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", SongSections::getSection (proj, index)[IDs::name].toString());
            w->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
            w->addButton ("Annuler", 0, KeyPress (KeyPress::escapeKey));
            w->enterModalState (true, ModalCallbackFunction::create ([w, &proj, index] (int result)
            {
                if (result == 1)
                    SongSections::renameSection (proj, index, w->getTextEditorContents ("name"));
            }), true);
        }
        else if (r == 2) SongSections::duplicateSection (proj, index);
        else if (r == 3) SongSections::deleteSection (proj, index);
        else if (r == 4) SectionsPanel::showFor (owner.ctx, owner.sectionsButton);
    });
}

//==============================================================================
// TrackLanes

TrackLanes::TrackLanes (ArrangeView& o) : owner (o)
{
    setWantsKeyboardFocus (false);
}

double TrackLanes::maxAudioLength (const ValueTree& region) const
{
    if (! region.hasProperty (IDs::file) || (bool) region[IDs::looped])
        return 1.0e9;

    auto clip = owner.ctx.engine.clipCache.getClip (File (region[IDs::file].toString()));
    if (clip == nullptr)
        return 1.0e9;

    const double bpm = (double) region[IDs::sourceBpm] > 0 ? (double) region[IDs::sourceBpm] : owner.ctx.project.getTempo();
    return clip->getLengthSeconds() * bpm / 60.0 - (double) region[IDs::offset];
}

ValueTree TrackLanes::regionAt (Point<int> p, DragMode& mode) const
{
    const int index = owner.trackIndexAtY (p.y);
    auto track = owner.ctx.project.getTracks().getChild (index);

    if (! track.isValid())
        return {};

    for (int i = track.getNumChildren(); --i >= 0;)
    {
        auto r = track.getChild (i);
        if (! r.hasType (IDs::REGION))
            continue;

        const float x1 = owner.beatToX (r[IDs::start]);
        const float x2 = owner.beatToX ((double) r[IDs::start] + (double) r[IDs::length]);

        if (p.x >= x1 && p.x <= x2)
        {
            const float edge = jmin (10.0f, (x2 - x1) / 4.0f);
            if (p.x >= x2 - edge)        mode = DragMode::resizeEnd;
            else if (p.x <= x1 + edge)   mode = DragMode::trimStart;
            else                         mode = DragMode::move;
            return r;
        }
    }

    return {};
}

void TrackLanes::paint (Graphics& g)
{
    auto& ctx = owner.ctx;
    auto tracks = ctx.project.getTracks();
    const int n = tracks.getNumChildren();

    g.fillAll (Theme::background);

    // couloirs
    for (int i = 0; i < n; ++i)
    {
        auto t = tracks.getChild (i);
        const int y = owner.trackTopY (i);
        if (y > getHeight() || y + ArrangeView::trackHeight < 0)
            continue;

        const bool sel = (int) t[IDs::id] == ctx.edit.selectedTrackId;
        g.setColour (sel ? Theme::laneAlt.brighter (0.06f) : (i % 2 ? Theme::laneAlt : Theme::lane));
        g.fillRect (0, y, getWidth(), ArrangeView::trackHeight);
        g.setColour (Colours::black.withAlpha (0.45f));
        g.fillRect (0, y + ArrangeView::trackHeight - 1, getWidth(), 1);
    }

    // grille
    const double ppb = ctx.edit.pixelsPerBeat;
    const double bpb = ctx.beatsPerBar();
    const double first = std::floor (owner.xToBeat (0));
    const double last = owner.xToBeat ((float) getWidth());
    const int gridBottom = jmin (getHeight(), owner.trackTopY (n));

    for (double b = jmax (0.0, first); b <= last; b += 1.0)
    {
        const bool isBar = std::fmod (b, bpb) < 0.001;
        if (! isBar && ppb < 14)
            continue;
        g.setColour (isBar ? Theme::gridBar.withAlpha (0.55f) : Theme::grid.withAlpha (0.45f));
        g.fillRect (owner.beatToX (b), 0.0f, 1.0f, (float) gridBottom);
    }

    // zone de cycle
    if ((bool) ctx.project.state[IDs::cycleEnabled])
    {
        const float x1 = owner.beatToX (ctx.project.state[IDs::cycleStart]);
        const float x2 = owner.beatToX (ctx.project.state[IDs::cycleEnd]);
        g.setColour (Theme::cycle.withAlpha (0.05f));
        g.fillRect (x1, 0.0f, x2 - x1, (float) getHeight());
    }

    // limites des parties, et au-delà de la fin du morceau
    {
        auto& p = ctx.project;
        g.setColour (Theme::text.withAlpha (0.16f));
        for (int i = 1; i < SongSections::getNumSections (p); ++i)
            g.fillRect (owner.beatToX (SongSections::getStartBeat (p, i)) - 0.5f, 0.0f, 2.0f, (float) gridBottom);

        const float endX = owner.beatToX (SongSections::getSongEndBeat (p));
        if (endX < (float) getWidth())
        {
            g.setColour (Colours::black.withAlpha (0.28f));
            g.fillRect (jmax (0.0f, endX), 0.0f, (float) getWidth() - jmax (0.0f, endX), (float) getHeight());
            g.setColour (Theme::text.withAlpha (0.3f));
            g.fillRect (endX - 0.5f, 0.0f, 2.0f, (float) gridBottom);
        }
    }

    // régions
    for (int i = 0; i < n; ++i)
    {
        auto t = tracks.getChild (i);
        const int y = owner.trackTopY (i);
        if (y > getHeight() || y + ArrangeView::trackHeight < 0)
            continue;

        const auto colour = Project::getTrackColour (t);

        for (auto r : t)
        {
            if (! r.hasType (IDs::REGION))
                continue;

            const float x1 = owner.beatToX (r[IDs::start]);
            const float x2 = owner.beatToX ((double) r[IDs::start] + (double) r[IDs::length]);
            if (x2 < 0 || x1 > getWidth())
                continue;

            paintRegion (g, r, Rectangle<float> (x1, (float) y + 3, x2 - x1, ArrangeView::trackHeight - 7.0f), colour);
        }
    }

    // zone vide : invite
    if (n == 0)
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (16.0f));
        g.drawFittedText ("Touchez + pour ajouter une piste,\nou glissez une boucle ou un fichier audio/MIDI ici.",
                          getLocalBounds().reduced (40), Justification::centred, 3);
    }

    // indicateur de dépôt
    if (dropIndicatorX >= 0)
    {
        g.setColour (Theme::accent);
        const int y = dropIndicatorTrack >= 0 ? owner.trackTopY (dropIndicatorTrack) : owner.trackTopY (n);
        g.drawRect (dropIndicatorX, y + 2, 80, ArrangeView::trackHeight - 4, 2);
    }

    // tête de lecture
    const float px = owner.beatToX (ctx.engine.getPositionBeats());
    g.setColour (Colours::white);
    g.fillRect (px - 0.5f, 0.0f, 1.5f, (float) getHeight());
}

void TrackLanes::paintRegion (Graphics& g, const ValueTree& r, Rectangle<float> b, Colour colour)
{
    const bool selected = owner.ctx.edit.selectedRegion == r;
    const bool muted = (bool) r.getParent()[IDs::mute];
    if (muted)
        colour = colour.withSaturation (0.15f);

    g.setColour (colour.withAlpha (0.38f));
    g.fillRoundedRectangle (b, 5.0f);

    auto header = b.withHeight (16.0f);
    g.setColour (colour.withAlpha (0.92f));
    g.fillRoundedRectangle (header, 5.0f);
    g.fillRect (header.withTrimmedTop (8.0f));

    g.setColour (Colours::white);
    g.setFont (Theme::font (11.5f, true));
    g.drawText (r[IDs::name].toString(), header.reduced (5, 0).toNearestInt(), Justification::centredLeft, true);

    auto body = b.withTrimmedTop (17.0f).reduced (1.0f, 2.0f);

    if (r.hasProperty (IDs::file))
        paintWaveform (g, r, body, colour.brighter (0.6f));
    else
        paintMidiNotes (g, r, body, colour.brighter (0.6f));

    // repères de bouclage
    if ((bool) r[IDs::looped])
    {
        const double content = jmax (0.25, (double) r.getProperty (IDs::contentLength, r[IDs::length]));
        const double len = r[IDs::length];
        double phase = std::fmod ((double) r[IDs::offset] - (double) r[IDs::loopStart], content);
        if (phase < 0.0) phase += content;
        g.setColour (Colours::black.withAlpha (0.45f));
        for (double k = content - phase; k < len - 0.01; k += content)
        {
            const float x = b.getX() + (float) (k * owner.ctx.edit.pixelsPerBeat);
            Path notch;
            notch.addTriangle (x - 4, b.getY() + 16, x + 4, b.getY() + 16, x, b.getY() + 21);
            g.fillPath (notch);
            g.fillRect (x - 0.5f, b.getY() + 16, 1.0f, b.getHeight() - 16);
        }
    }

    g.setColour (selected ? Colours::white : colour.brighter (0.2f));
    g.drawRoundedRectangle (b.reduced (0.5f), 5.0f, selected ? 2.0f : 1.0f);
}

void TrackLanes::paintWaveform (Graphics& g, const ValueTree& r, Rectangle<float> area, Colour c)
{
    auto& ctx = owner.ctx;
    auto peaks = ctx.engine.clipCache.getPeaks (File (r[IDs::file].toString()));

    if (peaks == nullptr || peaks->mins.empty())
    {
        g.setColour (Theme::record);
        g.setFont (Theme::font (11.0f));
        g.drawText ("Fichier introuvable", area.toNearestInt(), Justification::centred);
        return;
    }

    const double ppb = ctx.edit.pixelsPerBeat;
    const double srcBpm = (double) r[IDs::sourceBpm] > 0 ? (double) r[IDs::sourceBpm] : ctx.project.getTempo();
    const double samplesPerBeat = peaks->sampleRate * 60.0 / srcBpm;
    const double contentBeats = (double) peaks->numSamples / samplesPerBeat;
    const bool looped = r[IDs::looped];
    const double offset = r[IDs::offset];
    const double loopStart = jlimit (0.0, contentBeats, (double) r[IDs::loopStart]);
    double loopLength = r.getProperty (IDs::contentLength, contentBeats);
    if (loopLength <= 0.0 || loopStart + loopLength > contentBeats)
        loopLength = contentBeats - loopStart;
    const float gain = (float) (double) r.getProperty (IDs::gain, 1.0);

    const float midY = area.getCentreY();
    const float halfH = area.getHeight() / 2.0f;
    const int x0 = jmax (0, (int) area.getX());
    const int x1 = jmin (getWidth(), (int) area.getRight());

    g.setColour (c.withAlpha (0.9f));

    for (int x = x0; x < x1; ++x)
    {
        double beat = (x - area.getX()) / ppb + offset;
        if (looped)
        {
            beat = std::fmod (beat - loopStart, loopLength);
            beat = loopStart + (beat < 0.0 ? beat + loopLength : beat);
        }
        else if (beat >= contentBeats) break;

        const auto s0 = (int64) (beat * samplesPerBeat);
        const auto s1 = (int64) ((beat + 1.0 / ppb) * samplesPerBeat);
        auto b0 = (size_t) jlimit<int64> (0, (int64) peaks->mins.size() - 1, s0 / peaks->samplesPerPeak);
        auto b1 = (size_t) jlimit<int64> ((int64) b0, (int64) peaks->mins.size() - 1, s1 / peaks->samplesPerPeak);

        float lo = 0, hi = 0;
        for (auto i = b0; i <= b1; ++i)
        {
            lo = jmin (lo, peaks->mins[i]);
            hi = jmax (hi, peaks->maxs[i]);
        }

        lo = jmax (-1.0f, lo * gain);
        hi = jmin (1.0f, hi * gain);
        g.fillRect ((float) x, midY - hi * halfH, 1.0f, jmax (1.0f, (hi - lo) * halfH));
    }
}

void TrackLanes::paintMidiNotes (Graphics& g, const ValueTree& r, Rectangle<float> area, Colour c)
{
    if (r.getNumChildren() == 0)
        return;

    if (DrummerManager::isDrummerRegion (r))
    {
        // vue « batteur » : cymbales en haut, caisse claire et toms au milieu, grosse caisse en bas
        const float laneH = area.getHeight() / 3.0f;
        const double ppb = owner.ctx.edit.pixelsPerBeat;

        for (auto n : r)
        {
            const int pitch = n[IDs::pitch];
            const int lane = (pitch == 35 || pitch == 36) ? 2
                           : (pitch == 37 || pitch == 38 || pitch == 39 || pitch == 40 || pitch == 41 || pitch == 43
                              || pitch == 45 || pitch == 47 || pitch == 48 || pitch == 50) ? 1 : 0;
            const float vel = (float) (int) n[IDs::velocity] / 127.0f;
            const float x = area.getX() + (float) ((double) n[IDs::start] * ppb);
            const float h = jmax (2.0f, laneH * (0.25f + 0.7f * vel));
            const float y = area.getY() + laneH * (float) lane + (laneH - h) * 0.5f;
            g.setColour (c.withAlpha (0.35f + 0.65f * vel));
            g.fillRect (x, y, jmax (1.5f, (float) ppb * 0.06f), h);
        }
        return;
    }

    int lo = 127, hi = 0;
    for (auto n : r)
    {
        lo = jmin (lo, (int) n[IDs::pitch]);
        hi = jmax (hi, (int) n[IDs::pitch]);
    }

    lo -= 2; hi += 2;
    const float noteH = jlimit (1.5f, 5.0f, area.getHeight() / (float) (hi - lo + 1));
    const double ppb = owner.ctx.edit.pixelsPerBeat;
    const double length = r[IDs::length];
    const double offset = r[IDs::offset];
    const bool looped = r[IDs::looped];
    const double content = jmax (0.25, (double) r.getProperty (IDs::contentLength, length));

    g.setColour (c);

    auto drawNote = [&] (double rel, double len, int pitch)
    {
        if (rel < 0 || rel >= length) return;
        len = jmin (len, length - rel);
        const float x = area.getX() + (float) (rel * ppb);
        const float y = area.getBottom() - (float) (pitch - lo + 1) / (float) (hi - lo + 1) * area.getHeight();
        g.fillRect (x, y, jmax (1.5f, (float) (len * ppb) - 1.0f), noteH);
    };

    for (auto n : r)
    {
        const double ns = n[IDs::start], nl = n[IDs::length];
        const int pitch = n[IDs::pitch];

        if (! looped)
            drawNote (ns - offset, nl, pitch);
        else
            for (auto rep = (int64) std::ceil ((offset - ns - nl) / content);; ++rep)
            {
                const double rel = ns + (double) rep * content - offset;
                if (rel >= length) break;
                drawNote (rel, jmin (nl, content), pitch);
            }
    }
}

void TrackLanes::mouseMove (const MouseEvent& e)
{
    DragMode m = DragMode::none;
    auto r = regionAt (e.getPosition(), m);

    if (r.isValid() && (m == DragMode::resizeEnd || m == DragMode::trimStart))
        setMouseCursor (MouseCursor::LeftRightResizeCursor);
    else
        setMouseCursor (MouseCursor::NormalCursor);
}

void TrackLanes::mouseDown (const MouseEvent& e)
{
    auto& ctx = owner.ctx;
    DragMode m = DragMode::none;
    auto region = regionAt (e.getPosition(), m);

    if (! region.isValid())
    {
        dragMode = DragMode::none;
        auto track = ctx.project.getTracks().getChild (owner.trackIndexAtY (e.y));
        if (track.isValid())
            ctx.edit.selectTrack (track[IDs::id]);
        ctx.edit.selectRegion ({});
        if (track.isValid())
            ctx.edit.selectTrack (track[IDs::id]);
        repaint();
        return;
    }

    ctx.edit.selectRegion (region);

    if (e.mods.isPopupMenu())
    {
        showRegionMenu (region);
        dragMode = DragMode::none;
        return;
    }

    // écrans tactiles : appui long = clic droit (le doigt n'a pas bougé, rien n'a été déplacé)
    Platform::armLongPress (*this, e, [this, region]
    {
        dragMode = DragMode::none;
        showRegionMenu (region);
    });

    dragMode = m;
    dragRegion = region;
    origStart = region[IDs::start];
    origLength = region[IDs::length];
    origOffset = region[IDs::offset];
    ctx.project.undo.beginNewTransaction ("Modifier la région"_u);
    repaint();
}

void TrackLanes::mouseDrag (const MouseEvent& e)
{
    if (dragMode == DragMode::none || ! dragRegion.isValid())
        return;

    auto& ctx = owner.ctx;
    auto* um = &ctx.project.undo;
    const double grid = owner.gridSize();
    const double delta = e.getDistanceFromDragStartX() / ctx.edit.pixelsPerBeat;

    switch (dragMode)
    {
        case DragMode::move:
        {
            const double newStart = jmax (0.0, ctx.snapBeat (origStart + delta, grid));
            dragRegion.setProperty (IDs::start, newStart, um);

            // changement de piste (même type uniquement)
            auto tracks = ctx.project.getTracks();
            auto target = tracks.getChild (owner.trackIndexAtY (e.y));
            auto current = dragRegion.getParent();

            if (target.isValid() && target != current && Project::isMidiTrack (target) == Project::isMidiTrack (current))
            {
                auto r = dragRegion;
                current.removeChild (r, um);
                target.appendChild (r, um);
                ctx.edit.selectRegion (r);
            }
            break;
        }

        case DragMode::resizeEnd:
        {
            double newLen = ctx.snapBeat (origStart + origLength + delta, grid) - origStart;
            newLen = jlimit (grid, maxAudioLength (dragRegion) + 0.0001, newLen);
            dragRegion.setProperty (IDs::length, newLen, um);
            break;
        }

        case DragMode::trimStart:
        {
            const bool looped = dragRegion[IDs::looped];
            double newStart = ctx.snapBeat (origStart + delta, grid);
            newStart = jmin (newStart, origStart + origLength - grid);
            if (! looped)
                newStart = jmax (newStart, origStart - origOffset);
            newStart = jmax (0.0, newStart);
            const double d = newStart - origStart;
            dragRegion.setProperty (IDs::start, newStart, um);
            dragRegion.setProperty (IDs::length, origLength - d, um);
            double off = origOffset + d;
            if (looped)
            {
                const double content = jmax (0.25, (double) dragRegion.getProperty (IDs::contentLength, origLength));
                const double loopStart = dragRegion[IDs::loopStart];
                off = loopStart + std::fmod (std::fmod (off - loopStart, content) + content, content);
            }
            dragRegion.setProperty (IDs::offset, off, um);
            break;
        }

        default:
            break;
    }
}

void TrackLanes::mouseUp (const MouseEvent&)
{
    dragMode = DragMode::none;
}

void TrackLanes::mouseDoubleClick (const MouseEvent& e)
{
    auto& ctx = owner.ctx;
    DragMode m;
    auto region = regionAt (e.getPosition(), m);

    if (region.isValid())
    {
        if (ctx.openEditor)
            ctx.openEditor (region);
        return;
    }

    // double-clic sur une piste de batteur vide : nouvelle région de batteur de 4 mesures
    auto track = ctx.project.getTracks().getChild (owner.trackIndexAtY (e.y));
    if (track.isValid() && DrummerManager::isDrummerTrack (track))
    {
        const double bar = ctx.beatsPerBar();
        const double start = jmax (0.0, std::floor (owner.xToBeat ((float) e.x) / bar) * bar);
        ctx.project.undo.beginNewTransaction ("Nouvelle région de batteur"_u);
        auto r = DrummerManager::createDrummerRegion (ctx.project, track, start, bar * 4);
        ctx.edit.selectRegion (r);
        if (ctx.openEditor)
            ctx.openEditor (r);
        return;
    }

    // double-clic sur une piste d'instrument vide : nouvelle région d'une mesure
    if (track.isValid() && Project::isMidiTrack (track))
    {
        const double bar = ctx.beatsPerBar();
        const double start = std::floor (owner.xToBeat ((float) e.x) / bar) * bar;
        ctx.project.undo.beginNewTransaction ("Nouvelle région"_u);
        auto r = ctx.project.addMidiRegion (track, jmax (0.0, start), bar, track[IDs::name].toString());
        ctx.edit.selectRegion (r);
        if (ctx.openEditor)
            ctx.openEditor (r);
    }
}

void TrackLanes::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        owner.setZoom (owner.ctx.edit.pixelsPerBeat * (1.0 + w.deltaY * 0.8), (float) e.x);
        return;
    }

    const float dx = e.mods.isShiftDown() ? w.deltaY : w.deltaX;
    const float dy = e.mods.isShiftDown() ? 0.0f : w.deltaY;
    owner.scrollBy (-dx * 400.0, -dy * 300.0);
}

void TrackLanes::mouseMagnify (const MouseEvent& e, float scale)
{
    owner.setZoom (owner.ctx.edit.pixelsPerBeat * scale, (float) e.x);
}

void TrackLanes::showRegionMenu (ValueTree region)
{
    auto& ctx = owner.ctx;
    const bool isMidi = ! region.hasProperty (IDs::file);
    const double playhead = ctx.engine.getPositionBeats();
    const double start = region[IDs::start];
    const bool canSplit = playhead > start && playhead < start + (double) region[IDs::length];

    const bool isDrummer = DrummerManager::isDrummerRegion (region);
    PopupMenu m;
    if (isMidi)
        m.addItem (1, isDrummer ? "Réglages du batteur"_u : "Modifier dans l'éditeur"_u);
    m.addItem (2, "Couper à la tête de lecture"_u, canSplit);
    m.addItem (3, "Dupliquer");
    if (! isDrummer)
        m.addItem (4, "Boucler la région"_u, true, (bool) region[IDs::looped]);
    else
        m.addItem (7, "Convertir en région MIDI"_u);
    m.addItem (5, "Renommer…"_u);
    m.addSeparator();
    m.addItem (6, "Supprimer");

    m.showMenuAsync (PopupMenu::Options(), [this, region, playhead] (int r) mutable
    {
        auto& c = owner.ctx;
        auto* um = &c.project.undo;

        switch (r)
        {
            case 1: if (c.openEditor) c.openEditor (region); break;
            case 2: um->beginNewTransaction ("Couper"); c.project.splitRegion (region, playhead); break;
            case 3: um->beginNewTransaction ("Dupliquer"); c.edit.selectRegion (c.project.duplicateRegion (region)); break;
            case 4:
                um->beginNewTransaction ("Boucler");
                c.project.setRegionLooped (region, ! (bool) region[IDs::looped]);
                break;
            case 5:
            {
                auto* w = new AlertWindow ("Renommer la région"_u, {}, MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", region[IDs::name].toString());
                w->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
                w->addButton ("Annuler", 0, KeyPress (KeyPress::escapeKey));
                w->enterModalState (true, ModalCallbackFunction::create ([w, region, um] (int res) mutable
                {
                    if (res == 1)
                    {
                        um->beginNewTransaction ("Renommer");
                        region.setProperty (IDs::name, w->getTextEditorContents ("name"), um);
                    }
                }), true);
                break;
            }
            case 7:
                um->beginNewTransaction ("Convertir en région MIDI"_u);
                DrummerManager::convertToMidi (c.project, region);
                break;
            case 6:
                um->beginNewTransaction ("Supprimer la région"_u);
                region.getParent().removeChild (region, um);
                c.edit.selectRegion ({});
                break;
            default: break;
        }
    });
}

//==============================================================================
// Glisser-déposer

bool TrackLanes::isInterestedInDragSource (const SourceDetails& d)
{
    LoopDrag ld;
    return LoopDrag::parse (d.description, ld);
}

void TrackLanes::itemDragMove (const SourceDetails& d)
{
    dropIndicatorX = (int) owner.beatToX (std::floor (owner.xToBeat ((float) d.localPosition.x) / owner.ctx.beatsPerBar())
                                          * owner.ctx.beatsPerBar());
    dropIndicatorX = jmax (0, dropIndicatorX);
    const int idx = owner.trackIndexAtY (d.localPosition.y);
    dropIndicatorTrack = idx < owner.numTracks() ? idx : -1;
    repaint();
}

void TrackLanes::itemDragExit (const SourceDetails&)
{
    dropIndicatorX = -1;
    repaint();
}

void TrackLanes::itemDropped (const SourceDetails& d)
{
    dropIndicatorX = -1;
    LoopDrag ld;

    if (LoopDrag::parse (d.description, ld))
    {
        const double bar = owner.ctx.beatsPerBar();
        const double beat = jmax (0.0, std::floor (owner.xToBeat ((float) d.localPosition.x) / bar) * bar);
        owner.dropLoop (ld.file, ld.bpm, ld.category, ld.isMidi, owner.trackIndexAtY (d.localPosition.y), beat);
    }

    repaint();
}

bool TrackLanes::isInterestedInFileDrag (const StringArray& files)
{
    for (auto& f : files)
        if (isSupportedFile (f))
            return true;
    return false;
}

void TrackLanes::fileDragMove (const StringArray&, int x, int y)
{
    SourceDetails d (var(), nullptr, { x, y });
    itemDragMove (d);
}

void TrackLanes::fileDragExit (const StringArray&)
{
    dropIndicatorX = -1;
    repaint();
}

void TrackLanes::filesDropped (const StringArray& files, int x, int y)
{
    dropIndicatorX = -1;
    const double bar = owner.ctx.beatsPerBar();
    double beat = jmax (0.0, std::floor (owner.xToBeat ((float) x) / bar) * bar);
    int trackIndex = owner.trackIndexAtY (y);

    for (auto& path : files)
    {
        if (! isSupportedFile (path))
            continue;

        File f (path);
        const auto ext = f.getFileExtension().toLowerCase();
        const bool isMidi = ext == ".mid" || ext == ".midi";
        owner.dropLoop (f, LoopLibrary::bpmFromName (f.getFileNameWithoutExtension()),
                        f.getParentDirectory().getFileName(), isMidi, trackIndex, beat);
        trackIndex = owner.numTracks();  // les fichiers suivants vont sur de nouvelles pistes
    }

    repaint();
}

//==============================================================================
// ArrangeView

ArrangeView::ArrangeView (AppContext& c) : ctx (c), ruler (*this), lanes (*this)
{
    addAndMakeVisible (ruler);
    addAndMakeVisible (lanes);
    addAndMakeVisible (headerHolder);
    addAndMakeVisible (addTrackButton);
    addAndMakeVisible (sectionsButton);
    addAndMakeVisible (hScroll);
    addAndMakeVisible (vScroll);

    hScroll.addListener (this);
    vScroll.addListener (this);
    hScroll.setAutoHide (false);
    vScroll.setAutoHide (true);

    addTrackButton.onClick = [this] { addTrackFromMenu(); };
    sectionsButton.onClick = [this] { SectionsPanel::showFor (ctx, sectionsButton); };

    ctx.project.state.addListener (this);
    ctx.edit.addChangeListener (this);

    rebuildHeaders();
    startTimerHz (30);
}

ArrangeView::~ArrangeView()
{
    ctx.project.state.removeListener (this);
    ctx.edit.removeChangeListener (this);
}

double ArrangeView::gridSize() const
{
    const double ppb = ctx.edit.pixelsPerBeat;
    if (ppb < 12) return ctx.beatsPerBar();
    if (ppb < 48) return 1.0;
    if (ppb < 120) return 0.5;
    return 0.25;
}

void ArrangeView::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    // coin supérieur gauche (au-dessus des en-têtes)
    g.setColour (Theme::panel);
    g.fillRect (0, 0, headerWidth, rulerHeight);
    g.setColour (Colours::black);
    g.fillRect (0, rulerHeight - 1, headerWidth, 1);
    g.fillRect (headerWidth - 1, 0, 1, getHeight());
}

void ArrangeView::resized()
{
    auto r = getLocalBounds();
    auto left = r.removeFromLeft (headerWidth);
    left.removeFromTop (rulerHeight);
    addTrackButton.setBounds (left.removeFromBottom (44).withSizeKeepingCentre (40, 40));
    headerHolder.setBounds (left);

    vScroll.setBounds (r.removeFromRight (10).withTrimmedTop (rulerHeight));
    auto rulerRow = r.removeFromTop (rulerHeight);
    sectionsButton.setBounds (rulerRow.removeFromRight (36).withSizeKeepingCentre (30, 30));
    ruler.setBounds (rulerRow);
    hScroll.setBounds (r.removeFromBottom (10));
    lanes.setBounds (r);

    layoutHeaders();
    updateScrollBars();
}

void ArrangeView::rebuildHeaders()
{
    headers.clear();

    for (auto t : ctx.project.getTracks())
    {
        auto* h = headers.add (new TrackHeader (ctx, t));
        headerHolder.addAndMakeVisible (h);
    }

    layoutHeaders();
    updateScrollBars();
}

void ArrangeView::layoutHeaders()
{
    for (int i = 0; i < headers.size(); ++i)
        headers[i]->setBounds (0, trackTopY (i), headerHolder.getWidth(), trackHeight);
}

void ArrangeView::updateScrollBars()
{
    const double endBeat = jmax (ctx.project.getSongEndBeat() + ctx.beatsPerBar() * 16, ctx.beatsPerBar() * 64);
    const double totalW = endBeat * ctx.edit.pixelsPerBeat;
    hScroll.setRangeLimits (0.0, jmax (totalW, (double) lanes.getWidth()));
    hScroll.setCurrentRange (scrollX, lanes.getWidth(), dontSendNotification);

    const int totalH = numTracks() * trackHeight + trackHeight;
    vScroll.setRangeLimits (0.0, jmax (totalH, lanes.getHeight()));
    vScroll.setCurrentRange (scrollY, lanes.getHeight(), dontSendNotification);
}

void ArrangeView::scrollBarMoved (ScrollBar* bar, double start)
{
    if (bar == &hScroll) scrollX = start;
    else                 scrollY = (int) start;

    layoutHeaders();
    repaintLanes();
}

void ArrangeView::scrollBy (double dx, double dy)
{
    scrollX = jmax (0.0, scrollX + dx);
    const int maxY = jmax (0, numTracks() * trackHeight + trackHeight - lanes.getHeight());
    scrollY = jlimit (0, maxY, scrollY + (int) dy);
    updateScrollBars();
    layoutHeaders();
    repaintLanes();
}

void ArrangeView::setZoom (double ppb, float anchorX)
{
    const double beatAtAnchor = xToBeat (anchorX);
    ctx.edit.pixelsPerBeat = jlimit (4.0, 400.0, ppb);
    scrollX = jmax (0.0, beatAtAnchor * ctx.edit.pixelsPerBeat - anchorX);
    updateScrollBars();
    repaintLanes();
}

void ArrangeView::timerCallback()
{
    for (auto* h : headers)
        h->updateLevel();

    const float px = beatToX (ctx.engine.getPositionBeats());

    if (ctx.engine.isPlaying() && (px > lanes.getWidth() * 0.92f || px < 0))
    {
        scrollX = jmax (0.0, scrollX + px - lanes.getWidth() * 0.1f);
        updateScrollBars();
        repaintLanes();
    }
    else if (px != lastPlayheadX)
    {
        lanes.repaint ((int) lastPlayheadX - 2, 0, 5, lanes.getHeight());
        lanes.repaint ((int) px - 2, 0, 5, lanes.getHeight());
        ruler.repaint ((int) lastPlayheadX - 8, 0, 17, rulerHeight);
        ruler.repaint ((int) px - 8, 0, 17, rulerHeight);
    }

    lastPlayheadX = px;
}

void ArrangeView::changeListenerCallback (ChangeBroadcaster*)
{
    for (auto* h : headers)
        h->repaint();
    lanes.repaint();
}

void ArrangeView::valueTreePropertyChanged (ValueTree& t, const Identifier& p)
{
    if (p == IDs::state)
        return;
    if (t.hasType (IDs::INSTRUMENT))
        for (auto* h : headers)
            h->repaint();
    repaintLanes();
}

void ArrangeView::valueTreeChildAdded (ValueTree& parent, ValueTree&)
{
    if (parent.hasType (IDs::TRACKS) || parent.hasType (IDs::PROJECT))
        rebuildHeaders();
    repaintLanes();
    updateScrollBars();
}

void ArrangeView::valueTreeChildRemoved (ValueTree& parent, ValueTree& child, int)
{
    if (parent.hasType (IDs::TRACKS) || parent.hasType (IDs::PROJECT))
        rebuildHeaders();

    if (child == ctx.edit.selectedRegion || child.isAChildOf (ctx.edit.selectedRegion))
        ctx.edit.selectRegion ({});

    repaintLanes();
    updateScrollBars();
}

void ArrangeView::valueTreeChildOrderChanged (ValueTree& parent, int, int)
{
    if (parent.hasType (IDs::TRACKS))
        rebuildHeaders();
    repaintLanes();
}

//==============================================================================
void ArrangeView::addTrackFromMenu()
{
    PopupMenu m;
    PopupMenu builtin;
    const auto presets = BuiltinInstrument::getPresetNames();
    for (int i = 0; i < presets.size(); ++i)
        builtin.addItem (100 + i, presets[i]);

    m.addSectionHeader ("Nouvelle piste");
    m.addItem (4, "Batteur virtuel");
    m.addSubMenu ("Instrument intégré"_u, builtin);

    auto instruments = ctx.plugins.getInstruments();
    PopupMenu pluginMenu;
    PluginHost::addPluginsToMenu (pluginMenu, instruments, 1000);
    m.addSubMenu ("Instrument plugin (VST3 / AU / LV2)", pluginMenu, instruments.size() > 0);
    m.addItem (2, "Enregistreur audio (micro, guitare…)"_u);
    m.addSeparator();
    if (! Platform::isMobile)
        m.addItem (3, "Rechercher des plugins…"_u);

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addTrackButton), [this, presets, instruments] (int r)
    {
        auto& p = ctx.project;

        if (r == 2)
        {
            p.undo.beginNewTransaction ("Nouvelle piste");
            int n = 1;
            for (auto t : p.getTracks())
                if (! Project::isMidiTrack (t)) ++n;
            auto t = p.addTrack (TrackTypes::audio, "Audio " + String (n));
            ctx.edit.selectTrack (t[IDs::id]);
        }
        else if (r == 3)
        {
            ctx.plugins.showPluginManager();
        }
        else if (r == 4)
        {
            p.undo.beginNewTransaction ("Nouveau batteur");
            const double bar = ctx.beatsPerBar();
            const double length = jmax (bar, std::ceil (p.getSongEndBeat() / bar - 1.0e-6) * bar);
            auto t = DrummerManager::createDrummerTrack (p, "leo", length);
            ctx.edit.selectTrack (t[IDs::id]);
            auto region = t.getChildWithName (IDs::REGION);
            ctx.edit.selectRegion (region);
            if (ctx.openEditor)
                ctx.openEditor (region);
        }
        else if (r >= 100 && r < 100 + presets.size())
        {
            p.undo.beginNewTransaction ("Nouvelle piste");
            auto t = p.addTrack (TrackTypes::midi, presets[r - 100], presets[r - 100]);
            ctx.edit.selectTrack (t[IDs::id]);
        }
        else if (r >= 1000 && r < 1000 + instruments.size())
        {
            auto& desc = instruments.getReference (r - 1000);
            p.undo.beginNewTransaction ("Nouvelle piste");
            auto t = p.addTrack (TrackTypes::midi, desc.name);
            auto inst = t.getChildWithName (IDs::INSTRUMENT);
            t.removeChild (inst, nullptr);
            t.addChild (PluginHost::makePluginNode (IDs::INSTRUMENT, desc), 0, nullptr);
            ctx.edit.selectTrack (t[IDs::id]);
        }
    });
}

void ArrangeView::dropLoop (const File& file, double bpm, const String& category, bool isMidi,
                            int trackIndex, double beat)
{
    auto& p = ctx.project;
    auto track = p.getTracks().getChild (trackIndex);
    p.undo.beginNewTransaction ("Ajouter une boucle");

    const auto name = LoopLibrary::cleanName (file.getFileNameWithoutExtension());

    if (isMidi)
    {
        std::vector<NoteData> notes;
        double length = 4;
        if (! LoopLibrary::readMidiLoop (file, notes, length))
            return;

        if (! track.isValid() || ! Project::isMidiTrack (track))
        {
            const auto preset = Project::presetForCategory (category + " " + name);
            track = p.addTrack (TrackTypes::midi, preset, preset);
        }

        auto r = p.addMidiRegion (track, beat, length, name, notes, true);
        ctx.edit.selectRegion (r);
        return;
    }

    auto clip = ctx.engine.clipCache.getClip (file);
    if (clip == nullptr)
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Fichier illisible",
                                          "Impossible de lire " + file.getFileName());
        return;
    }

    if (bpm <= 0)
        bpm = clip->bpm;

    double length;
    bool looped = false;

    if (bpm > 0)
    {
        length = jmax (1.0, std::round (clip->getLengthSeconds() * bpm / 60.0));
        looped = true;
    }
    else
    {
        length = clip->getLengthSeconds() * p.getTempo() / 60.0;
    }

    if (! track.isValid() || Project::isMidiTrack (track))
        track = p.addTrack (TrackTypes::audio, name);

    auto r = p.addAudioRegion (track, file, beat, length, bpm, looped, name);
    ctx.edit.selectRegion (r);
}
