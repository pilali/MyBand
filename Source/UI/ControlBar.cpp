#include "ControlBar.h"
#include "Utf8.h"

using namespace juce;

namespace
{
    const StringArray keyNames { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const StringArray keyNamesFr { "Do", "Do#", "Ré"_u, "Mib", "Mi", "Fa", "Fa#", "Sol", "Lab", "La", "Sib", "Si" };
}

LcdDisplay::LcdDisplay (AppContext& c) : ctx (c)
{
    startTimerHz (25);
    setMouseCursor (MouseCursor::PointingHandCursor);
}

void LcdDisplay::resized()
{
    auto r = getLocalBounds().reduced (6, 4);
    const int w = r.getWidth();
    posArea = r.removeFromLeft ((int) (w * 0.40f));
    tempoArea = r.removeFromLeft ((int) (w * 0.22f));
    sigArea = r.removeFromLeft ((int) (w * 0.18f));
    keyArea = r;
}

void LcdDisplay::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::lcd);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (Colours::white.withAlpha (0.06f));
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

    const double beat = ctx.engine.getPositionBeats();
    const double bpb = ctx.beatsPerBar();
    const int bar = (int) std::floor (beat / bpb) + 1;
    const int beatInBar = (int) std::floor (std::fmod (beat, bpb)) + 1;

    auto drawField = [&] (Rectangle<int> area, const String& value, const String& caption, float size)
    {
        auto a = area;
        g.setColour (Theme::lcdText);
        g.setFont (Theme::font (size, true));
        g.drawText (value, a.removeFromTop ((int) (a.getHeight() * 0.68f)), Justification::centredBottom);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (10.0f));
        g.drawText (caption, a, Justification::centredTop);
    };

    drawField (posArea, String (bar) + "  " + String (beatInBar), "MESURE   TEMPS", 22.0f);
    drawField (tempoArea, String (roundToInt (ctx.project.getTempo())), "TEMPO", 18.0f);
    drawField (sigArea, String (ctx.project.getNumerator()) + "/" + String (ctx.project.getDenominator()), "SIGNATURE", 18.0f);

    const auto key = ctx.project.state[IDs::key].toString();
    const int idx = jmax (0, keyNames.indexOf (key));
    drawField (keyArea, keyNamesFr[idx], "TONALITÉ"_u, 18.0f);

    g.setColour (Colours::white.withAlpha (0.08f));
    for (auto a : { tempoArea, sigArea, keyArea })
        g.fillRect (a.getX(), a.getY() + 6, 1, a.getHeight() - 12);
}

void LcdDisplay::mouseDown (const MouseEvent& e)
{
    draggingTempo = tempoArea.contains (e.getPosition());
    dragStartTempo = ctx.project.getTempo();

    if (draggingTempo)
        ctx.project.undo.beginNewTransaction ("Tempo");
}

void LcdDisplay::mouseDrag (const MouseEvent& e)
{
    if (draggingTempo)
        ctx.project.setTempo (std::round (dragStartTempo - e.getDistanceFromDragStartY() * 0.5));
}

void LcdDisplay::mouseUp (const MouseEvent& e)
{
    if (draggingTempo || e.mouseWasDraggedSinceMouseDown())
        return;

    if (sigArea.contains (e.getPosition()))
    {
        PopupMenu m;
        const std::pair<int, int> sigs[] = { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 12, 8 } };
        for (int i = 0; i < 7; ++i)
            m.addItem (i + 1, String (sigs[i].first) + "/" + String (sigs[i].second), true,
                       ctx.project.getNumerator() == sigs[i].first && ctx.project.getDenominator() == sigs[i].second);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [this, sigs] (int r)
        {
            if (r <= 0) return;
            ctx.project.undo.beginNewTransaction ("Signature");
            ctx.project.state.setProperty (IDs::numerator, sigs[r - 1].first, &ctx.project.undo);
            ctx.project.state.setProperty (IDs::denominator, sigs[r - 1].second, &ctx.project.undo);
        });
    }
    else if (keyArea.contains (e.getPosition()))
    {
        PopupMenu m;
        for (int i = 0; i < 12; ++i)
            m.addItem (i + 1, keyNamesFr[i] + " (" + keyNames[i] + ")", true, ctx.project.state[IDs::key].toString() == keyNames[i]);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [this] (int r)
        {
            if (r > 0)
                ctx.project.state.setProperty (IDs::key, keyNames[r - 1], &ctx.project.undo);
        });
    }
}

void LcdDisplay::mouseDoubleClick (const MouseEvent& e)
{
    if (! tempoArea.contains (e.getPosition()))
        return;

    auto* w = new AlertWindow ("Tempo", "Nouveau tempo (BPM) :", MessageBoxIconType::NoIcon);
    w->addTextEditor ("bpm", String (ctx.project.getTempo(), 1));
    w->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
    w->addButton ("Annuler", 0, KeyPress (KeyPress::escapeKey));
    w->enterModalState (true, ModalCallbackFunction::create ([this, w] (int r)
    {
        if (r == 1)
        {
            const double v = w->getTextEditorContents ("bpm").getDoubleValue();
            if (v > 0)
            {
                ctx.project.undo.beginNewTransaction ("Tempo");
                ctx.project.setTempo (v);
            }
        }
    }), true);
}

//==============================================================================
ControlBar::ControlBar (AppContext& c) : ctx (c), lcd (c)
{
    for (auto* b : { &undoButton, &redoButton, &toStartButton, &playButton, &recordButton, &metronomeButton,
                     &cycleButton, &keyboardButton, &editorButton, &inspectorButton, &loopsButton, &settingsButton })
        addAndMakeVisible (b);

    addAndMakeVisible (songButton);
    addAndMakeVisible (lcd);

    songButton.onClick = [this] { if (onSongMenu) onSongMenu(); };
    undoButton.onClick = [this] { ctx.project.undo.undo(); };
    redoButton.onClick = [this] { ctx.project.undo.redo(); };
    toStartButton.onClick = [this] { ctx.engine.returnToStart(); };
    playButton.onClick = [this] { ctx.engine.togglePlay(); };
    recordButton.onClick = [this] { ctx.engine.toggleRecord(); };

    metronomeButton.onClick = [this]
    {
        ctx.project.state.setProperty (IDs::metronome, ! (bool) ctx.project.state[IDs::metronome], nullptr);
    };

    cycleButton.onClick = [this]
    {
        ctx.project.state.setProperty (IDs::cycleEnabled, ! (bool) ctx.project.state[IDs::cycleEnabled], &ctx.project.undo);
    };

    keyboardButton.onClick  = [this] { if (onToggleKeyboard) onToggleKeyboard(); };
    editorButton.onClick    = [this] { if (onToggleEditor) onToggleEditor(); };
    inspectorButton.onClick = [this] { if (onToggleInspector) onToggleInspector(); };
    loopsButton.onClick     = [this] { if (onToggleLoops) onToggleLoops(); };
    settingsButton.onClick  = [this] { if (onSettings) onSettings(); };

    masterVolume.setSliderStyle (Slider::LinearHorizontal);
    masterVolume.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    masterVolume.setRange (0.0, 1.2);
    masterVolume.setTooltip ("Volume général"_u);
    masterVolume.setColour (Slider::trackColourId, Colours::white.withAlpha (0.8f));
    masterVolume.onDragStart = [this] { ctx.project.undo.beginNewTransaction ("Volume général"_u); };
    masterVolume.onValueChange = [this]
    {
        ctx.project.state.setProperty (IDs::masterVolume, masterVolume.getValue(), &ctx.project.undo);
    };
    addAndMakeVisible (masterVolume);

    startTimerHz (15);
}

void ControlBar::timerCallback()
{
    const bool playing = ctx.engine.isPlaying();
    playButton.setIcon (playing ? Icons::stop() : Icons::play());
    playButton.setToggleState (playing, dontSendNotification);
    recordButton.setToggleState (ctx.engine.isRecording(), dontSendNotification);
    recordButton.setIconColour (ctx.engine.isRecording() ? Theme::record : Theme::record.withAlpha (0.85f));
    metronomeButton.setToggleState (ctx.project.state[IDs::metronome], dontSendNotification);
    cycleButton.setToggleState (ctx.project.state[IDs::cycleEnabled], dontSendNotification);
    undoButton.setEnabled (ctx.project.undo.canUndo());
    redoButton.setEnabled (ctx.project.undo.canRedo());

    if (isLoopsVisible)     loopsButton.setToggleState (isLoopsVisible(), dontSendNotification);
    if (isKeyboardVisible)  keyboardButton.setToggleState (isKeyboardVisible(), dontSendNotification);
    if (isEditorVisible)    editorButton.setToggleState (isEditorVisible(), dontSendNotification);
    if (isInspectorVisible) inspectorButton.setToggleState (isInspectorVisible(), dontSendNotification);

    if (! masterVolume.isMouseButtonDown())
        masterVolume.setValue (ctx.project.state.getProperty (IDs::masterVolume, 0.8), dontSendNotification);
}

void ControlBar::paint (Graphics& g)
{
    g.setGradientFill (ColourGradient (Theme::toolbarTop, 0, 0, Theme::toolbarBot, 0, (float) getHeight(), false));
    g.fillAll();
    g.setColour (Colours::black);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void ControlBar::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    const int b = r.getHeight();

    songButton.setBounds (r.removeFromLeft (96).reduced (0, 4));
    r.removeFromLeft (6);
    undoButton.setBounds (r.removeFromLeft (b));
    redoButton.setBounds (r.removeFromLeft (b));
    r.removeFromLeft (6);
    keyboardButton.setBounds (r.removeFromLeft (b));
    editorButton.setBounds (r.removeFromLeft (b));
    inspectorButton.setBounds (r.removeFromLeft (b));

    settingsButton.setBounds (r.removeFromRight (b));
    loopsButton.setBounds (r.removeFromRight (b));
    r.removeFromRight (6);
    cycleButton.setBounds (r.removeFromRight (b));
    metronomeButton.setBounds (r.removeFromRight (b));
    r.removeFromRight (4);
    masterVolume.setBounds (r.removeFromRight (jmin (120, r.getWidth() / 6)).reduced (0, 8));

    // transport + LCD centrés
    const int lcdWidth = jmin (340, r.getWidth() - 3 * b - 20);
    const int total = 3 * b + 10 + lcdWidth;
    auto centre = r.withSizeKeepingCentre (jmax (0, total), r.getHeight());
    toStartButton.setBounds (centre.removeFromLeft (b));
    playButton.setBounds (centre.removeFromLeft (b));
    recordButton.setBounds (centre.removeFromLeft (b));
    centre.removeFromLeft (10);
    lcd.setBounds (centre);
}
