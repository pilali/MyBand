#include "SectionsPanel.h"
#include "Model/SongSections.h"

using namespace juce;

namespace
{
    Path duplicateIcon()
    {
        Path p;
        p.addRoundedRectangle (0.0f, 6.0f, 15.0f, 15.0f, 2.5f);
        p.addRoundedRectangle (7.0f, 0.0f, 15.0f, 15.0f, 2.5f);
        PathStrokeType (1.8f).createStrokedPath (p, p);
        return p;
    }

    Path deleteIcon()
    {
        Path p;
        p.addRectangle (2.0f, 4.0f, 18.0f, 2.0f);
        p.addRectangle (8.0f, 0.0f, 6.0f, 2.0f);
        Path body;
        body.startNewSubPath (4.0f, 8.0f);
        body.lineTo (6.0f, 22.0f);
        body.lineTo (16.0f, 22.0f);
        body.lineTo (18.0f, 8.0f);
        Path stroked;
        PathStrokeType (1.8f).createStrokedPath (stroked, body);
        p.addPath (stroked);
        return p;
    }
}

//==============================================================================
/** Ligne « Toutes les parties ». */
struct SectionsPanel::AllRow : public Component
{
    explicit AllRow (SectionsPanel& o) : owner (o) {}

    void paint (Graphics& g) override
    {
        // « Toutes les parties » : pas de cycle (un cycle réglé à la main ne correspond à aucune ligne)
        const bool selected = ! (bool) owner.ctx.project.state[IDs::cycleEnabled];
        g.setColour (selected ? Theme::panelLight : Theme::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (6.0f, 2.0f), 6.0f);

        if (selected)
        {
            g.setColour (Theme::accent);
            g.fillRoundedRectangle (10.0f, 10.0f, 4.0f, (float) getHeight() - 20.0f, 2.0f);
        }

        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        g.drawText ("Toutes les parties", 24, 0, getWidth() - 140, getHeight(), Justification::centredLeft);

        const int bars = roundToInt (SongSections::getSongEndBeat (owner.ctx.project) / owner.ctx.beatsPerBar());
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.0f));
        g.drawText (String (bars) + " mesures", getWidth() - 130, 0, 112, getHeight(), Justification::centredRight);
    }

    void mouseUp (const MouseEvent& e) override
    {
        if (e.mouseWasClicked())
        {
            owner.ctx.project.undo.beginNewTransaction ("Toutes les parties");
            SongSections::select (owner.ctx.project, -1);
        }
    }

    SectionsPanel& owner;
};

//==============================================================================
/** Une partie : poignée, nom, mesures, longueur (− n +), dupliquer, supprimer. */
struct SectionsPanel::Row : public Component
{
    Row (SectionsPanel& o, int i) : owner (o), index (i)
    {
        name.setFont (Theme::font (14.0f, true));
        name.setColour (Label::textColourId, Theme::text);
        name.setEditable (false, true, false);
        name.setTooltip ("Double-cliquer pour renommer");
        name.setInterceptsMouseClicks (false, true);   // l'éditeur de texte reste cliquable
        name.onTextChange = [this] { SongSections::renameSection (owner.ctx.project, index, name.getText()); };
        addAndMakeVisible (name);

        bars.setJustificationType (Justification::centred);
        bars.setFont (Theme::font (14.0f, true));
        bars.setColour (Label::textColourId, Theme::text);
        bars.setColour (Label::backgroundColourId, Theme::lcd);
        bars.setEditable (true, true, false);
        bars.setTooltip ("Longueur en mesures (cliquer pour saisir)");
        bars.onTextChange = [this] { setBars (bars.getText().getIntValue()); };
        addAndMakeVisible (bars);

        for (auto* b : { &minus, &plus })
        {
            b->setColour (TextButton::buttonColourId, Theme::panelLight);
            addAndMakeVisible (b);
        }
        minus.setTooltip ("Une mesure de moins"_u);
        plus.setTooltip ("Une mesure de plus");
        minus.onClick = [this] { setBars (SongSections::getBars (section()) - 1); };
        plus.onClick = [this] { setBars (SongSections::getBars (section()) + 1); };
        minus.setRepeatSpeed (400, 80);
        plus.setRepeatSpeed (400, 80);

        duplicate.onClick = [this] { SongSections::duplicateSection (owner.ctx.project, index); };
        remove.onClick = [this] { SongSections::deleteSection (owner.ctx.project, index); };
        addAndMakeVisible (duplicate);
        addAndMakeVisible (remove);

        refresh();
    }

    ValueTree section() const   { return SongSections::getSection (owner.ctx.project, index); }

    void setBars (int n)
    {
        if (n >= 1)
            SongSections::setBars (owner.ctx.project, index, n);
        refresh();
    }

    void refresh()
    {
        auto s = section();
        name.setText (s[IDs::name].toString(), dontSendNotification);
        bars.setText (String (SongSections::getBars (s)), dontSendNotification);
        minus.setEnabled (SongSections::getBars (s) > 1);
        remove.setEnabled (SongSections::getNumSections (owner.ctx.project) > 1);
        repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6, 2);
        r.removeFromLeft (30);                              // poignée
        r.removeFromLeft (14);                              // pastille
        remove.setBounds (r.removeFromRight (32).withSizeKeepingCentre (24, 24));
        duplicate.setBounds (r.removeFromRight (34).withSizeKeepingCentre (24, 24));
        r.removeFromRight (6);
        auto stepper = r.removeFromRight (104).withSizeKeepingCentre (104, 28);
        minus.setBounds (stepper.removeFromLeft (30));
        plus.setBounds (stepper.removeFromRight (30));
        bars.setBounds (stepper.reduced (3, 0));
        name.setBounds (r.removeFromTop (r.getHeight() / 2 + 4).withTrimmedTop (4));
    }

    void paint (Graphics& g) override
    {
        auto& p = owner.ctx.project;
        const bool selected = SongSections::getSelectedIndex (p) == index;
        const bool dragged = owner.dragFrom == index;
        auto b = getLocalBounds().toFloat().reduced (6.0f, 2.0f);

        g.setColour (dragged ? Theme::panelLight.brighter (0.1f) : (selected ? Theme::panelLight : Theme::panel));
        g.fillRoundedRectangle (b, 6.0f);

        if (selected)
        {
            g.setColour (Theme::accent);
            g.fillRoundedRectangle (b.getX() + 4.0f, b.getY() + 8.0f, 4.0f, b.getHeight() - 16.0f, 2.0f);
        }

        // poignée ≡
        g.setColour (Theme::textDim);
        for (int k = 0; k < 3; ++k)
            g.fillRoundedRectangle (b.getX() + 12.0f, b.getCentreY() - 5.0f + (float) k * 5.0f, 14.0f, 2.0f, 1.0f);

        // pastille de couleur
        g.setColour (SongSections::sectionColour (index));
        g.fillEllipse (b.getX() + 32.0f, b.getCentreY() - 4.0f, 8.0f, 8.0f);

        // mesures couvertes
        const int first = SongSections::getFirstBar (p, index);
        const int last = first + SongSections::getBars (section()) - 1;
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.0f));
        g.drawText (first == last ? "Mesure " + String (first) : "Mesures " + String (first) + " – "_u + String (last),
                    name.getX() + 3, getHeight() / 2 + 2, name.getWidth(), 16, Justification::centredLeft);
    }

    bool onHandle (const MouseEvent& e) const   { return e.x < 42; }

    void mouseDown (const MouseEvent& e) override
    {
        dragging = onHandle (e) && SongSections::getNumSections (owner.ctx.project) > 1;
        if (dragging)
            setMouseCursor (MouseCursor::DraggingHandCursor);
    }

    void mouseDrag (const MouseEvent& e) override
    {
        if (dragging)
            owner.dragRow (index, e.getEventRelativeTo (&owner).y);
    }

    void mouseUp (const MouseEvent& e) override
    {
        if (dragging)
        {
            dragging = false;
            setMouseCursor (MouseCursor::NormalCursor);
            owner.endDrag();
            return;
        }

        if (e.mouseWasClicked() && e.getNumberOfClicks() == 1)
        {
            owner.ctx.project.undo.beginNewTransaction ("Choisir la partie");
            SongSections::select (owner.ctx.project, index);
            const double start = SongSections::getStartBeat (owner.ctx.project, index);
            const double end = SongSections::getEndBeat (owner.ctx.project, index);
            const double pos = owner.ctx.engine.getPositionBeats();
            if (pos < start || pos >= end)
                owner.ctx.engine.setPositionBeats (start);
        }
    }

    void mouseDoubleClick (const MouseEvent& e) override
    {
        if (! onHandle (e))
            name.showEditor();
    }

    void mouseMove (const MouseEvent& e) override
    {
        setMouseCursor (onHandle (e) ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
    }

    SectionsPanel& owner;
    int index;
    bool dragging = false;
    Label name, bars;
    TextButton minus { "-" }, plus { "+" };
    IconButton duplicate { "Dupliquer la partie (avec son contenu)", duplicateIcon() },
               remove { "Supprimer la partie (et son contenu)", deleteIcon(), Theme::record };
};

//==============================================================================
SectionsPanel::SectionsPanel (AppContext& c) : ctx (c)
{
    title.setText ("Parties du morceau", dontSendNotification);
    title.setFont (Theme::font (15.0f, true));
    title.setColour (Label::textColourId, Theme::text);
    title.setJustificationType (Justification::centred);
    addAndMakeVisible (title);

    allRow = std::make_unique<AllRow> (*this);
    addAndMakeVisible (*allRow);

    viewport.setViewedComponent (&rowHolder, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    addButton.setColour (TextButton::buttonColourId, Theme::panelLight);
    addButton.onClick = [this]
    {
        SongSections::addSection (ctx.project);
        handleUpdateNowIfNeeded();
        viewport.setViewPosition (0, rowHolder.getHeight());
    };
    addAndMakeVisible (addButton);

    ctx.project.state.addListener (this);
    rebuild();
}

SectionsPanel::~SectionsPanel()
{
    ctx.project.state.removeListener (this);
}

void SectionsPanel::showFor (AppContext& c, Component& target)
{
    auto panel = std::make_unique<SectionsPanel> (c);
    auto area = target.getScreenBounds();
    CallOutBox::launchAsynchronously (std::move (panel), area, nullptr);
}

void SectionsPanel::rebuild()
{
    const int n = SongSections::getNumSections (ctx.project);

    if (rows.size() != n)
    {
        rows.clear();
        for (int i = 0; i < n; ++i)
            rowHolder.addAndMakeVisible (rows.add (new Row (*this, i)));
    }
    else
    {
        for (auto* r : rows)
            r->refresh();
    }

    allRow->repaint();
    updateSize();
}

void SectionsPanel::handleAsyncUpdate()
{
    if (dragFrom < 0)
        rebuild();
}

void SectionsPanel::updateSize()
{
    const int visibleRows = jmin (rows.size(), 8);
    setSize (width, headerHeight + rowHeight + visibleRows * rowHeight + footerHeight + 8);
    resized();
}

void SectionsPanel::resized()
{
    auto r = getLocalBounds();
    title.setBounds (r.removeFromTop (headerHeight));
    allRow->setBounds (r.removeFromTop (rowHeight));
    addButton.setBounds (r.removeFromBottom (footerHeight).reduced (12, 8));
    viewport.setBounds (r);

    rowHolder.setSize (viewport.getWidth() - (rows.size() > 8 ? viewport.getScrollBarThickness() : 0),
                       rows.size() * rowHeight);
    for (int i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, i * rowHeight, rowHolder.getWidth(), rowHeight);
}

void SectionsPanel::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Colours::black.withAlpha (0.4f));
    g.fillRect (0, headerHeight - 1, getWidth(), 1);

    if (dragFrom >= 0 && dropIndex >= 0)
    {
        // repère d'insertion
        const int y = viewport.getY() + dropIndex * rowHeight - viewport.getViewPositionY();
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (12.0f, (float) y - 1.5f, (float) getWidth() - 24.0f, 3.0f, 1.5f);
    }
}

void SectionsPanel::dragRow (int index, int yInPanel)
{
    dragFrom = index;
    const int y = yInPanel - viewport.getY() + viewport.getViewPositionY();
    dropIndex = jlimit (0, rows.size(), (y + rowHeight / 2) / rowHeight);

    // le panneau défile si l'on approche des bords
    if (yInPanel < viewport.getY() + 10)
        viewport.setViewPosition (0, viewport.getViewPositionY() - 8);
    else if (yInPanel > viewport.getBottom() - 10)
        viewport.setViewPosition (0, viewport.getViewPositionY() + 8);

    for (auto* r : rows)
        r->repaint();
    repaint();
}

void SectionsPanel::endDrag()
{
    const int from = dragFrom;
    int to = dropIndex;
    dragFrom = dropIndex = -1;

    // dropIndex désigne un emplacement entre deux lignes
    if (from >= 0 && to >= 0)
    {
        if (to > from)
            --to;
        if (to != from)
            SongSections::moveSection (ctx.project, from, to);
    }

    rebuild();
    repaint();
}
