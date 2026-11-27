#include "TrackInspector.h"
#include "Utf8.h"
#include "Engine/BuiltinInstrument.h"

using namespace juce;

TrackInspector::Knob::Knob (const String& name)
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
    label.setText (name, dontSendNotification);
    label.setJustificationType (Justification::centred);
    label.setFont (Theme::font (12.0f));
    label.setColour (Label::textColourId, Theme::textDim);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void TrackInspector::Knob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromBottom (18));
    slider.setBounds (r);
}

//==============================================================================
TrackInspector::EffectRow::EffectRow (TrackInspector& o, ValueTree n) : owner (o), node (n)
{
    enabled.setToggleState (! (bool) node[IDs::bypass], dontSendNotification);
    enabled.setTooltip ("Activer / contourner l'effet");
    enabled.onClick = [this]
    {
        node.setProperty (IDs::bypass, ! enabled.getToggleState(), &owner.ctx.project.undo);
    };

    edit.onClick = [this]
    {
        auto* proc = owner.ctx.engine.getEffectProcessor (owner.track[IDs::id], node);
        if (proc != nullptr)
        {
            // le footswitch des interfaces modgui commande le bypass de l'effet
            PluginWindows::BypassAccess bypass;
            bypass.get = [n = node] { return (bool) n[IDs::bypass]; };
            bypass.set = [n = node, &undo = owner.ctx.project.undo] (bool b) mutable { n.setProperty (IDs::bypass, b, &undo); };

            PluginWindows::show (proc, PluginHost::getDisplayName (node) + " — "_u + owner.track[IDs::name].toString(),
                                 std::move (bypass));
        }
    };

    up.setTooltip ("Monter dans la chaîne"_u);
    up.onClick = [this]
    {
        auto parent = node.getParent();
        const int i = parent.indexOf (node);
        if (i > 0)
        {
            owner.ctx.project.undo.beginNewTransaction ("Réordonner les effets"_u);
            parent.moveChild (i, i - 1, &owner.ctx.project.undo);
        }
    };

    remove.onClick = [this]
    {
        owner.ctx.project.undo.beginNewTransaction ("Retirer l'effet");
        node.getParent().removeChild (node, &owner.ctx.project.undo);
    };

    for (auto* c : std::initializer_list<Component*> { &enabled, &edit, &remove, &up })
        addAndMakeVisible (c);
}

void TrackInspector::EffectRow::paint (Graphics& g)
{
    g.setColour (Theme::panelLight);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);

    const bool loaded = owner.ctx.engine.getEffectProcessor (owner.track[IDs::id], node) != nullptr;
    g.setColour (loaded ? Theme::text : Theme::record);
    g.setFont (Theme::font (14.0f));
    g.drawText (PluginHost::getDisplayName (node) + (loaded ? String() : String (" (non chargé)"_u)),
                getLocalBounds().withTrimmedLeft (34).withTrimmedRight (200), Justification::centredLeft, true);
}

void TrackInspector::EffectRow::resized()
{
    auto r = getLocalBounds().reduced (4);
    enabled.setBounds (r.removeFromLeft (26));
    remove.setBounds (r.removeFromRight (70));
    r.removeFromRight (4);
    edit.setBounds (r.removeFromRight (80));
    r.removeFromRight (4);
    up.setBounds (r.removeFromRight (30));
}

//==============================================================================
TrackInspector::TrackInspector (AppContext& c) : ctx (c)
{
    title.setFont (Theme::font (18.0f, true));
    addAndMakeVisible (title);

    instrumentLabel.setText ("INSTRUMENT", dontSendNotification);
    effectsLabel.setText ("EFFETS (plugins)", dontSendNotification);
    for (auto* l : { &instrumentLabel, &effectsLabel })
    {
        l->setFont (Theme::font (11.0f, true));
        l->setColour (Label::textColourId, Theme::textDim);
        addAndMakeVisible (l);
    }

    emptyLabel.setText ("Sélectionnez une piste pour afficher ses réglages."_u, dontSendNotification);
    emptyLabel.setJustificationType (Justification::centred);
    emptyLabel.setColour (Label::textColourId, Theme::textDim);
    addChildComponent (emptyLabel);

    instrumentButton.onClick = [this] { showInstrumentMenu(); };
    addAndMakeVisible (instrumentButton);

    showInstrumentButton.onClick = [this]
    {
        if (auto* proc = ctx.engine.getInstrumentProcessor (track[IDs::id]))
            PluginWindows::show (proc, proc->getName() + " — "_u + track[IDs::name].toString());
    };
    addAndMakeVisible (showInstrumentButton);

    addEffectButton.onClick = [this] { showAddEffectMenu(); };
    addAndMakeVisible (addEffectButton);

    bindKnob (volume, IDs::volume, 0.0, 1.2, 0.8);
    bindKnob (pan, IDs::pan, -1.0, 1.0, 0.0);
    bindKnob (reverb, IDs::reverbSend, 0.0, 1.0, 0.15);
    bindKnob (echo, IDs::echoSend, 0.0, 1.0, 0.0);

    ctx.edit.addChangeListener (this);
    ctx.project.state.addListener (this);
    setTrack (ctx.project.findTrack (ctx.edit.selectedTrackId));
}

TrackInspector::~TrackInspector()
{
    ctx.edit.removeChangeListener (this);
    ctx.project.state.removeListener (this);
}

void TrackInspector::bindKnob (Knob& k, const Identifier& id, double min, double max, double def)
{
    k.slider.setRange (min, max);
    k.slider.setDoubleClickReturnValue (true, def);
    k.slider.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Réglage de piste"_u); };
    k.slider.onValueChange = [this, &k, id]
    {
        if (track.isValid())
            track.setProperty (id, k.slider.getValue(), &ctx.project.undo);
    };
    addAndMakeVisible (k);
}

void TrackInspector::changeListenerCallback (ChangeBroadcaster*)
{
    auto t = ctx.project.findTrack (ctx.edit.selectedTrackId);
    if (t != track)
        setTrack (t);
}

void TrackInspector::setTrack (const ValueTree& t)
{
    track = t;
    rebuild();
}

void TrackInspector::rebuild()
{
    effectRows.clear();
    const bool valid = track.isValid();

    for (auto* c : std::initializer_list<Component*> { &title, &instrumentLabel, &effectsLabel, &instrumentButton,
                                                       &showInstrumentButton, &addEffectButton, &volume, &pan, &reverb, &echo })
        c->setVisible (valid);

    emptyLabel.setVisible (! valid);

    if (! valid)
        return;

    const bool isMidi = Project::isMidiTrack (track);
    title.setText (track[IDs::name].toString(), dontSendNotification);
    title.setColour (Label::textColourId, Project::getTrackColour (track).brighter (0.3f));

    instrumentLabel.setVisible (isMidi);
    instrumentButton.setVisible (isMidi);
    showInstrumentButton.setVisible (isMidi);

    if (isMidi)
    {
        auto inst = track.getChildWithName (IDs::INSTRUMENT);
        auto err = ctx.engine.getTrackLoadError (track[IDs::id]);
        instrumentButton.setButtonText ((inst.isValid() ? PluginHost::getDisplayName (inst) : String ("Aucun")) + "  ▾"_u);
        instrumentButton.setTooltip (err);
        auto* proc = ctx.engine.getInstrumentProcessor (track[IDs::id]);
        showInstrumentButton.setEnabled (proc != nullptr && inst[IDs::kind].toString() == "plugin");
    }

    for (auto fx : track.getChildWithName (IDs::EFFECTS))
        addAndMakeVisible (effectRows.add (new EffectRow (*this, fx)));

    volume.slider.setValue (track.getProperty (IDs::volume, 0.8), dontSendNotification);
    pan.slider.setValue (track.getProperty (IDs::pan, 0.0), dontSendNotification);
    reverb.slider.setValue (track.getProperty (IDs::reverbSend, 0.0), dontSendNotification);
    echo.slider.setValue (track.getProperty (IDs::echoSend, 0.0), dontSendNotification);

    resized();
    repaint();
}

void TrackInspector::valueTreePropertyChanged (ValueTree& t, const Identifier& p)
{
    if (p == IDs::state || ! track.isValid())
        return;

    if (t == track)
    {
        if (p == IDs::name)
            title.setText (track[IDs::name].toString(), dontSendNotification);
        else if (p == IDs::volume && ! volume.slider.isMouseButtonDown())
            volume.slider.setValue (track[p], dontSendNotification);
        else if (p == IDs::pan && ! pan.slider.isMouseButtonDown())
            pan.slider.setValue (track[p], dontSendNotification);
        else if (p == IDs::reverbSend && ! reverb.slider.isMouseButtonDown())
            reverb.slider.setValue (track[p], dontSendNotification);
        else if (p == IDs::echoSend && ! echo.slider.isMouseButtonDown())
            echo.slider.setValue (track[p], dontSendNotification);
    }
    else if (t.isAChildOf (track) && ! t.hasType (IDs::REGION) && ! t.hasType (IDs::NOTE))
    {
        // le moteur recrée le processeur de façon asynchrone : on rafraîchit après
        MessageManager::callAsync ([sp = SafePointer<TrackInspector> (this)] { if (sp) sp->rebuild(); });
    }
}

void TrackInspector::valueTreeChildAdded (ValueTree& parent, ValueTree&)
{
    if (parent == track || parent.isAChildOf (track))
        if (! parent.hasType (IDs::REGION) && ! parent.hasType (IDs::TRACK))
            MessageManager::callAsync ([sp = SafePointer<TrackInspector> (this)] { if (sp) sp->rebuild(); });

    if (parent == track)
        MessageManager::callAsync ([sp = SafePointer<TrackInspector> (this)] { if (sp) sp->rebuild(); });
}

void TrackInspector::valueTreeChildRemoved (ValueTree& parent, ValueTree& child, int)
{
    if (child == track)
    {
        setTrack ({});
        return;
    }

    if (parent == track || parent.isAChildOf (track))
        if (! parent.hasType (IDs::REGION))
            MessageManager::callAsync ([sp = SafePointer<TrackInspector> (this)] { if (sp) sp->rebuild(); });
}

void TrackInspector::valueTreeChildOrderChanged (ValueTree& parent, int, int)
{
    if (parent.isAChildOf (track))
        rebuild();
}

void TrackInspector::showInstrumentMenu()
{
    PopupMenu m;
    const auto presets = BuiltinInstrument::getPresetNames();
    m.addSectionHeader ("Instruments intégrés"_u);
    for (int i = 0; i < presets.size(); ++i)
        m.addItem (100 + i, presets[i]);

    auto instruments = ctx.plugins.getInstruments();
    PopupMenu plugins;
    PluginHost::addPluginsToMenu (plugins, instruments, 1000);
    m.addSeparator();
    m.addSubMenu ("Plugins (VST3 / AU / LV2)", plugins, instruments.size() > 0);
    m.addItem (1, "Rechercher des plugins…"_u);

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&instrumentButton), [this, presets, instruments] (int r)
    {
        if (r == 1) { ctx.plugins.showPluginManager(); return; }
        if (! track.isValid() || r <= 0) return;

        ValueTree node;
        if (r >= 100 && r < 100 + presets.size())
            node = PluginHost::makeBuiltinNode (IDs::INSTRUMENT, presets[r - 100]);
        else if (r >= 1000 && r < 1000 + instruments.size())
            node = PluginHost::makePluginNode (IDs::INSTRUMENT, instruments.getReference (r - 1000));

        if (! node.isValid())
            return;

        auto* um = &ctx.project.undo;
        um->beginNewTransaction ("Changer d'instrument");
        auto old = track.getChildWithName (IDs::INSTRUMENT);
        if (old.isValid())
            track.removeChild (old, um);
        track.addChild (node, 0, um);
    });
}

void TrackInspector::showAddEffectMenu()
{
    auto effects = ctx.plugins.getEffects();
    PopupMenu m;

    if (effects.isEmpty())
        m.addItem (-1, "Aucun plugin d'effet connu", false);
    else
        PluginHost::addPluginsToMenu (m, effects, 1000);

    m.addSeparator();
    m.addItem (1, "Rechercher des plugins…"_u);

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addEffectButton), [this, effects] (int r)
    {
        if (r == 1) { ctx.plugins.showPluginManager(); return; }
        if (! track.isValid() || r < 1000 || r >= 1000 + effects.size()) return;

        auto fxList = track.getChildWithName (IDs::EFFECTS);
        if (! fxList.isValid())
        {
            fxList = ValueTree (IDs::EFFECTS);
            track.appendChild (fxList, nullptr);
        }

        ctx.project.undo.beginNewTransaction ("Ajouter un effet");
        fxList.appendChild (PluginHost::makePluginNode (IDs::PLUGIN, effects.getReference (r - 1000)), &ctx.project.undo);
    });
}

void TrackInspector::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
}

void TrackInspector::resized()
{
    auto r = getLocalBounds().reduced (16, 10);
    emptyLabel.setBounds (r);

    title.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);

    // colonne de droite : boutons rotatifs façon « Commandes de piste »
    auto knobs = r.removeFromRight (jmin (440, r.getWidth() / 2));
    const int kw = knobs.getWidth() / 4;
    for (auto* k : { &volume, &pan, &reverb, &echo })
        k->setBounds (knobs.removeFromLeft (kw).withHeight (jmin (100, knobs.getHeight())).reduced (6, 0));

    r.removeFromRight (20);

    if (instrumentButton.isVisible())
    {
        instrumentLabel.setBounds (r.removeFromTop (16));
        auto row = r.removeFromTop (32);
        showInstrumentButton.setBounds (row.removeFromRight (100));
        row.removeFromRight (6);
        instrumentButton.setBounds (row);
        r.removeFromTop (10);
    }

    auto fxHeader = r.removeFromTop (26);
    addEffectButton.setBounds (fxHeader.removeFromRight (160));
    effectsLabel.setBounds (fxHeader);
    r.removeFromTop (4);

    for (auto* row : effectRows)
    {
        row->setBounds (r.removeFromTop (34));
        r.removeFromTop (4);
    }
}

//==============================================================================
KeyboardPanel::KeyboardPanel (AppContext& c)
    : ctx (c), keyboard (c.engine.keyboardState, MidiKeyboardComponent::horizontalKeyboard)
{
    keyboard.setAvailableRange (21, 108);
    keyboard.setOctaveForMiddleC (4);
    keyboard.setLowestVisibleKey (baseOctave * 12 + 12);
    keyboard.setKeyWidth (34.0f);
    keyboard.setScrollButtonsVisible (false);
    keyboard.setVelocity (0.8f, true);
    keyboard.setKeyPressBaseOctave (baseOctave + 1);
    keyboard.setWantsKeyboardFocus (false);
    addAndMakeVisible (keyboard);

    octaveDown.onClick = [this]
    {
        baseOctave = jmax (0, baseOctave - 1);
        keyboard.setLowestVisibleKey (baseOctave * 12 + 12);
        keyboard.setKeyPressBaseOctave (baseOctave + 1);
        updateInfo();
    };
    octaveUp.onClick = [this]
    {
        baseOctave = jmin (6, baseOctave + 1);
        keyboard.setLowestVisibleKey (baseOctave * 12 + 12);
        keyboard.setKeyPressBaseOctave (baseOctave + 1);
        updateInfo();
    };

    addAndMakeVisible (octaveDown);
    addAndMakeVisible (octaveUp);
    info.setFont (Theme::font (14.0f, true));
    info.setJustificationType (Justification::centred);
    addAndMakeVisible (info);

    ctx.edit.addChangeListener (this);
    updateInfo();
}

KeyboardPanel::~KeyboardPanel()
{
    ctx.edit.removeChangeListener (this);
}

void KeyboardPanel::updateInfo()
{
    auto t = ctx.project.findTrack (ctx.edit.selectedTrackId);
    String text;

    if (! t.isValid())
        text = "Aucune piste sélectionnée"_u;
    else if (! Project::isMidiTrack (t))
        text = "« "_u + t[IDs::name].toString() + " » est une piste audio : sélectionnez une piste d'instrument pour jouer"_u;
    else
        text = t[IDs::name].toString() + "  —  "_u + PluginHost::getDisplayName (t.getChildWithName (IDs::INSTRUMENT))
               + "   (octave " + String (baseOctave + 1) + ")";

    info.setText (text, dontSendNotification);
}

void KeyboardPanel::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
}

void KeyboardPanel::resized()
{
    auto r = getLocalBounds().reduced (10, 6);
    auto top = r.removeFromTop (30);
    octaveDown.setBounds (top.removeFromLeft (100));
    octaveUp.setBounds (top.removeFromRight (100));
    info.setBounds (top);
    r.removeFromTop (6);

    // touches assez larges pour couvrir la largeur disponible (≈ 2 octaves et demie)
    keyboard.setKeyWidth (jmax (24.0f, r.getWidth() / 22.0f));
    keyboard.setBounds (r);
    keyboard.setLowestVisibleKey (baseOctave * 12 + 12);
}
