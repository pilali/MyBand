#include "DrummerEditor.h"
#include "Utf8.h"

using namespace juce;

//==============================================================================
// Pavé XY

Rectangle<float> DrummerEditor::XYPad::padArea() const
{
    return getLocalBounds().toFloat().reduced (22.0f, 18.0f);
}

void DrummerEditor::XYPad::paint (Graphics& g)
{
    auto area = padArea();

    g.setColour (Theme::lane);
    g.fillRoundedRectangle (area, 10.0f);

    // dégradé d'intensité
    g.setGradientFill (ColourGradient (colour.withAlpha (0.28f), area.getRight(), area.getY(),
                                       colour.withAlpha (0.02f), area.getX(), area.getBottom(), false));
    g.fillRoundedRectangle (area, 10.0f);

    g.setColour (Colours::white.withAlpha (0.07f));
    for (int i = 1; i < 4; ++i)
    {
        g.fillRect (area.getX() + area.getWidth() * i / 4.0f, area.getY(), 1.0f, area.getHeight());
        g.fillRect (area.getX(), area.getY() + area.getHeight() * i / 4.0f, area.getWidth(), 1.0f);
    }

    g.setColour (Theme::textDim);
    g.setFont (Theme::font (11.0f, true));
    g.drawText ("SIMPLE", area.withHeight (16).translated (0, area.getHeight() + 2), Justification::centredLeft);
    g.drawText ("COMPLEXE", area.withHeight (16).translated (0, area.getHeight() + 2), Justification::centredRight);
    g.drawText ("FORT", area.withHeight (16).translated (0, -17), Justification::centredLeft);
    g.setColour (Theme::textDim.withAlpha (0.7f));
    g.drawText ("DOUX", area.reduced (10.0f, 6.0f).removeFromBottom (14.0f), Justification::centredLeft);

    const Point<float> puck (area.getX() + vx * area.getWidth(), area.getBottom() - vy * area.getHeight());

    g.setColour (colour.withAlpha (0.25f));
    g.fillEllipse (Rectangle<float> (44, 44).withCentre (puck));
    g.setColour (colour);
    g.fillEllipse (Rectangle<float> (24, 24).withCentre (puck));
    g.setColour (Colours::white);
    g.drawEllipse (Rectangle<float> (24, 24).withCentre (puck), 2.0f);
}

void DrummerEditor::XYPad::mouseDown (const MouseEvent& e)
{
    if (onDragStart)
        onDragStart();
    update (e.position);
}

void DrummerEditor::XYPad::mouseDrag (const MouseEvent& e)
{
    update (e.position);
}

void DrummerEditor::XYPad::update (Point<float> p)
{
    auto area = padArea();
    vx = jlimit (0.0f, 1.0f, (p.x - area.getX()) / area.getWidth());
    vy = jlimit (0.0f, 1.0f, (area.getBottom() - p.y) / area.getHeight());
    repaint();

    if (onChange)
        onChange (vx, vy);
}

//==============================================================================
// Cartes des batteurs

DrummerEditor::Card::Card (DrummerEditor& o, const Drummer::Style& s) : owner (o), style (s)
{
    setTooltip (style.description);
    setMouseCursor (MouseCursor::PointingHandCursor);
}

void DrummerEditor::Card::paint (Graphics& g)
{
    const bool selected = owner.currentStyleId() == style.id;
    auto r = getLocalBounds().toFloat().reduced (2.0f);

    g.setColour (selected ? Theme::panelLight.brighter (0.1f) : Theme::panelLight);
    g.fillRoundedRectangle (r, 8.0f);

    if (selected)
    {
        g.setColour (Theme::cycle);
        g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 2.0f);
    }

    auto avatar = r.removeFromLeft (r.getHeight()).reduced (5.0f);
    g.setGradientFill (ColourGradient (style.colour.brighter (0.3f), avatar.getX(), avatar.getY(),
                                       style.colour.darker (0.3f), avatar.getX(), avatar.getBottom(), false));
    g.fillEllipse (avatar);
    g.setColour (Colours::white);
    g.setFont (Theme::font (avatar.getHeight() * 0.5f, true));
    g.drawText (style.name.substring (0, 1), avatar, Justification::centred);

    r.removeFromLeft (4);
    g.setColour (Theme::text);
    g.setFont (Theme::font (14.0f, true));
    g.drawText (style.name, r.removeFromTop (r.getHeight() * 0.55f), Justification::bottomLeft, true);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (11.0f));
    g.drawText (style.genre, r, Justification::topLeft, true);
}

void DrummerEditor::Card::mouseUp (const MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown() && owner.region.isValid())
    {
        auto& p = owner.ctx.project;
        p.undo.beginNewTransaction ("Changer de batteur");
        DrummerManager::setDrummer (p, owner.region, style.id);
    }
}

//==============================================================================
DrummerEditor::LabelledSlider::LabelledSlider (const String& name, const String& left, const String& right)
{
    label.setText (name, dontSendNotification);
    label.setFont (Theme::font (12.0f, true));
    leftLabel.setText (left, dontSendNotification);
    rightLabel.setText (right, dontSendNotification);
    rightLabel.setJustificationType (Justification::centredRight);

    for (auto* l : { &leftLabel, &rightLabel })
    {
        l->setFont (Theme::font (10.5f));
        l->setColour (Label::textColourId, Theme::textDim);
    }

    slider.setSliderStyle (Slider::LinearHorizontal);
    slider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    slider.setColour (Slider::trackColourId, Theme::cycle);

    for (auto* c : std::initializer_list<Component*> { &label, &leftLabel, &rightLabel, &slider })
        addAndMakeVisible (c);
}

void DrummerEditor::LabelledSlider::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (16);
    label.setBounds (top);
    auto bottom = r.removeFromBottom (13);
    leftLabel.setBounds (bottom.removeFromLeft (bottom.getWidth() / 2));
    rightLabel.setBounds (bottom);
    slider.setBounds (r);
}

//==============================================================================
DrummerEditor::DrummerEditor (AppContext& c) : ctx (c)
{
    for (auto& s : Drummer::getStyles())
        addAndMakeVisible (cards.add (new Card (*this, s)));

    title.setFont (Theme::font (17.0f, true));
    description.setFont (Theme::font (12.0f));
    description.setColour (Label::textColourId, Theme::textDim);
    description.setJustificationType (Justification::topLeft);
    description.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (title);
    addAndMakeVisible (description);

    kitLabel.setText ("Kit", dontSendNotification);
    kitLabel.setFont (Theme::font (12.0f, true));
    addAndMakeVisible (kitLabel);

    kitBox.addItemList (Drummer::getKitNames(), 1);
    kitBox.onChange = [this]
    {
        auto track = region.getParent();
        auto inst = track.getChildWithName (IDs::INSTRUMENT);
        const auto kit = kitBox.getText();
        if (! inst.isValid() || kit.isEmpty() || (inst[IDs::kind].toString() == "builtin" && inst[IDs::preset].toString() == kit))
            return;

        auto& p = ctx.project;
        p.undo.beginNewTransaction ("Changer de kit");
        track.removeChild (inst, &p.undo);
        track.addChild (PluginHost::makeBuiltinNode (IDs::INSTRUMENT, kit), 0, &p.undo);
    };
    addAndMakeVisible (kitBox);

    cymbalBox.addItemList ({ "Cymbale : automatique", "Cymbale : charleston", "Cymbale : ride" }, 1);
    cymbalBox.onChange = [this]
    {
        if (region.isValid() && (int) region[IDs::cymbal] != cymbalBox.getSelectedItemIndex())
        {
            ctx.project.undo.beginNewTransaction ("Cymbale");
            region.setProperty (IDs::cymbal, cymbalBox.getSelectedItemIndex(), &ctx.project.undo);
        }
    };
    addAndMakeVisible (cymbalBox);

    pad.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Complexité / intensité"_u); };
    pad.onChange = [this] (float x, float y)
    {
        if (! region.isValid()) return;
        region.setProperty (IDs::complexity, x, &ctx.project.undo);
        region.setProperty (IDs::loudness, y, &ctx.project.undo);
    };
    addAndMakeVisible (pad);

    bindSlider (fills, IDs::fills, 0.0, 1.0, 0.5);
    bindSlider (swing, IDs::swing, 0.0, 1.0, 0.0);
    bindSlider (feel, IDs::feel, -1.0, 1.0, 0.0);
    bindSlider (humanize, IDs::humanize, 0.0, 1.0, 0.6);

    percussion.onClick = [this]
    {
        ctx.project.undo.beginNewTransaction ("Percussions");
        region.setProperty (IDs::percussion, percussion.getToggleState(), &ctx.project.undo);
    };
    addAndMakeVisible (percussion);

    variationButton.setTooltip ("Le batteur rejoue la partie autrement, avec les mêmes réglages"_u);
    variationButton.onClick = [this]
    {
        ctx.project.undo.beginNewTransaction ("Nouvelle variation");
        region.setProperty (IDs::seed, Random::getSystemRandom().nextInt (1 << 20) + 1, &ctx.project.undo);
    };
    addAndMakeVisible (variationButton);

    convertButton.setTooltip ("Fige les notes pour les éditer librement dans le piano roll"_u);
    convertButton.onClick = [this]
    {
        auto r = region;
        ctx.project.undo.beginNewTransaction ("Convertir en région MIDI"_u);
        DrummerManager::convertToMidi (ctx.project, r);
        if (ctx.openEditor)
            ctx.openEditor (r);
    };
    addAndMakeVisible (convertButton);

    emptyLabel.setText ("Sélectionnez une région de batteur (jaune)."_u, dontSendNotification);
    emptyLabel.setJustificationType (Justification::centred);
    emptyLabel.setColour (Label::textColourId, Theme::textDim);
    addChildComponent (emptyLabel);

    ctx.project.state.addListener (this);
    refresh();
}

DrummerEditor::~DrummerEditor()
{
    ctx.project.state.removeListener (this);
}

void DrummerEditor::bindSlider (LabelledSlider& s, const Identifier& id, double min, double max, double def)
{
    s.slider.setRange (min, max);
    s.slider.setDoubleClickReturnValue (true, def);
    s.slider.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Réglage du batteur"_u); };
    s.slider.onValueChange = [this, &s, id]
    {
        if (region.isValid())
            region.setProperty (id, s.slider.getValue(), &ctx.project.undo);
    };
    addAndMakeVisible (s);
}

String DrummerEditor::currentStyleId() const
{
    return region[IDs::drummer].toString();
}

void DrummerEditor::setRegion (const ValueTree& r)
{
    region = DrummerManager::isDrummerRegion (r) ? r : ValueTree();
    refresh();
}

void DrummerEditor::refresh()
{
    const bool valid = DrummerManager::isDrummerRegion (region);

    for (auto* c : getChildren())
        c->setVisible (valid);
    emptyLabel.setVisible (! valid);

    if (! valid)
        return;

    const auto params = Drummer::Params::fromRegion (region);
    const auto& style = Drummer::findStyle (params.style);

    title.setText (style.name + "  ·  "_u + style.genre, dontSendNotification);
    title.setColour (Label::textColourId, style.colour.brighter (0.2f));
    description.setText (style.description, dontSendNotification);

    pad.colour = style.colour;
    pad.setValues (params.complexity, params.loudness);

    for (auto* s : { &fills, &swing, &feel, &humanize })
        if (! s->slider.isMouseButtonDown())
        {
            const float v = s == &fills ? params.fills : s == &swing ? params.swing : s == &feel ? params.feel : params.humanize;
            s->slider.setValue (v, dontSendNotification);
        }

    percussion.setToggleState (params.percussion, dontSendNotification);
    percussion.setEnabled (style.percussionNote > 0);
    cymbalBox.setSelectedItemIndex (params.cymbal, dontSendNotification);

    auto inst = region.getParent().getChildWithName (IDs::INSTRUMENT);
    if (inst[IDs::kind].toString() == "builtin" && Drummer::isDrumKit (inst[IDs::preset].toString()))
        kitBox.setText (inst[IDs::preset].toString(), dontSendNotification);
    else
        kitBox.setText (PluginHost::getDisplayName (inst) + " (plugin)", dontSendNotification);

    for (auto* card : cards)
        card->repaint();
}

void DrummerEditor::valueTreePropertyChanged (ValueTree& t, const Identifier& p)
{
    if (! region.isValid())
        return;

    if (t == region && p != IDs::offset && p != IDs::contentLength && p != IDs::looped)
    {
        if (! DrummerManager::isDrummerRegion (region))
            region = {};
        refresh();
    }
    else if (t.hasType (IDs::INSTRUMENT) && t.getParent() == region.getParent())
        refresh();
}

void DrummerEditor::valueTreeParentChanged (ValueTree& t)
{
    if (t == region && ! region.getParent().isValid())
        setRegion ({});
}

void DrummerEditor::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Theme::cycle.withAlpha (0.6f));
    g.fillRect (0, 0, getWidth(), 2);
}

void DrummerEditor::resized()
{
    auto r = getLocalBounds().reduced (14, 10);
    emptyLabel.setBounds (r);

    // gauche : batteurs + kit
    auto left = r.removeFromLeft (jmin (360, r.getWidth() / 3));
    title.setBounds (left.removeFromTop (24));
    description.setBounds (left.removeFromTop (32));
    auto kitRow = left.removeFromBottom (28);
    kitLabel.setBounds (kitRow.removeFromLeft (30));
    kitBox.setBounds (kitRow);
    left.removeFromBottom (6);

    const int rows = (cards.size() + 1) / 2;
    const int cardH = jlimit (30, 48, left.getHeight() / jmax (1, rows));
    const int cardW = left.getWidth() / 2;
    for (int i = 0; i < cards.size(); ++i)
        cards[i]->setBounds (left.getX() + (i % 2) * cardW, left.getY() + (i / 2) * cardH, cardW, cardH);

    r.removeFromLeft (10);

    // droite : réglages
    auto right = r.removeFromRight (jmin (300, r.getWidth() / 2));
    const int h = jmax (34, (right.getHeight() - 70) / 4);
    for (auto* s : { &fills, &swing, &feel, &humanize })
        s->setBounds (right.removeFromTop (h).reduced (0, 2));

    auto row = right.removeFromTop (26);
    percussion.setBounds (row.removeFromLeft (row.getWidth() / 2));
    cymbalBox.setBounds (row.reduced (2, 1));
    right.removeFromTop (6);
    auto buttons = right.removeFromTop (30);
    variationButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
    convertButton.setBounds (buttons.reduced (2, 0));

    // centre : pavé XY
    pad.setBounds (r);
}
