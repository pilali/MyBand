#include "Theme.h"

using namespace juce;

Font Theme::font (float height, bool bold)
{
    return Font (FontOptions (height, bold ? Font::bold : Font::plain));
}

MyBandLookAndFeel::MyBandLookAndFeel()
{
    setColourScheme ({ Theme::panel, Theme::background, Theme::panelLight, Theme::grid,
                       Theme::text, Theme::accent, Colours::black, Theme::panelLight, Theme::text });

    setColour (ResizableWindow::backgroundColourId, Theme::background);
    setColour (TextButton::buttonColourId, Theme::panelLight);
    setColour (TextButton::buttonOnColourId, Theme::accent);
    setColour (TextButton::textColourOffId, Theme::text);
    setColour (TextButton::textColourOnId, Colours::black);
    setColour (ComboBox::backgroundColourId, Theme::panelLight);
    setColour (ComboBox::outlineColourId, Colours::transparentBlack);
    setColour (ComboBox::arrowColourId, Theme::textDim);
    setColour (PopupMenu::backgroundColourId, Theme::panel);
    setColour (PopupMenu::highlightedBackgroundColourId, Theme::accent);
    setColour (PopupMenu::highlightedTextColourId, Colours::black);
    setColour (Slider::thumbColourId, Colours::white);
    setColour (Slider::trackColourId, Theme::accent);
    setColour (Slider::backgroundColourId, Theme::grid);
    setColour (Slider::rotarySliderFillColourId, Theme::accent);
    setColour (Slider::rotarySliderOutlineColourId, Theme::grid);
    setColour (Label::textColourId, Theme::text);
    setColour (TextEditor::backgroundColourId, Theme::lcd);
    setColour (TextEditor::outlineColourId, Theme::grid);
    setColour (TextEditor::focusedOutlineColourId, Theme::accent);
    setColour (ListBox::backgroundColourId, Theme::panel);
    setColour (ScrollBar::thumbColourId, Theme::gridBar);
    setColour (ToggleButton::tickColourId, Theme::accent);
    setColour (MidiKeyboardComponent::keyDownOverlayColourId, Theme::accent.withAlpha (0.8f));
    setColour (MidiKeyboardComponent::mouseOverKeyOverlayColourId, Theme::accent.withAlpha (0.3f));
}

void MyBandLookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour& bg, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    auto c = b.getToggleState() ? b.findColour (TextButton::buttonOnColourId) : bg;
    if (down)      c = c.brighter (0.2f);
    else if (over) c = c.brighter (0.08f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 6.0f);
}

Font MyBandLookAndFeel::getTextButtonFont (TextButton&, int h)
{
    return Theme::font (jmin (15.0f, h * 0.5f), true);
}

Font MyBandLookAndFeel::getPopupMenuFont()          { return Theme::font (15.0f); }
Font MyBandLookAndFeel::getComboBoxFont (ComboBox&) { return Theme::font (14.0f); }
Font MyBandLookAndFeel::getLabelFont (Label& l)     { return l.getFont(); }

void MyBandLookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                          Slider::SliderStyle style, Slider& s)
{
    if (style != Slider::LinearHorizontal && style != Slider::LinearVertical)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, 0, 0, style, s);
        return;
    }

    const bool horiz = style == Slider::LinearHorizontal;
    auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    const float thick = 4.0f;
    auto track = horiz ? r.withSizeKeepingCentre (r.getWidth(), thick) : r.withSizeKeepingCentre (thick, r.getHeight());

    g.setColour (s.findColour (Slider::backgroundColourId));
    g.fillRoundedRectangle (track, thick / 2);

    auto filled = horiz ? track.withRight (pos) : track.withTop (pos);
    g.setColour (s.findColour (Slider::trackColourId));
    g.fillRoundedRectangle (filled, thick / 2);

    const float knob = jmin (16.0f, horiz ? (float) h : (float) w);
    auto thumb = horiz ? Rectangle<float> (knob, knob).withCentre ({ pos, r.getCentreY() })
                       : Rectangle<float> (knob, knob).withCentre ({ r.getCentreX(), pos });
    g.setColour (Colours::black.withAlpha (0.3f));
    g.fillEllipse (thumb.translated (0, 1));
    g.setColour (s.findColour (Slider::thumbColourId));
    g.fillEllipse (thumb);
}

void MyBandLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos,
                                          float startAngle, float endAngle, Slider& s)
{
    auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float size = jmin (r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre (size, size);
    const float angle = startAngle + pos * (endAngle - startAngle);

    g.setColour (Theme::panelLight);
    g.fillEllipse (r);

    Path arc;
    const bool bipolar = s.getMinimum() < 0 && s.getMaximum() > 0;
    const float from = bipolar ? (startAngle + endAngle) / 2 : startAngle;
    arc.addCentredArc (r.getCentreX(), r.getCentreY(), size / 2 - 2, size / 2 - 2, 0, jmin (from, angle), jmax (from, angle), true);
    g.setColour (s.findColour (Slider::rotarySliderFillColourId));
    g.strokePath (arc, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));

    Path needle;
    needle.addRoundedRectangle (-1.5f, -size / 2 + 4, 3.0f, size / 2 - 6, 1.5f);
    g.setColour (Colours::white);
    g.fillPath (needle, AffineTransform::rotation (angle).translated (r.getCentreX(), r.getCentreY()));
}

//==============================================================================
namespace Icons
{
    Path play()
    {
        Path p;
        p.addTriangle (0, 0, 0, 10, 8.66f, 5);
        return p;
    }

    Path stop()
    {
        Path p;
        p.addRoundedRectangle (0, 0, 10, 10, 1.5f);
        return p;
    }

    Path record()
    {
        Path p;
        p.addEllipse (0, 0, 10, 10);
        return p;
    }

    Path toStart()
    {
        Path p;
        p.addRectangle (0, 0, 1.6f, 10);
        p.addTriangle (10, 0, 10, 10, 2, 5);
        return p;
    }

    Path cycle()
    {
        Path p;
        p.addCentredArc (5, 5, 4.2f, 4.2f, 0, 0.3f, MathConstants<float>::pi - 0.3f, true);
        p.addCentredArc (5, 5, 4.2f, 4.2f, 0, MathConstants<float>::pi + 0.3f, MathConstants<float>::twoPi - 0.3f, true);
        Path stroked;
        PathStrokeType (1.3f).createStrokedPath (stroked, p);
        stroked.addTriangle (3.0f, 7.3f, 6.0f, 9.3f, 3.0f, 10.8f);
        stroked.addTriangle (7.0f, 2.7f, 4.0f, 0.7f, 7.0f, -0.8f);
        return stroked;
    }

    Path metronome()
    {
        Path p;
        p.startNewSubPath (2, 10);
        p.lineTo (3.6f, 0);
        p.lineTo (6.4f, 0);
        p.lineTo (8, 10);
        p.closeSubPath();
        Path stroked;
        PathStrokeType (1.1f).createStrokedPath (stroked, p);
        stroked.addRectangle (1.5f, 8.8f, 7, 1.2f);
        Path arm;
        arm.addRectangle (-0.5f, -6.0f, 1.0f, 7.0f);
        stroked.addPath (arm, AffineTransform::rotation (0.5f).translated (5, 7));
        return stroked;
    }

    Path loops()
    {
        // une « boucle » façon GarageBand : un tuyau qui se referme
        Path p;
        p.addCentredArc (3.5f, 5, 3, 3, 0, 0, MathConstants<float>::twoPi * 0.75f, true);
        p.startNewSubPath (3.5f, 2);
        p.lineTo (6.5f, 2);
        p.addCentredArc (6.5f, 5, 3, 3, 0, 0, MathConstants<float>::pi, false);
        p.lineTo (3.5f, 8);
        Path stroked;
        PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded).createStrokedPath (stroked, p);
        return stroked;
    }

    Path keyboard()
    {
        Path p;
        for (int i = 0; i < 5; ++i)
            p.addRoundedRectangle (i * 2.0f, 0, 1.6f, 10, 0.3f);
        Path k;
        for (int i : { 0, 1, 3 })
            k.addRectangle (i * 2.0f + 1.1f, 0, 1.2f, 6);
        p.addPath (k);
        p.setUsingNonZeroWinding (false);
        return p;
    }

    Path pianoRoll()
    {
        Path p;
        p.addRoundedRectangle (0, 1, 4, 1.6f, 0.4f);
        p.addRoundedRectangle (3, 4, 5, 1.6f, 0.4f);
        p.addRoundedRectangle (5, 7, 5, 1.6f, 0.4f);
        p.addRoundedRectangle (1, 7, 2.5f, 1.6f, 0.4f);
        p.addRectangle (0, 10, 10, 0.01f);
        p.addRectangle (0, 0, 0.01f, 0.01f);
        return p;
    }

    Path settings()
    {
        Path p;
        const float c = 5.0f;
        for (int i = 0; i < 8; ++i)
        {
            Path tooth;
            tooth.addRoundedRectangle (-1.1f, -5.0f, 2.2f, 2.5f, 0.5f);
            p.addPath (tooth, AffineTransform::rotation (i * MathConstants<float>::pi / 4).translated (c, c));
        }
        p.addEllipse (c - 3.4f, c - 3.4f, 6.8f, 6.8f);
        Path hole;
        hole.addEllipse (c - 1.4f, c - 1.4f, 2.8f, 2.8f);
        p.addPath (hole);
        p.setUsingNonZeroWinding (false);
        return p;
    }

    Path plus()
    {
        Path p;
        p.addRoundedRectangle (4.2f, 0, 1.6f, 10, 0.8f);
        p.addRoundedRectangle (0, 4.2f, 10, 1.6f, 0.8f);
        return p;
    }

    Path undo()
    {
        Path p;
        p.addCentredArc (5.5f, 6, 4, 3.5f, 0, -MathConstants<float>::halfPi, MathConstants<float>::pi * 0.75f, true);
        Path s;
        PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded).createStrokedPath (s, p);
        s.addTriangle (0, 2.5f, 4, 0, 4, 5);
        return s;
    }

    Path redo()
    {
        auto p = undo();
        p.applyTransform (AffineTransform::scale (-1, 1).translated (10, 0));
        return p;
    }

    Path tracks()
    {
        Path p;
        p.addRoundedRectangle (0, 0, 10, 2.5f, 0.6f);
        p.addRoundedRectangle (0, 3.75f, 7, 2.5f, 0.6f);
        p.addRoundedRectangle (0, 7.5f, 9, 2.5f, 0.6f);
        return p;
    }

    Path waveform()
    {
        Path p;
        const float h[] = { 2, 5, 8, 4, 9, 6, 3, 7, 4, 2 };
        for (int i = 0; i < 10; ++i)
            p.addRoundedRectangle (i * 1.0f + 0.15f, 5 - h[i] / 2, 0.7f, h[i], 0.3f);
        return p;
    }

    Path drums()
    {
        Path p;
        p.addEllipse (0.5f, 1, 9, 3);
        p.startNewSubPath (0.5f, 2.5f);
        p.lineTo (0.5f, 7.5f);
        p.addCentredArc (5, 7.5f, 4.5f, 1.5f, 0, -MathConstants<float>::halfPi, MathConstants<float>::halfPi, false);
        p.lineTo (9.5f, 2.5f);
        Path s;
        PathStrokeType (1.1f).createStrokedPath (s, p);
        s.addRectangle (-0.5f, -0.5f, 0.01f, 0.01f);
        Path stick;
        stick.addRoundedRectangle (-0.4f, -4, 0.8f, 5, 0.4f);
        s.addPath (stick, AffineTransform::rotation (-0.6f).translated (3, 1));
        s.addPath (stick, AffineTransform::rotation (0.6f).translated (7, 1));
        return s;
    }

    Path mic()
    {
        Path p;
        p.addRoundedRectangle (3, 0, 4, 6.5f, 2);
        Path arc;
        arc.addCentredArc (5, 4.5f, 3.6f, 3.4f, 0, MathConstants<float>::halfPi, MathConstants<float>::pi * 1.5f, true);
        Path s;
        PathStrokeType (1.0f).createStrokedPath (s, arc);
        p.addPath (s);
        p.addRectangle (4.5f, 8, 1, 1.5f);
        p.addRoundedRectangle (2.5f, 9.4f, 5, 0.8f, 0.4f);
        return p;
    }

    Path sliders()
    {
        Path p;
        for (int i = 0; i < 3; ++i)
            p.addRectangle (1.5f + i * 3.5f, 0, 0.8f, 10);
        p.addRoundedRectangle (0.4f, 6, 3, 1.8f, 0.6f);
        p.addRoundedRectangle (3.9f, 2, 3, 1.8f, 0.6f);
        p.addRoundedRectangle (7.4f, 5, 3, 1.8f, 0.6f);
        return p;
    }

    Path pencil()
    {
        Path p;
        p.startNewSubPath (0, 10);
        p.lineTo (1, 7);
        p.lineTo (7.5f, 0.5f);
        p.lineTo (9.5f, 2.5f);
        p.lineTo (3, 9);
        p.closeSubPath();
        return p;
    }

    Path magnet()
    {
        Path p;
        p.addCentredArc (5, 4.5f, 3.5f, 3.5f, 0, -MathConstants<float>::halfPi, MathConstants<float>::halfPi, true);
        Path u;
        u.startNewSubPath (1.5f, 0);
        u.lineTo (1.5f, 4.5f);
        u.addCentredArc (5, 4.5f, 3.5f, 3.5f, 0, -MathConstants<float>::halfPi, MathConstants<float>::halfPi, false);
        u.lineTo (8.5f, 0);
        Path s;
        PathStrokeType (2.2f).createStrokedPath (s, u);
        s.addRectangle (0, 0, 3, 1.5f);
        s.addRectangle (7, 0, 3, 1.5f);
        return s;
    }

    Path speaker()
    {
        Path p;
        p.startNewSubPath (0, 3.5f);
        p.lineTo (2.5f, 3.5f);
        p.lineTo (5.5f, 0.5f);
        p.lineTo (5.5f, 9.5f);
        p.lineTo (2.5f, 6.5f);
        p.lineTo (0, 6.5f);
        p.closeSubPath();
        Path arc;
        arc.addCentredArc (5.5f, 5, 3, 3, 0, 0.6f, MathConstants<float>::pi - 0.6f, true);
        Path s;
        PathStrokeType (1.0f).createStrokedPath (s, arc);
        p.addPath (s);
        return p;
    }
}

//==============================================================================
IconButton::IconButton (const String& name, Path p, Colour on)
    : Button (name), icon (std::move (p)), onColour (on)
{
    setTooltip (name);
}

void IconButton::paintButton (Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);

    if (getToggleState())
    {
        g.setColour (onColour.withAlpha (0.22f));
        g.fillRoundedRectangle (r, 7.0f);
    }
    else if (over || down)
    {
        g.setColour (Colours::white.withAlpha (down ? 0.15f : 0.07f));
        g.fillRoundedRectangle (r, 7.0f);
    }

    auto iconArea = r.reduced (r.getHeight() * 0.27f);
    auto c = getToggleState() ? onColour : iconColour;
    if (! isEnabled())
        c = c.withAlpha (0.35f);

    g.setColour (c);
    g.fillPath (icon, icon.getTransformToScaleToFit (iconArea, true));
}
