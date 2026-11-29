#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

/** Panneau des parties du morceau (ouvert par le « + » au bout de la règle), façon GarageBand iOS :
    choisir la partie jouée ou toutes, régler la longueur de chacune, ajouter, dupliquer,
    supprimer, renommer, et réorganiser par glisser-déposer (poignée ≡). */
class SectionsPanel : public juce::Component,
                      private juce::ValueTree::Listener,
                      private juce::AsyncUpdater
{
public:
    explicit SectionsPanel (AppContext&);
    ~SectionsPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static void showFor (AppContext&, juce::Component& target);

    static constexpr int width = 380, rowHeight = 50, headerHeight = 40, footerHeight = 48;

private:
    struct Row;
    struct AllRow;

    AppContext& ctx;
    juce::Label title;
    std::unique_ptr<AllRow> allRow;
    juce::OwnedArray<Row> rows;
    juce::TextButton addButton { "+  Ajouter une partie" };
    juce::Viewport viewport;
    juce::Component rowHolder;

    // réorganisation
    int dragFrom = -1, dropIndex = -1;
    void dragRow (int index, int yInPanel);
    void endDrag();

    void rebuild();
    void updateSize();
    void handleAsyncUpdate() override;

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override   { triggerAsyncUpdate(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override                { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override         { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override                 { triggerAsyncUpdate(); }
    void valueTreeRedirected (juce::ValueTree&) override                                  { triggerAsyncUpdate(); }

    friend struct Row;
    friend struct AllRow;
};
