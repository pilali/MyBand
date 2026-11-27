#pragma once

#include "AppContext.h"
#include "Utf8.h"
#include "Theme.h"

/** Navigateur de boucles (panneau de droite) : catégories, recherche, pré-écoute
    et glisser-déposer vers les pistes. */
class LoopBrowser : public juce::Component,
                    private juce::ListBoxModel,
                    private juce::ChangeListener
{
public:
    explicit LoopBrowser (AppContext&);
    ~LoopBrowser() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    AppContext& ctx;
    juce::Label title;
    juce::TextEditor search;
    juce::OwnedArray<juce::TextButton> categoryButtons;
    juce::Component categoryHolder;
    juce::ListBox list { "Boucles", this };
    juce::TextButton foldersButton { "Dossiers…"_u };
    juce::Label status;

    std::vector<LoopInfo> all, filtered;
    juce::String currentCategory;
    int previewRow = -1;

    void refresh();
    void applyFilter();
    void rebuildCategories();
    void showFoldersMenu();
    void togglePreview (int row);

    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>& rows) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
};
