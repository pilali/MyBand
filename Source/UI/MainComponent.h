#pragma once

#include "AppContext.h"
#include "Theme.h"
#include "ControlBar.h"
#include "ArrangeView.h"
#include "PianoRoll.h"
#include "LoopBrowser.h"
#include "TrackInspector.h"
#include "DrummerEditor.h"

/** Fenêtre principale : barre de contrôle, vue des pistes, panneau inférieur
    (clavier / éditeur / réglages de piste) et navigateur de boucles. */
class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::ChangeListener,
                      private juce::ValueTree::Listener,
                      private juce::Timer
{
public:
    explicit MainComponent (AppContext&);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    /** Appelé à la fermeture : propose d'enregistrer. `onDone(true)` si on peut quitter. */
    void askToSaveIfNeeded (std::function<void (bool canContinue)> onDone);

    void newSong();
    void openSong();
    void openSongFile (const juce::File&);
    void saveSong (std::function<void (bool)> onDone = {});
    void saveSongAs (std::function<void (bool)> onDone = {});
    void exportMix();
    void importFile();

    std::function<void (const juce::String&)> onTitleChanged;

private:
    AppContext& ctx;
    ControlBar controlBar;
    ArrangeView arrange;
    PianoRoll pianoRoll;
    DrummerEditor drummerEditor;
    bool showingDrummer = false;
    LoopBrowser loopBrowser;
    TrackInspector inspector;
    KeyboardPanel keyboardPanel;
    juce::TooltipWindow tooltips { this, 600 };

    enum class Bottom { none, keyboard, editor, inspector };
    Bottom bottom = Bottom::none;
    bool loopsVisible = false;
    bool dirty = false;

    void setBottom (Bottom);
    void showSongMenu();
    void showSettingsMenu();
    static juce::File getSongsFolder();
    void showAudioSettings();
    void updateTitle();
    void addRecentFile (const juce::File&);
    juce::StringArray getRecentFiles() const;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void markDirty() { if (! dirty) { dirty = true; updateTitle(); } }
    // les notes et propriétés recalculées par le batteur virtuel ne sont pas des modifications de l'utilisateur
    static bool isGenerated (const juce::ValueTree& t, const juce::Identifier& p = {})
    {
        if (t.hasType (IDs::NOTE))
            return t.getParent().hasProperty (IDs::drummer);
        return t.hasType (IDs::REGION) && t.hasProperty (IDs::drummer)
                 && (p == IDs::offset || p == IDs::looped || p == IDs::contentLength || p == juce::Identifier());
    }

    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier& p) override { if (p != IDs::state && ! isGenerated (t, p)) markDirty(); }
    void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&) override        { if (! isGenerated (parent)) markDirty(); }
    void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int) override { if (! isGenerated (parent)) markDirty(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override              { markDirty(); }

    std::unique_ptr<juce::FileChooser> chooser;
};
