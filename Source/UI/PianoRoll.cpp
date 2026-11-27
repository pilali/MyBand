#include "PianoRoll.h"
#include "Utf8.h"

using namespace juce;

namespace
{
    bool isBlackKey (int pitch)
    {
        const int n = pitch % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    const StringArray noteNames { "Do", "Do#", "Ré"_u, "Ré#"_u, "Mi", "Fa", "Fa#", "Sol", "Sol#", "La", "La#", "Si" };
}

PianoRoll::PianoRoll (AppContext& c) : ctx (c)
{
    pencilButton.setClickingTogglesState (true);
    addAndMakeVisible (pencilButton);

    gridBox.addItemList ({ "1/4", "1/8", "1/16", "1/32", "Triolet 1/8" }, 1);
    gridBox.setSelectedId (3, dontSendNotification);
    gridBox.setTooltip ("Grille de quantification");
    gridBox.onChange = [this]
    {
        const double values[] = { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0 };
        grid = values[jlimit (0, 4, gridBox.getSelectedItemIndex())];
        repaint();
    };
    addAndMakeVisible (gridBox);

    quantizeButton.setTooltip ("Aligne les notes sélectionnées (ou toutes) sur la grille"_u);
    quantizeButton.onClick = [this] { quantize(); };
    addAndMakeVisible (quantizeButton);

    velocityLabel.setText ("Vélocité"_u, dontSendNotification);
    velocityLabel.setFont (Theme::font (12.0f));
    velocityLabel.setColour (Label::textColourId, Theme::textDim);
    addAndMakeVisible (velocityLabel);

    velocitySlider.setSliderStyle (Slider::LinearHorizontal);
    velocitySlider.setRange (1, 127, 1);
    velocitySlider.setTextBoxStyle (Slider::TextBoxRight, false, 36, 20);
    velocitySlider.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Vélocité"_u); };
    velocitySlider.onValueChange = [this]
    {
        for (auto& n : selection)
            n.setProperty (IDs::velocity, (int) velocitySlider.getValue(), &ctx.project.undo);
    };
    addAndMakeVisible (velocitySlider);

    titleLabel.setFont (Theme::font (14.0f, true));
    addAndMakeVisible (titleLabel);

    addAndMakeVisible (hScroll);
    addAndMakeVisible (vScroll);
    hScroll.addListener (this);
    vScroll.addListener (this);

    setWantsKeyboardFocus (true);
    updateVelocitySlider();
}

PianoRoll::~PianoRoll()
{
    stopAudition();
    if (region.isValid())
        region.removeListener (this);
}

void PianoRoll::setRegion (const ValueTree& r)
{
    if (region == r)
        return;

    if (region.isValid())
        region.removeListener (this);

    region = r;
    selection.clear();

    if (region.isValid())
    {
        region.addListener (this);
        titleLabel.setText (region[IDs::name].toString(), dontSendNotification);
    }
    else
    {
        titleLabel.setText ({}, dontSendNotification);
    }

    scrollX = 0;
    scrollToNotes();
    updateVelocitySlider();
    repaint();
}

void PianoRoll::valueTreeChildRemoved (ValueTree&, ValueTree& child, int)
{
    selection.removeFirstMatchingValue (child);
    repaint();
}

void PianoRoll::valueTreeParentChanged (ValueTree& t)
{
    if (t == region && ! region.getParent().isValid())
        setRegion ({});
}

Rectangle<int> PianoRoll::gridArea() const
{
    return getLocalBounds().withTrimmedTop (toolbarHeight).withTrimmedLeft (keyWidth)
                           .withTrimmedRight (10).withTrimmedBottom (10);
}

double PianoRoll::viewSpan() const
{
    if (! region.isValid())
        return 4.0;
    return (bool) region[IDs::looped] ? (double) region.getProperty (IDs::contentLength, region[IDs::length])
                                      : (double) region[IDs::length];
}

double PianoRoll::toView (double noteStart) const
{
    return (bool) region[IDs::looped] ? noteStart : noteStart - (double) region[IDs::offset];
}

double PianoRoll::fromView (double viewBeat) const
{
    return (bool) region[IDs::looped] ? viewBeat : viewBeat + (double) region[IDs::offset];
}

Rectangle<float> PianoRoll::noteBounds (const ValueTree& n) const
{
    const float x = beatToX (toView (n[IDs::start]));
    const float w = (float) ((double) n[IDs::length] * ppb);
    return { x, (float) pitchToY (n[IDs::pitch]) + 1.0f, jmax (3.0f, w - 1.0f), noteHeight - 2.0f };
}

ValueTree PianoRoll::noteAt (Point<int> p, bool& onEdge) const
{
    if (! region.isValid())
        return {};

    for (int i = region.getNumChildren(); --i >= 0;)
    {
        auto n = region.getChild (i);
        auto b = noteBounds (n);

        if (b.expanded (0, 1).contains (p.toFloat()))
        {
            onEdge = p.x > b.getRight() - jmin (8.0f, b.getWidth() / 3.0f);
            return n;
        }
    }

    return {};
}

//==============================================================================
void PianoRoll::resized()
{
    auto bar = getLocalBounds().removeFromTop (toolbarHeight).reduced (8, 4);
    titleLabel.setBounds (bar.removeFromLeft (180));
    pencilButton.setBounds (bar.removeFromLeft (bar.getHeight() + 4));
    bar.removeFromLeft (6);
    gridBox.setBounds (bar.removeFromLeft (110).reduced (0, 2));
    bar.removeFromLeft (6);
    quantizeButton.setBounds (bar.removeFromLeft (100).reduced (0, 1));
    bar.removeFromLeft (14);
    velocityLabel.setBounds (bar.removeFromLeft (60));
    velocitySlider.setBounds (bar.removeFromLeft (220));

    auto area = getLocalBounds().withTrimmedTop (toolbarHeight);
    vScroll.setBounds (area.removeFromRight (10));
    hScroll.setBounds (area.removeFromBottom (10).withTrimmedLeft (keyWidth));
    updateScrollBars();
}

void PianoRoll::updateScrollBars()
{
    const auto g = gridArea();
    const double totalW = jmax (viewSpan() + 8.0, 16.0) * ppb;
    hScroll.setRangeLimits (0, jmax (totalW, (double) g.getWidth()));
    hScroll.setCurrentRange (scrollX, g.getWidth(), dontSendNotification);
    vScroll.setRangeLimits (0, 128 * noteHeight);
    vScroll.setCurrentRange (scrollY, g.getHeight(), dontSendNotification);
}

void PianoRoll::scrollBarMoved (ScrollBar* b, double start)
{
    if (b == &hScroll) scrollX = start;
    else               scrollY = (int) start;
    repaint();
}

void PianoRoll::scrollToNotes()
{
    int lo = 127, hi = 0;
    for (auto n : region)
    {
        lo = jmin (lo, (int) n[IDs::pitch]);
        hi = jmax (hi, (int) n[IDs::pitch]);
    }

    const int centre = lo <= hi ? (lo + hi) / 2 : 60;
    scrollY = jmax (0, (127 - centre) * noteHeight - gridArea().getHeight() / 2);
    updateScrollBars();
}

void PianoRoll::updateVelocitySlider()
{
    velocitySlider.setEnabled (! selection.isEmpty());
    velocityLabel.setEnabled (! selection.isEmpty());
    if (! selection.isEmpty())
        velocitySlider.setValue (selection.getFirst()[IDs::velocity], dontSendNotification);
}

//==============================================================================
void PianoRoll::paint (Graphics& g)
{
    g.fillAll (Theme::background);
    g.setColour (Theme::panel);
    g.fillRect (getLocalBounds().removeFromTop (toolbarHeight));

    const auto area = gridArea();

    if (! region.isValid())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (15.0f));
        g.drawFittedText ("Double-cliquez sur une région verte (MIDI) pour l'éditer,\n"_u
                          "ou double-cliquez sur une piste d'instrument vide pour créer une région."_u,
                          area, Justification::centred, 3);
        return;
    }

    // rangées
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (area);

        for (int p = 0; p < 128; ++p)
        {
            const int y = pitchToY (p);
            if (y > area.getBottom() || y + noteHeight < area.getY())
                continue;
            g.setColour (isBlackKey (p) ? Theme::lane : Theme::laneAlt.brighter (0.04f));
            g.fillRect (area.getX(), y, area.getWidth(), noteHeight);
            if (p % 12 == 0)
            {
                g.setColour (Theme::gridBar.withAlpha (0.6f));
                g.fillRect (area.getX(), y + noteHeight - 1, area.getWidth(), 1);
            }
        }

        // grille verticale
        const double bpb = ctx.beatsPerBar();
        const double first = jmax (0.0, std::floor (xToBeat ((float) area.getX()) / grid) * grid);
        const double last = xToBeat ((float) area.getRight());
        for (double b = first; b <= last; b += grid)
        {
            const bool isBar = std::fmod (b + 1e-6, bpb) < 1e-3;
            const bool isBeat = std::fmod (b + 1e-6, 1.0) < 1e-3;
            if (! isBeat && grid * ppb < 6) continue;
            g.setColour (isBar ? Theme::gridBar : (isBeat ? Theme::grid.brighter (0.15f) : Theme::grid.withAlpha (0.5f)));
            g.fillRect (beatToX (b), (float) area.getY(), 1.0f, (float) area.getHeight());
        }

        // au-delà de la fin de la région
        const float endX = beatToX (viewSpan());
        g.setColour (Colours::black.withAlpha (0.35f));
        g.fillRect (endX, (float) area.getY(), (float) area.getRight() - endX, (float) area.getHeight());
        g.setColour (Theme::accent);
        g.fillRect (endX, (float) area.getY(), 2.0f, (float) area.getHeight());

        // notes
        const auto colour = Project::getTrackColour (region.getParent());
        for (auto n : region)
        {
            auto b = noteBounds (n);
            if (! b.intersects (area.toFloat()))
                continue;
            const float vel = (float) (int) n[IDs::velocity] / 127.0f;
            const bool sel = selection.contains (n);
            g.setColour (colour.withMultipliedBrightness (0.55f + 0.6f * vel));
            g.fillRoundedRectangle (b, 3.0f);
            g.setColour (sel ? Colours::white : Colours::black.withAlpha (0.5f));
            g.drawRoundedRectangle (b, 3.0f, sel ? 2.0f : 1.0f);
        }

        // tête de lecture (dans le repère de la région)
        const double regionStart = region[IDs::start];
        double ph = ctx.engine.getPositionBeats() - regionStart;
        if ((bool) region[IDs::looped])
            ph = std::fmod (ph + (double) region[IDs::offset], viewSpan());
        if (ph >= 0 && ph <= viewSpan())
        {
            g.setColour (Colours::white.withAlpha (0.8f));
            g.fillRect (beatToX (ph), (float) area.getY(), 1.0f, (float) area.getHeight());
        }

        if (drag == Drag::rubber)
        {
            g.setColour (Theme::accent.withAlpha (0.15f));
            g.fillRect (rubber);
            g.setColour (Theme::accent);
            g.drawRect (rubber, 1);
        }
    }

    // clavier
    {
        Graphics::ScopedSaveState s (g);
        auto keys = Rectangle<int> (0, area.getY(), keyWidth, area.getHeight());
        g.reduceClipRegion (keys);

        for (int p = 0; p < 128; ++p)
        {
            const int y = pitchToY (p);
            if (y > keys.getBottom() || y + noteHeight < keys.getY())
                continue;
            const bool black = isBlackKey (p);
            g.setColour (black ? Colour (0xff1a1a1a) : Colour (0xffeeeeee));
            g.fillRect (0, y, black ? keyWidth * 2 / 3 : keyWidth, noteHeight);
            g.setColour (Colours::black.withAlpha (0.25f));
            g.fillRect (0, y + noteHeight - 1, keyWidth, 1);
            if (p % 12 == 0)
            {
                g.setColour (Colours::black);
                g.setFont (Theme::font (10.0f, true));
                g.drawText (noteNames[0] + String (p / 12 - 1), 0, y, keyWidth - 4, noteHeight, Justification::centredRight);
            }
        }
    }
}

//==============================================================================
void PianoRoll::selectOnly (const ValueTree& n)
{
    selection.clear();
    if (n.isValid())
        selection.add (n);
    updateVelocitySlider();
}

void PianoRoll::startAudition (int pitch, int velocity)
{
    stopAudition();
    auditionNote = pitch;
    ctx.engine.keyboardState.noteOn (1, pitch, (float) velocity / 127.0f);
}

void PianoRoll::stopAudition()
{
    if (auditionNote >= 0)
        ctx.engine.keyboardState.noteOff (1, auditionNote, 0.0f);
    auditionNote = -1;
}

void PianoRoll::ensureRegionCovers (double viewEnd)
{
    if (viewEnd <= viewSpan())
        return;

    const double bar = ctx.beatsPerBar();
    const double newLen = std::ceil (viewEnd / bar) * bar;
    auto* um = &ctx.project.undo;

    if ((bool) region[IDs::looped])
    {
        const double oldContent = viewSpan();
        region.setProperty (IDs::contentLength, newLen, um);
        if ((double) region[IDs::length] < newLen || std::abs ((double) region[IDs::length] - oldContent) < 1e-6)
            region.setProperty (IDs::length, jmax ((double) region[IDs::length], newLen), um);
    }
    else
    {
        region.setProperty (IDs::length, newLen, um);
        region.setProperty (IDs::contentLength, newLen, um);
    }

    updateScrollBars();
}

void PianoRoll::mouseDown (const MouseEvent& e)
{
    grabKeyboardFocus();

    if (! region.isValid())
        return;

    dragStart = e.getPosition();
    originals.clear();

    // clic sur le clavier : pré-écoute
    if (e.x < keyWidth && e.y > toolbarHeight)
    {
        drag = Drag::keyboard;
        startAudition (yToPitch (e.y), 100);
        return;
    }

    if (! gridArea().contains (e.getPosition()))
        return;

    bool onEdge = false;
    auto note = noteAt (e.getPosition(), onEdge);
    ctx.project.undo.beginNewTransaction ("Modifier les notes");

    if (! note.isValid() && pencilButton.getToggleState() && ! e.mods.isPopupMenu())
    {
        // création d'une note
        const double start = jmax (0.0, std::floor (xToBeat ((float) e.x) / grid) * grid);
        const int velocity = selection.isEmpty() ? 100 : (int) selection.getFirst()[IDs::velocity];
        note = ctx.project.addNote (region, { yToPitch (e.y), fromView (start), grid, velocity });
        ensureRegionCovers (start + grid);
        onEdge = true;
    }

    if (note.isValid())
    {
        if (e.mods.isShiftDown())
        {
            if (selection.contains (note)) selection.removeFirstMatchingValue (note);
            else selection.add (note);
        }
        else if (! selection.contains (note))
        {
            selectOnly (note);
        }

        updateVelocitySlider();
        drag = onEdge ? Drag::resize : Drag::move;

        for (auto& n : selection)
            originals.push_back ({ n, n[IDs::start], n[IDs::length], n[IDs::pitch] });

        startAudition (note[IDs::pitch], note[IDs::velocity]);
    }
    else
    {
        if (! e.mods.isShiftDown())
            selectOnly ({});
        drag = Drag::rubber;
        rubber = { e.x, e.y, 0, 0 };
    }

    repaint();
}

void PianoRoll::mouseDrag (const MouseEvent& e)
{
    auto* um = &ctx.project.undo;

    switch (drag)
    {
        case Drag::keyboard:
        {
            const int p = yToPitch (e.y);
            if (p != auditionNote)
                startAudition (p, 100);
            break;
        }

        case Drag::move:
        {
            const double dBeats = snap ((e.x - dragStart.x) / ppb);
            const int dPitch = (dragStart.y - e.y + (e.y < dragStart.y ? noteHeight / 2 : -noteHeight / 2)) / noteHeight;
            double maxEnd = 0;

            for (auto& o : originals)
            {
                const double viewStart = jmax (0.0, toView (o.start) + dBeats);
                o.note.setProperty (IDs::start, fromView (viewStart), um);
                o.note.setProperty (IDs::pitch, jlimit (0, 127, o.pitch + dPitch), um);
                maxEnd = jmax (maxEnd, viewStart + o.length);
            }

            ensureRegionCovers (maxEnd);

            if (! originals.empty())
            {
                const int p = originals.front().note[IDs::pitch];
                if (p != auditionNote)
                    startAudition (p, originals.front().note[IDs::velocity]);
            }
            break;
        }

        case Drag::resize:
        {
            const double d = (e.x - dragStart.x) / ppb;
            double maxEnd = 0;

            for (auto& o : originals)
            {
                const double viewStart = toView (o.start);
                const double end = snap (viewStart + o.length + d);
                const double len = jmax (ctx.edit.snap ? grid : 1.0 / 64.0, end - viewStart);
                o.note.setProperty (IDs::length, len, um);
                maxEnd = jmax (maxEnd, viewStart + len);
            }

            ensureRegionCovers (maxEnd);
            break;
        }

        case Drag::rubber:
        {
            rubber = Rectangle<int> (dragStart, e.getPosition());
            selection.clear();
            for (auto n : region)
                if (noteBounds (n).intersects (rubber.toFloat()))
                    selection.add (n);
            updateVelocitySlider();
            repaint();
            break;
        }

        default:
            break;
    }
}

void PianoRoll::mouseUp (const MouseEvent&)
{
    stopAudition();

    if (drag == Drag::rubber)
        repaint();

    drag = Drag::none;
}

void PianoRoll::mouseMove (const MouseEvent& e)
{
    bool onEdge = false;
    auto n = noteAt (e.getPosition(), onEdge);
    setMouseCursor (n.isValid() && onEdge ? MouseCursor::LeftRightResizeCursor
                                          : (pencilButton.getToggleState() && gridArea().contains (e.getPosition())
                                                 ? MouseCursor::CrosshairCursor : MouseCursor::NormalCursor));
}

void PianoRoll::mouseDoubleClick (const MouseEvent& e)
{
    if (! region.isValid() || ! gridArea().contains (e.getPosition()))
        return;

    bool onEdge;
    auto note = noteAt (e.getPosition(), onEdge);
    ctx.project.undo.beginNewTransaction ("Note");

    if (note.isValid())
    {
        // si on vient de la créer au premier clic en mode crayon, le double-clic la supprime : c'est voulu
        region.removeChild (note, &ctx.project.undo);
        selection.removeFirstMatchingValue (note);
    }
    else
    {
        const double start = jmax (0.0, std::floor (xToBeat ((float) e.x) / grid) * grid);
        auto n = ctx.project.addNote (region, { yToPitch (e.y), fromView (start), grid, 100 });
        ensureRegionCovers (start + grid);
        selectOnly (n);
    }

    updateVelocitySlider();
    repaint();
}

void PianoRoll::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        mouseMagnify (e, 1.0f + w.deltaY);
        return;
    }

    const float dx = e.mods.isShiftDown() ? w.deltaY : w.deltaX;
    const float dy = e.mods.isShiftDown() ? 0.0f : w.deltaY;
    scrollX = jmax (0.0, scrollX - dx * 400.0);
    scrollY = jlimit (0, jmax (0, 128 * noteHeight - gridArea().getHeight()), scrollY - (int) (dy * 300.0f));
    updateScrollBars();
    repaint();
}

void PianoRoll::mouseMagnify (const MouseEvent& e, float scale)
{
    const double anchor = xToBeat ((float) e.x);
    ppb = jlimit (10.0, 600.0, ppb * scale);
    scrollX = jmax (0.0, anchor * ppb - (e.x - gridArea().getX()));
    updateScrollBars();
    repaint();
}

bool PianoRoll::keyPressed (const KeyPress& k)
{
    if (! region.isValid())
        return false;

    if (k == KeyPress::deleteKey || k == KeyPress::backspaceKey)
    {
        deleteSelection();
        return true;
    }

    if (k == KeyPress ('a', ModifierKeys::commandModifier, 0))
    {
        selection.clear();
        for (auto n : region)
            selection.add (n);
        updateVelocitySlider();
        repaint();
        return true;
    }

    if (k == KeyPress::upKey || k == KeyPress::downKey)
    {
        const int amount = k.getModifiers().isShiftDown() ? 12 : 1;
        transposeSelection (k == KeyPress::upKey ? amount : -amount);
        return true;
    }

    if (k == KeyPress ('q', ModifierKeys::noModifiers, 0))
    {
        quantize();
        return true;
    }

    return false;
}

void PianoRoll::deleteSelection()
{
    ctx.project.undo.beginNewTransaction ("Supprimer les notes");
    for (auto& n : selection)
        region.removeChild (n, &ctx.project.undo);
    selection.clear();
    updateVelocitySlider();
}

void PianoRoll::transposeSelection (int semitones)
{
    ctx.project.undo.beginNewTransaction ("Transposer");
    for (auto& n : selection)
        n.setProperty (IDs::pitch, jlimit (0, 127, (int) n[IDs::pitch] + semitones), &ctx.project.undo);
}

void PianoRoll::quantize()
{
    if (! region.isValid())
        return;

    ctx.project.undo.beginNewTransaction ("Quantifier");
    Array<ValueTree> targets = selection;
    if (targets.isEmpty())
        for (auto n : region)
            targets.add (n);

    for (auto& n : targets)
    {
        const double v = toView (n[IDs::start]);
        n.setProperty (IDs::start, fromView (jmax (0.0, std::round (v / grid) * grid)), &ctx.project.undo);
    }
}
