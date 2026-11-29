#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

class ArrangeView;

/** En-tête de piste (icône d'instrument, nom, mute/solo, volume, vu-mètre). */
class TrackHeader : public juce::Component, private juce::ValueTree::Listener
{
public:
    TrackHeader (AppContext&, juce::ValueTree track);
    ~TrackHeader() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    void updateLevel();
    juce::ValueTree track;

private:
    AppContext& ctx;
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    IconButton monitorButton { "Écoute de l'entrée (attention à l'effet Larsen avec des haut-parleurs)"_u, Icons::mic(), Theme::record };
    IconButton armButton { "Armer pour l'enregistrement : toutes les pistes armées enregistrent ensemble"_u, Icons::record(), Theme::record };
    juce::Slider volume;
    float level = 0.0f;
    juce::Rectangle<int> iconArea, nameArea;

    void showMenu();
    void rename();
    void updateFromModel();
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { repaint(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { repaint(); }
};

/** Règle temporelle : parties du morceau, zone de cycle, numéros de mesures, tête de lecture. */
class TimelineRuler : public juce::Component
{
public:
    explicit TimelineRuler (ArrangeView&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    static constexpr int sectionStripHeight = 17, cycleTop = 19, cycleHeight = 11;

private:
    ArrangeView& owner;
    enum class DragMode { none, seek, cycleMove, cycleStart, cycleEnd, cycleNew } mode = DragMode::seek;
    void showSectionMenu (int index);
    double dragStartBeat = 0, origCycleStart = 0, origCycleEnd = 0;
};

/** La zone des régions. */
class TrackLanes : public juce::Component,
                   public juce::DragAndDropTarget,
                   public juce::FileDragAndDropTarget
{
public:
    explicit TrackLanes (ArrangeView&);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    ArrangeView& owner;

    enum class DragMode { none, move, resizeEnd, trimStart, rubber };
    DragMode dragMode = DragMode::none;
    juce::ValueTree dragRegion;
    double origStart = 0, origLength = 0, origOffset = 0;
    int dropIndicatorX = -1, dropIndicatorTrack = -1;

    juce::ValueTree regionAt (juce::Point<int>, DragMode& mode) const;
    void paintRegion (juce::Graphics&, const juce::ValueTree& region, juce::Rectangle<float> bounds, juce::Colour);
    void paintWaveform (juce::Graphics&, const juce::ValueTree& region, juce::Rectangle<float> area, juce::Colour);
    void paintMidiNotes (juce::Graphics&, const juce::ValueTree& region, juce::Rectangle<float> area, juce::Colour);
    void showRegionMenu (juce::ValueTree region);
    double maxAudioLength (const juce::ValueTree& region) const;
};

//==============================================================================
/** Vue « Pistes » complète, façon GarageBand. */
class ArrangeView : public juce::Component,
                    private juce::ValueTree::Listener,
                    private juce::ChangeListener,
                    private juce::ScrollBar::Listener,
                    private juce::Timer
{
public:
    explicit ArrangeView (AppContext&);
    ~ArrangeView() override;

    void resized() override;
    void paint (juce::Graphics&) override;

    AppContext& ctx;

    static constexpr int rulerHeight = 50, headerWidth = 264, trackHeight = 86;

    // Coordonnées
    float beatToX (double beat) const       { return (float) (beat * ctx.edit.pixelsPerBeat - scrollX); }
    double xToBeat (float x) const          { return (x + scrollX) / ctx.edit.pixelsPerBeat; }
    int trackIndexAtY (int yInLanes) const  { return (yInLanes + scrollY) / trackHeight; }
    int trackTopY (int index) const         { return index * trackHeight - scrollY; }
    double gridSize() const;

    void setZoom (double pixelsPerBeat, float anchorX);
    void scrollBy (double dx, double dy);
    void addTrackFromMenu();
    void dropLoop (const juce::File& file, double bpm, const juce::String& category, bool isMidi,
                   int trackIndex, double beat);
    void updateScrollBars();
    void repaintLanes() { lanes.repaint(); ruler.repaint(); }

    int numTracks() const                   { return ctx.project.getTracks().getNumChildren(); }

private:
    double scrollX = 0.0;
    int scrollY = 0;
    float lastPlayheadX = -1;

    TimelineRuler ruler;
    TrackLanes lanes;
    juce::Component headerHolder;
    juce::OwnedArray<TrackHeader> headers;
    IconButton addTrackButton { "Ajouter une piste", Icons::plus() };
    IconButton sectionsButton { "Parties du morceau : longueur, ajout, duplication, ordre"_u, Icons::plus() };
    juce::ScrollBar hScroll { false }, vScroll { true };

    void rebuildHeaders();
    void layoutHeaders();
    void timerCallback() override;
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;

    friend class TrackLanes;
    friend class TimelineRuler;
};
