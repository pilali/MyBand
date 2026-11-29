#include "TrackInspector.h"
#include "Platform.h"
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
            PluginWindows::show (proc, PluginHost::getDisplayName (node) + " — "_u + owner.track[IDs::name].toString(),
                                 owner.ctx.plugins.makeEditorContext (node, &owner.ctx.project.undo));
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
    inputLabel.setText ("ENTRÉE"_u, dontSendNotification);
    outputLabel.setText ("SORTIE", dontSendNotification);
    for (auto* l : { &instrumentLabel, &effectsLabel, &inputLabel, &outputLabel })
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
            PluginWindows::show (proc, proc->getName() + " — "_u + track[IDs::name].toString(),
                                 ctx.plugins.makeEditorContext (track.getChildWithName (IDs::INSTRUMENT), &ctx.project.undo));
    };
    addAndMakeVisible (showInstrumentButton);

    inputBox.setTooltip ("Entrée de l'interface audio enregistrée (et écoutée) sur cette piste"_u);
    inputBox.onChange = [this] { inputChosen(); };
    addAndMakeVisible (inputBox);

    outputBox.setTooltip ("Sortie principale (mixage) ou paire de sorties séparée de l'interface audio, "
                          "après volume et panoramique ; l'export du morceau mixe toutes les pistes"_u);
    outputBox.onChange = [this] { outputChosen(); };
    addAndMakeVisible (outputBox);

    addEffectButton.onClick = [this] { showAddEffectMenu(); };
    addAndMakeVisible (addEffectButton);
    addEffectButton.setEnabled (! Platform::isMobile);   // pas de plugins d'effet sur Android

    bindKnob (volume, IDs::volume, 0.0, 1.2, 0.8);
    bindKnob (pan, IDs::pan, -1.0, 1.0, 0.0);
    bindKnob (reverb, IDs::reverbSend, 0.0, 1.0, 0.15);
    bindKnob (echo, IDs::echoSend, 0.0, 1.0, 0.0);

    ctx.edit.addChangeListener (this);
    ctx.deviceManager.addChangeListener (this);   // la liste des entrées suit le périphérique
    ctx.project.state.addListener (this);
    setTrack (ctx.project.findTrack (ctx.edit.selectedTrackId));
}

TrackInspector::~TrackInspector()
{
    ctx.edit.removeChangeListener (this);
    ctx.deviceManager.removeChangeListener (this);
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

void TrackInspector::changeListenerCallback (ChangeBroadcaster* source)
{
    if (source == &ctx.deviceManager)
    {
        updateInputBox();
        updateOutputBox();
        return;
    }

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

    for (auto* c : std::initializer_list<Component*> { &title, &instrumentLabel, &effectsLabel, &inputLabel, &inputBox, &outputLabel, &outputBox, &instrumentButton,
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
    inputLabel.setVisible (! isMidi);
    inputBox.setVisible (! isMidi);
    updateInputBox();
    updateOutputBox();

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
        else if (p == IDs::inputChannel || p == IDs::inputStereo)
            updateInputBox();   // annuler / rétablir
        else if (p == IDs::outputChannel)
            updateOutputBox();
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

namespace
{
    // identifiants du menu des entrées : mono = 1 + canal, stéréo = 1001 + premier canal
    constexpr int monoBase = 1, stereoBase = 1001;
}

void TrackInspector::updateInputBox()
{
    inputBox.clear (dontSendNotification);

    if (! track.isValid() || Project::isMidiTrack (track))
        return;

    StringArray names;
    if (auto* device = ctx.deviceManager.getCurrentAudioDevice())
        names = device->getInputChannelNames();

    const int numNames = jmin (names.size(), AudioEngine::maxInputChannels);
    const int channel = (int) track.getProperty (IDs::inputChannel, 0);
    const bool stereo = (bool) track.getProperty (IDs::inputStereo, false);
    const int selectedId = (stereo ? stereoBase : monoBase) + channel;

    auto label = [&names] (int ch)
    {
        auto n = names[ch].trim();
        return "Entrée "_u + String (ch + 1) + (n.isNotEmpty() && n != String (ch + 1) ? "  (" + n + ")" : String());
    };

    inputBox.addSectionHeading ("Mono");
    for (int ch = 0; ch < numNames; ++ch)
        inputBox.addItem (label (ch), monoBase + ch);

    if (numNames >= 2)
    {
        inputBox.addSectionHeading ("Stéréo"_u);
        for (int ch = 0; ch + 1 < numNames; ch += 2)
            inputBox.addItem ("Entrées "_u + String (ch + 1) + "-" + String (ch + 2), stereoBase + ch);
    }

    // entrée mémorisée absente du périphérique actuel : on la garde visible, signalée
    if (inputBox.indexOfItemId (selectedId) < 0)
    {
        inputBox.addSeparator();
        inputBox.addItem ((stereo ? "Entrées "_u + String (channel + 1) + "-" + String (channel + 2)
                                  : "Entrée "_u + String (channel + 1)) + " (indisponible)"_u, selectedId);
    }

    inputBox.setSelectedId (selectedId, dontSendNotification);
}

void TrackInspector::inputChosen()
{
    const int id = inputBox.getSelectedId();
    if (! track.isValid() || id <= 0)
        return;

    const bool stereo = id >= stereoBase;
    const int channel = id - (stereo ? stereoBase : monoBase);

    if (channel == (int) track.getProperty (IDs::inputChannel, 0) && stereo == (bool) track.getProperty (IDs::inputStereo, false))
        return;

    auto* um = &ctx.project.undo;
    um->beginNewTransaction ("Changer d'entrée"_u);
    track.setProperty (IDs::inputChannel, channel, um);
    track.setProperty (IDs::inputStereo, stereo, um);
    ctx.engine.ensureInputEnabled (channel, stereo);
}

void TrackInspector::updateOutputBox()
{
    outputBox.clear (dontSendNotification);

    if (! track.isValid())
        return;

    StringArray names;
    if (auto* device = ctx.deviceManager.getCurrentAudioDevice())
        names = device->getOutputChannelNames();

    const int numNames = jmin (names.size(), AudioEngine::maxOutputChannels);
    const int channel = (int) track.getProperty (IDs::outputChannel, -1);
    const int master = ctx.engine.getMasterOutput();
    const int selectedId = channel < 0 ? monoBase : stereoBase + channel;

    outputBox.addItem ("Sortie principale (mixage, sorties "_u + String (master + 1) + "-" + String (master + 2) + ")", monoBase);

    if (numNames >= 2)
    {
        outputBox.addSectionHeading ("Sorties séparées"_u);
        for (int ch = 0; ch + 1 < numNames; ch += 2)
            if (ch != master)
                outputBox.addItem ("Sorties "_u + String (ch + 1) + "-" + String (ch + 2), stereoBase + ch);
    }

    if (outputBox.indexOfItemId (selectedId) < 0)
    {
        outputBox.addSeparator();
        outputBox.addItem ("Sorties "_u + String (channel + 1) + "-" + String (channel + 2)
                           + (channel == master ? " (principales)"_u : " (indisponibles : mixage principal)"_u), selectedId);
    }

    outputBox.setSelectedId (selectedId, dontSendNotification);
}

void TrackInspector::outputChosen()
{
    const int id = outputBox.getSelectedId();
    if (! track.isValid() || id <= 0)
        return;

    const int channel = id >= stereoBase ? id - stereoBase : -1;
    if (channel == (int) track.getProperty (IDs::outputChannel, -1))
        return;

    ctx.project.undo.beginNewTransaction ("Changer de sortie");
    track.setProperty (IDs::outputChannel, channel, &ctx.project.undo);   // le moteur active la paire au besoin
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
    if (! Platform::isMobile)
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

    if (inputBox.isVisible())
    {
        inputLabel.setBounds (r.removeFromTop (16));
        inputBox.setBounds (r.removeFromTop (30).withWidth (jmin (320, r.getWidth())));
        r.removeFromTop (10);
    }

    if (outputBox.isVisible())
    {
        outputLabel.setBounds (r.removeFromTop (16));
        outputBox.setBounds (r.removeFromTop (30).withWidth (jmin (320, r.getWidth())));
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
namespace
{
    // clavier de l'ordinateur (AZERTY) : caractère → demi-tons au-dessus du Do le plus grave affiché
    int semitoneForKey (juce_wchar c)
    {
        switch (c)
        {
            case 'q': return 0;   case 'z': return 1;   case 's': return 2;   case 'e': return 3;
            case 'd': return 4;   case 'f': return 5;   case 't': return 6;   case 'g': return 7;
            case 'y': return 8;   case 'h': return 9;   case 'u': return 10;  case 'j': return 11;
            case 'k': return 12;  case 'o': return 13;  case 'l': return 14;  case 'p': return 15;
            case 'm': return 16;
            default:  return -1;
        }
    }

    String noteName (int note)
    {
        static const char* names[] = { "Do", "Do#", "Ré", "Ré#", "Mi", "Fa", "Fa#", "Sol", "Sol#", "La", "La#", "Si" };
        return String::fromUTF8 (names[note % 12]) + String (note / 12 - 1);   // Do central (60) = Do4
    }

    bool isBlack (int note)   { return MidiMessage::isMidiNoteBlack (note); }
}

KeyboardPanel::KeyboardPanel (AppContext& c)
    : ctx (c), keyboard (c.engine.keyboardState, MidiKeyboardComponent::horizontalKeyboard)
{
    keyboard.setOctaveForMiddleC (4);
    keyboard.setKeyWidth (keyWidth);
    // pas de défilement interne : la plage affichée est réglée exactement par updateRange()
    keyboard.setScrollButtonsVisible (false);
    keyboard.setVelocity (0.8f, true);
    keyboard.setWantsKeyboardFocus (false);
    keyboard.clearKeyMappings();   // le clavier de l'ordinateur est géré ici (AZERTY)
    addAndMakeVisible (keyboard);

    octaveDown.onClick = [this] { setBaseOctave (baseOctave - 1); };
    octaveUp.onClick = [this] { setBaseOctave (baseOctave + 1); };
    octaveDown.setTooltip ("Une octave plus bas (touche W)");
    octaveUp.setTooltip ("Une octave plus haut (touche X)");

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
    releaseComputerKeys();
    ctx.edit.removeChangeListener (this);
}

void KeyboardPanel::setBaseOctave (int octave)
{
    octave = jlimit (0, 7, octave);
    if (octave == baseOctave)
        return;

    releaseComputerKeys();   // une note tenue ne doit pas rester bloquée à l'ancienne hauteur
    baseOctave = octave;
    updateRange();
    updateInfo();
}

void KeyboardPanel::updateRange()
{
    auto area = getLocalBounds().reduced (10, 6);
    area.removeFromTop (36);

    // autant de touches blanches que la largeur en contient, à partir du Do choisi
    const int whiteKeys = jmax (7, (int) (area.getWidth() / keyWidth));
    int last = lowestNote();
    for (int whites = 1; whites < whiteKeys && last < 127; )
        if (! isBlack (++last))
            ++whites;

    keyboard.setAvailableRange (lowestNote(), last);
    keyboard.setLowestVisibleKey (lowestNote());

    int used = 0;
    for (int n = lowestNote(); n <= last; ++n)
        used += isBlack (n) ? 0 : 1;

    keyboard.setBounds (area.withSizeKeepingCentre (jmin (area.getWidth(), (int) std::ceil (used * keyWidth)), area.getHeight()));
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
               + "   (à partir de "_u + noteName (lowestNote()) + ")";

    info.setText (text, dontSendNotification);
    octaveDown.setEnabled (baseOctave > 0);
    octaveUp.setEnabled (baseOctave < 7);
}

//==============================================================================
bool KeyboardPanel::handleKeyPress (const KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
        return false;

    const auto c = CharacterFunctions::toLowerCase (key.getTextCharacter());

    if (c == 'w') { setBaseOctave (baseOctave - 1); return true; }
    if (c == 'x') { setBaseOctave (baseOctave + 1); return true; }

    const int semitone = semitoneForKey (c);
    if (semitone < 0)
        return false;

    const int code = key.getKeyCode();
    if (heldKeys.count (code) == 0)   // la répétition automatique d'une touche tenue ne rejoue pas la note
    {
        const int note = jmin (127, lowestNote() + semitone);
        heldKeys[code] = note;
        ctx.engine.keyboardState.noteOn (1, note, 0.8f);
        startTimerHz (20);   // filet de sécurité : relâchement manqué (perte du focus…)
    }

    return true;
}

void KeyboardPanel::handleKeyStateChanged()
{
    for (auto it = heldKeys.begin(); it != heldKeys.end();)
    {
        if (KeyPress::isKeyCurrentlyDown (it->first))
        {
            ++it;
            continue;
        }

        ctx.engine.keyboardState.noteOff (1, it->second, 0.0f);
        it = heldKeys.erase (it);
    }

    if (heldKeys.empty())
        stopTimer();
}

void KeyboardPanel::releaseComputerKeys()
{
    for (auto& [code, note] : heldKeys)
        ctx.engine.keyboardState.noteOff (1, note, 0.0f);

    heldKeys.clear();
    stopTimer();
}

void KeyboardPanel::visibilityChanged()
{
    if (! isVisible())
        releaseComputerKeys();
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

    updateRange();
}
