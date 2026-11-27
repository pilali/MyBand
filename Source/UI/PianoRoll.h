#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

/** Éditeur piano roll classique pour une région MIDI. */
class PianoRoll : public juce::Component,
                  private juce::ValueTree::Listener,
                  private juce::ScrollBar::Listener
{
public:
    explicit PianoRoll (AppContext&);
    ~PianoRoll() override;

    void setRegion (const juce::ValueTree& region);
    juce::ValueTree getRegion() const     { return region; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    AppContext& ctx;
    juce::ValueTree region;
    juce::Array<juce::ValueTree> selection;

    static constexpr int toolbarHeight = 36, keyWidth = 60, noteHeight = 14;
    double ppb = 80.0, scrollX = 0.0;
    int scrollY = 0;
    double grid = 0.25;

    IconButton pencilButton { "Crayon : cliquer pour créer des notes"_u, Icons::pencil() };
    juce::ComboBox gridBox;
    juce::TextButton quantizeButton { "Quantifier" };
    juce::Slider velocitySlider;
    juce::Label titleLabel, velocityLabel;
    juce::ScrollBar hScroll { false }, vScroll { true };

    enum class Drag { none, move, resize, rubber, keyboard };
    Drag drag = Drag::none;
    juce::Point<int> dragStart;
    juce::Rectangle<int> rubber;
    struct Orig { juce::ValueTree note; double start, length; int pitch; };
    std::vector<Orig> originals;
    int auditionNote = -1;

    juce::Rectangle<int> gridArea() const;
    double viewSpan() const;
    double toView (double noteStart) const;
    double fromView (double viewBeat) const;
    float beatToX (double viewBeat) const   { return (float) (gridArea().getX() + viewBeat * ppb - scrollX); }
    double xToBeat (float x) const          { return (x - gridArea().getX() + scrollX) / ppb; }
    int pitchToY (int pitch) const          { return gridArea().getY() + (127 - pitch) * noteHeight - scrollY; }
    int yToPitch (int y) const              { return juce::jlimit (0, 127, 127 - (y - gridArea().getY() + scrollY) / noteHeight); }
    juce::Rectangle<float> noteBounds (const juce::ValueTree& note) const;
    juce::ValueTree noteAt (juce::Point<int>, bool& onEdge) const;
    double snap (double b) const            { return ctx.edit.snap ? std::round (b / grid) * grid : b; }

    void selectOnly (const juce::ValueTree&);
    void deleteSelection();
    void quantize();
    void transposeSelection (int semitones);
    void ensureRegionCovers (double viewEnd);
    void startAudition (int pitch, int velocity);
    void stopAudition();
    void updateScrollBars();
    void updateVelocitySlider();
    void scrollToNotes();

    void scrollBarMoved (juce::ScrollBar*, double) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { repaint(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override               { repaint(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeParentChanged (juce::ValueTree&) override;
};
