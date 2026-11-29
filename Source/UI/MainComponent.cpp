#include "MainComponent.h"
#include "Platform.h"
#include "Utf8.h"

using namespace juce;

namespace
{
    const String songExtension = ".myband";

    /** Réglages audio : choix du périphérique (ASIO, WASAPI…), puis latence et sa correction. */
    class AudioSettingsPanel : public Component,
                               private Timer
    {
    public:
        explicit AudioSettingsPanel (AppContext& c)
            // entrées : toutes celles de l'interface peuvent servir (choix par piste) ; sortie : une paire stéréo
            // entrées et sorties : toutes celles de l'interface peuvent servir (choix par piste)
            : ctx (c), selector (c.deviceManager, 0, AudioEngine::maxInputChannels, 0, AudioEngine::maxOutputChannels,
                                 true, false, true, false)
        {
            addAndMakeVisible (selector);

            masterLabel.setText ("Sortie principale (mixage)", dontSendNotification);
            addAndMakeVisible (masterLabel);
            masterBox.setTooltip ("Paire de sorties de l'interface qui reçoit le mixage, le métronome et la pré-écoute"_u);
            masterBox.onChange = [this]
            {
                const int ch = masterBox.getSelectedId() - 1;
                if (ch < 0 || ch == ctx.engine.getMasterOutput())
                    return;
                ctx.engine.setMasterOutput (ch);
                ctx.properties.getUserSettings()->setValue ("masterOutput", ch);
            };
            addAndMakeVisible (masterBox);

            latencyLabel.setColour (Label::textColourId, Theme::textDim);
            addAndMakeVisible (latencyLabel);

            correctionLabel.setText ("Correction de la latence d'enregistrement", dontSendNotification);
            addAndMakeVisible (correctionLabel);

            correction.setSliderStyle (Slider::LinearHorizontal);
            correction.setTextBoxStyle (Slider::TextBoxRight, false, 80, 22);
            correction.setRange (-100.0, 100.0, 0.1);
            correction.setTextValueSuffix (" ms");
            correction.setDoubleClickReturnValue (true, 0.0);
            correction.setValue (ctx.engine.getLatencyCorrectionMs(), dontSendNotification);
            correction.setTooltip ("Ajoutée à la latence annoncée par le pilote. Augmentez-la si les prises "
                                   "arrivent en retard sur le tempo, diminuez-la si elles sont en avance."_u);
            correction.onValueChange = [this]
            {
                ctx.engine.setLatencyCorrectionMs (correction.getValue());
                ctx.properties.getUserSettings()->setValue ("latencyCorrectionMs", correction.getValue());
                updateLatency();
            };
            addAndMakeVisible (correction);

            updateLatency();
            startTimer (500);   // le périphérique peut changer depuis le sélecteur ou le panneau du pilote
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto bottom = r.removeFromBottom (110);
            selector.setBounds (r);

            auto masterRow = bottom.removeFromTop (30);
            masterLabel.setBounds (masterRow.removeFromLeft (220));
            masterBox.setBounds (masterRow.withWidth (jmin (260, masterRow.getWidth())).reduced (0, 2));
            latencyLabel.setBounds (bottom.removeFromTop (24));
            correctionLabel.setBounds (bottom.removeFromTop (24));
            correction.setBounds (bottom.removeFromTop (26));
        }

    private:
        AppContext& ctx;
        AudioDeviceSelectorComponent selector;
        Label latencyLabel, correctionLabel, masterLabel;
        Slider correction;
        ComboBox masterBox;
        String listedDevice;
        int listedOutputs = -1;

        void timerCallback() override { updateLatency(); }

        /** Liste des paires de sortie, refaite seulement quand le périphérique change. */
        void updateMasterBox (AudioIODevice* device)
        {
            const auto names = device != nullptr ? device->getOutputChannelNames() : StringArray();
            const auto name = device != nullptr ? device->getName() : String();

            if (name == listedDevice && names.size() == listedOutputs)
                return;

            listedDevice = name;
            listedOutputs = names.size();
            masterBox.clear (dontSendNotification);

            const int n = jmin (names.size(), AudioEngine::maxOutputChannels);
            for (int ch = 0; ch + 1 < n; ch += 2)
                masterBox.addItem ("Sorties "_u + String (ch + 1) + "-" + String (ch + 2), ch + 1);
            if (n == 1)
                masterBox.addItem ("Sortie 1 (mono)", 1);

            const int current = ctx.engine.getMasterOutput();
            if (masterBox.indexOfItemId (current + 1) < 0 && n > 0)
                masterBox.addItem ("Sorties "_u + String (current + 1) + "-" + String (current + 2) + " (indisponibles)"_u, current + 1);

            masterBox.setSelectedId (current + 1, dontSendNotification);
        }

        void updateLatency()
        {
            auto* device = ctx.deviceManager.getCurrentAudioDevice();
            updateMasterBox (device);

            if (device == nullptr || device->getCurrentSampleRate() <= 0)
            {
                latencyLabel.setText ("Aucun périphérique audio actif."_u, dontSendNotification);
                return;
            }

            const double sr = device->getCurrentSampleRate();
            auto ms = [sr] (int64 samples) { return String ((double) samples * 1000.0 / sr, 1) + " ms"; };

            latencyLabel.setText ("Latence du pilote : entrée "_u + ms (ctx.engine.getInputLatency())
                                    + ", sortie " + ms (ctx.engine.getOutputLatency())
                                    + "  —  compensation des prises : "_u + ms (ctx.engine.getAudioRecordingOffset()),
                                  dontSendNotification);
        }
    };

    /** Export du mixage sur un thread de travail avec barre de progression. */
    class ExportJob : public ThreadWithProgressWindow
    {
    public:
        static inline ScopedMessageBox shareBox;   // garde ouverte la feuille de partage (mobile)

        ExportJob (AudioEngine& e, const File& f, int bits)
            : ThreadWithProgressWindow ("Export du mixage…"_u, true, true), engine (e), file (f), bitDepth (bits)
        {
            setStatusMessage ("Rendu de " + file.getFileName());
        }

        void run() override
        {
            ok = engine.renderToFile (file, bitDepth, [this] (double p)
            {
                setProgress (p);
                return ! threadShouldExit();
            }, error);
        }

        void threadComplete (bool) override
        {
            engine.endOfflineRender();

            if (ok && Platform::isMobile)
            {
                // le fichier est dans le dossier privé de l'application : on propose de l'envoyer ailleurs
                AlertWindow::showAsync (MessageBoxOptions()
                                            .withIconType (MessageBoxIconType::InfoIcon)
                                            .withTitle ("Export terminé"_u)
                                            .withMessage ("Le mixage « "_u + file.getFileName() + " » est prêt."_u)
                                            .withButton ("Partager…"_u)
                                            .withButton ("OK"),
                                        [f = file] (int r)
                                        {
                                            if (r == 1)
                                                shareBox = ContentSharer::shareFilesScoped ({ URL (f) }, [] (bool, const String&) {});
                                        });
            }
            else if (ok)
            {
                AlertWindow::showAsync (MessageBoxOptions()
                                            .withIconType (MessageBoxIconType::InfoIcon)
                                            .withTitle ("Export terminé"_u)
                                            .withMessage ("Le mixage a été exporté :\n"_u + file.getFullPathName())
                                            .withButton ("Afficher dans le Finder")
                                            .withButton ("OK"),
                                        [f = file] (int r) { if (r == 1) f.revealToUser(); });
            }
            else
            {
                AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Export", error);
            }

            delete this;
        }

    private:
        AudioEngine& engine;
        File file;
        int bitDepth;
        bool ok = false;
        String error;
    };
}

MainComponent::MainComponent (AppContext& c)
    : ctx (c), controlBar (c), arrange (c), pianoRoll (c), drummerEditor (c), loopBrowser (c), inspector (c), keyboardPanel (c)
{
    addAndMakeVisible (controlBar);
    addAndMakeVisible (arrange);
    addChildComponent (pianoRoll);
    addChildComponent (drummerEditor);
    addChildComponent (loopBrowser);
    addChildComponent (inspector);
    addChildComponent (keyboardPanel);

    controlBar.onSongMenu = [this] { showSongMenu(); };
    controlBar.onSettings = [this] { showSettingsMenu(); };
    controlBar.onToggleLoops = [this] { loopsVisible = ! loopsVisible; resized(); };
    controlBar.onToggleKeyboard = [this] { setBottom (bottom == Bottom::keyboard ? Bottom::none : Bottom::keyboard); };
    controlBar.onToggleEditor = [this] { setBottom (bottom == Bottom::editor ? Bottom::none : Bottom::editor); };
    controlBar.onToggleInspector = [this] { setBottom (bottom == Bottom::inspector ? Bottom::none : Bottom::inspector); };
    controlBar.isLoopsVisible = [this] { return loopsVisible; };
    controlBar.isKeyboardVisible = [this] { return bottom == Bottom::keyboard; };
    controlBar.isEditorVisible = [this] { return bottom == Bottom::editor; };
    controlBar.isInspectorVisible = [this] { return bottom == Bottom::inspector; };

    ctx.openEditor = [this] (const ValueTree& region)
    {
        if (region.isValid() && ! region.hasProperty (IDs::file))
        {
            showingDrummer = DrummerManager::isDrummerRegion (region);
            if (showingDrummer) drummerEditor.setRegion (region);
            else                pianoRoll.setRegion (region);
            setBottom (Bottom::editor);
        }
    };

    ctx.showTrackInspector = [this] { setBottom (Bottom::inspector); };

    ctx.engine.onError = [] (const String& msg)
    {
        MessageManager::callAsync ([msg]
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "MyBand", msg);
        });
    };

    ctx.edit.addChangeListener (this);
    ctx.project.state.addListener (this);

    auto first = ctx.project.getTracks().getChild (0);
    if (first.isValid())
        ctx.edit.selectTrack (first[IDs::id]);

    setWantsKeyboardFocus (true);
    setBottom (Bottom::none);   // volet inférieur fermé à l'ouverture
    setSize (1280, 820);
    startTimerHz (20);
}

MainComponent::~MainComponent()
{
    ctx.edit.removeChangeListener (this);
    ctx.project.state.removeListener (this);
    ctx.openEditor = nullptr;
    ctx.showTrackInspector = nullptr;
    ctx.engine.onError = nullptr;
}

void MainComponent::changeListenerCallback (ChangeBroadcaster*)
{
    ctx.engine.setSelectedTrack (ctx.edit.selectedTrackId);

    auto r = ctx.edit.selectedRegion;
    if (bottom == Bottom::editor && r.isValid() && ! r.hasProperty (IDs::file))
    {
        const bool drummer = DrummerManager::isDrummerRegion (r);
        if (drummer) drummerEditor.setRegion (r);
        else         pianoRoll.setRegion (r);

        if (drummer != showingDrummer)
        {
            showingDrummer = drummer;
            resized();
        }
    }
}

void MainComponent::timerCallback()
{
    if (ctx.engine.isPlaying() && pianoRoll.isVisible())
        pianoRoll.repaint();
}

void MainComponent::setBottom (Bottom b)
{
    bottom = b;

    auto r = ctx.edit.selectedRegion;
    if (b == Bottom::editor && r.isValid() && ! r.hasProperty (IDs::file))
    {
        showingDrummer = DrummerManager::isDrummerRegion (r);
        if (showingDrummer) drummerEditor.setRegion (r);
        else                pianoRoll.setRegion (r);
    }

    resized();
}

void MainComponent::paint (Graphics& g)
{
    g.fillAll (Theme::background);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    controlBar.setBounds (r.removeFromTop (58));

    loopBrowser.setVisible (loopsVisible);
    if (loopsVisible)
        loopBrowser.setBounds (r.removeFromRight (340));

    pianoRoll.setVisible (bottom == Bottom::editor && ! showingDrummer);
    drummerEditor.setVisible (bottom == Bottom::editor && showingDrummer);
    inspector.setVisible (bottom == Bottom::inspector);
    keyboardPanel.setVisible (bottom == Bottom::keyboard);

    if (bottom != Bottom::none)
    {
        const int h = bottom == Bottom::keyboard ? 190 : (bottom == Bottom::inspector ? 230 : jmax (260, getHeight() * 2 / 5));
        auto area = r.removeFromBottom (h);
        r.removeFromBottom (1);
        pianoRoll.setBounds (area);
        drummerEditor.setBounds (area);
        inspector.setBounds (area);
        keyboardPanel.setBounds (area);
    }

    arrange.setBounds (r);
}

//==============================================================================
bool MainComponent::keyPressed (const KeyPress& key)
{
    auto& p = ctx.project;
    const auto mods = key.getModifiers();
    const bool cmd = mods.isCommandDown();
    const auto c = CharacterFunctions::toLowerCase (key.getTextCharacter());
    const int code = key.getKeyCode();

    // volet clavier ouvert : les touches de lettres jouent des notes (et ne déclenchent plus les raccourcis)
    if (bottom == Bottom::keyboard && keyboardPanel.handleKeyPress (key))
        return true;

    if (bottom == Bottom::keyboard && key == KeyPress::escapeKey)
    {
        setBottom (Bottom::none);
        return true;
    }

    if (cmd)
    {
        if (code == 'Z' || c == 'z') { if (mods.isShiftDown()) p.undo.redo(); else p.undo.undo(); return true; }
        if (code == 'S' || c == 's') { if (mods.isShiftDown()) saveSongAs(); else saveSong(); return true; }
        if (code == 'O' || c == 'o') { askToSaveIfNeeded ([this] (bool ok) { if (ok) openSong(); }); return true; }
        if (code == 'N' || c == 'n') { askToSaveIfNeeded ([this] (bool ok) { if (ok) newSong(); }); return true; }
        if (code == 'E' || c == 'e') { exportMix(); return true; }
        if (code == 'I' || c == 'i') { importFile(); return true; }

        auto region = ctx.edit.selectedRegion;
        if ((code == 'D' || c == 'd') && region.isValid())
        {
            p.undo.beginNewTransaction ("Dupliquer");
            ctx.edit.selectRegion (p.duplicateRegion (region));
            return true;
        }
        if ((code == 'T' || c == 't') && region.isValid())
        {
            p.undo.beginNewTransaction ("Couper");
            p.splitRegion (region, ctx.engine.getPositionBeats());
            return true;
        }
        return false;
    }

    if (key == KeyPress::spaceKey)      { ctx.engine.togglePlay(); return true; }
    if (key == KeyPress::returnKey || key == KeyPress::homeKey) { ctx.engine.returnToStart(); return true; }

    if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey)
    {
        auto region = ctx.edit.selectedRegion;
        if (region.isValid())
        {
            p.undo.beginNewTransaction ("Supprimer la région"_u);
            region.getParent().removeChild (region, &p.undo);
            ctx.edit.selectRegion ({});
            return true;
        }
        return false;
    }

    switch (c)
    {
        case 'r': ctx.engine.toggleRecord(); return true;
        case 'c': p.state.setProperty (IDs::cycleEnabled, ! (bool) p.state[IDs::cycleEnabled], &p.undo); return true;
        case 'k': p.state.setProperty (IDs::metronome, ! (bool) p.state[IDs::metronome], nullptr); return true;
        case 'l': loopsVisible = ! loopsVisible; resized(); return true;
        case 'e': setBottom (bottom == Bottom::editor ? Bottom::none : Bottom::editor); return true;
        case 'b': setBottom (bottom == Bottom::inspector ? Bottom::none : Bottom::inspector); return true;
        case 'p': setBottom (bottom == Bottom::keyboard ? Bottom::none : Bottom::keyboard); return true;
        default: break;
    }

    return false;
}

bool MainComponent::keyStateChanged (bool isKeyDown)
{
    if (! isKeyDown)
        keyboardPanel.handleKeyStateChanged();
    return false;
}

//==============================================================================
void MainComponent::updateTitle()
{
    if (onTitleChanged)
        onTitleChanged ("MyBand — "_u + ctx.project.getName() + (dirty ? " •"_u : ""));
}

StringArray MainComponent::getRecentFiles() const
{
    RecentlyOpenedFilesList list;
    list.restoreFromString (ctx.properties.getUserSettings()->getValue ("recentFiles"));
    list.removeNonExistentFiles();
    StringArray result;
    for (int i = 0; i < list.getNumFiles(); ++i)
        result.add (list.getFile (i).getFullPathName());
    return result;
}

void MainComponent::addRecentFile (const File& f)
{
    RecentlyOpenedFilesList list;
    list.restoreFromString (ctx.properties.getUserSettings()->getValue ("recentFiles"));
    list.addFile (f);
    ctx.properties.getUserSettings()->setValue ("recentFiles", list.toString());
    ctx.properties.saveIfNeeded();
}

void MainComponent::showSongMenu()
{
    PopupMenu m;
    m.addItem (1, "Nouveau morceau");
    m.addItem (2, "Ouvrir…"_u);

    auto recent = getRecentFiles();
    PopupMenu recentMenu;
    for (int i = 0; i < recent.size(); ++i)
        recentMenu.addItem (100 + i, File (recent[i]).getFileNameWithoutExtension());
    m.addSubMenu ("Morceaux récents"_u, recentMenu, ! recent.isEmpty());

    m.addSeparator();
    m.addItem (3, "Enregistrer");
    m.addItem (4, "Enregistrer sous…"_u);
    m.addSeparator();
    m.addItem (5, "Importer un fichier audio ou MIDI…"_u);
    m.addItem (6, "Exporter le mixage (WAV, AIFF, FLAC)…"_u);

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&controlBar.getSongButton()), [this, recent] (int r)
    {
        switch (r)
        {
            case 1: askToSaveIfNeeded ([this] (bool ok) { if (ok) newSong(); }); break;
            case 2: askToSaveIfNeeded ([this] (bool ok) { if (ok) openSong(); }); break;
            case 3: saveSong(); break;
            case 4: saveSongAs(); break;
            case 5: importFile(); break;
            case 6: exportMix(); break;
            default:
                if (r >= 100 && r - 100 < recent.size())
                {
                    File f (recent[r - 100]);
                    askToSaveIfNeeded ([this, f] (bool ok) { if (ok) openSongFile (f); });
                }
                break;
        }
    });
}

void MainComponent::showSettingsMenu()
{
    PopupMenu m;
    m.addItem (1, "Réglages audio et MIDI…"_u);
    if (! Platform::isMobile)   // pas de plugins tiers sur Android
        m.addItem (2, "Gestionnaire de plugins (VST3 / AU / LV2)…"_u);
    m.addSeparator();
    m.addItem (3, "Aimanter à la grille"_u, true, ctx.edit.snap);
    m.addItem (5, "Limiteur automatique (pistes et sortie)", true,
               (bool) ctx.project.state.getProperty (IDs::autoLimiter, true));
    m.addSeparator();
    m.addItem (4, "À propos de MyBand"_u);

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&controlBar.getSettingsButton()), [this] (int r)
    {
        if (r == 1) showAudioSettings();
        else if (r == 2) ctx.plugins.showPluginManager();
        else if (r == 3) ctx.edit.snap = ! ctx.edit.snap;
        else if (r == 5)
            ctx.project.state.setProperty (IDs::autoLimiter,
                                           ! (bool) ctx.project.state.getProperty (IDs::autoLimiter, true), nullptr);
        else if (r == 4)
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "MyBand " + String (JUCE_APPLICATION_VERSION_STRING),
                "Station audionumérique libre et multiplateforme.\n\n"_u
                "Formats de plugins pris en charge : " + ctx.plugins.getFormatsDescription() + "\n\n"
                "Raccourcis : Espace = lecture/stop, R = enregistrer, Entrée = début,\n"_u
                "C = cycle, K = métronome, L = boucles, E = éditeur, B = réglages de piste,\n"_u
                "P = clavier (Échap pour le fermer), Suppr = supprimer la région, Cmd+D = dupliquer,\n"_u
                "Clavier ouvert : Q à M = Do à Mi, Z E T Y U O P = dièses, W / X = octave,\n"_u
                "Cmd+T = couper à la tête de lecture, Cmd+Z / Cmd+Maj+Z = annuler / rétablir.\n\n"_u
                "Licence : AGPLv3. Construit avec JUCE.");
    });
}

void MainComponent::showAudioSettings()
{
    auto* panel = new AudioSettingsPanel (ctx);
    panel->setSize (560, 620);

    DialogWindow::LaunchOptions o;
    o.content.setOwned (panel);
    o.dialogTitle = "Réglages audio et MIDI"_u;
    o.dialogBackgroundColour = Theme::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;

    if (auto* w = o.launchAsync())
    {
        Component::SafePointer<DialogWindow> sp (w);
        w->enterModalState (true, ModalCallbackFunction::create ([this] (int)
        {
            if (auto xml = ctx.deviceManager.createStateXml())
            {
                ctx.properties.getUserSettings()->setValue ("audioDevice", xml.get());
                ctx.properties.saveIfNeeded();
            }
        }), false);
    }
}

//==============================================================================
void MainComponent::askToSaveIfNeeded (std::function<void (bool)> onDone)
{
    if (! dirty)
    {
        onDone (true);
        return;
    }

    AlertWindow::showAsync (MessageBoxOptions()
                                .withIconType (MessageBoxIconType::QuestionIcon)
                                .withTitle ("Enregistrer les modifications ?")
                                .withMessage ("Le morceau « "_u + ctx.project.getName() + " » a été modifié."_u)
                                .withButton ("Enregistrer")
                                .withButton ("Ne pas enregistrer")
                                .withButton ("Annuler")
                                .withAssociatedComponent (this),
                            [this, onDone] (int r)
    {
        if (r == 1)      saveSong (onDone);
        else if (r == 2) onDone (true);
        else             onDone (false);
    });
}

void MainComponent::newSong()
{
    ctx.engine.stop();
    ctx.engine.returnToStart();
    PluginWindows::closeAll();
    pianoRoll.setRegion ({});
    drummerEditor.setRegion ({});
    ctx.edit.selectRegion ({});
    ctx.project.resetToNew();
    ctx.edit.selectTrack (ctx.project.getTracks().getChild (0)[IDs::id]);
    dirty = false;
    updateTitle();
}

File MainComponent::getSongsFolder()
{
    return Platform::isMobile ? Platform::getUserFolder().getChildFile ("Morceaux") : Platform::getUserFolder();
}

void MainComponent::openSong()
{
    if (Platform::isMobile)
    {
        // pas de système de fichiers accessible : liste des morceaux du dossier de l'application
        auto songs = getSongsFolder().findChildFiles (File::findFiles, false, "*" + songExtension);
        std::sort (songs.begin(), songs.end(), [] (const File& a, const File& b)
                   { return a.getLastModificationTime() > b.getLastModificationTime(); });

        if (songs.isEmpty())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Ouvrir", "Aucun morceau enregistré pour l'instant."_u);
            return;
        }

        PopupMenu m;
        m.addSectionHeader ("Morceaux");
        for (int i = 0; i < songs.size(); ++i)
            m.addItem (i + 1, songs[i].getFileNameWithoutExtension());

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&controlBar.getSongButton()), [this, songs] (int r)
        {
            if (r > 0 && r <= songs.size())
                openSongFile (songs[r - 1]);
        });
        return;
    }

    chooser = std::make_unique<FileChooser> ("Ouvrir un morceau",
                                             getSongsFolder(),
                                             "*" + songExtension);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& fc)
    {
        if (fc.getResult().existsAsFile())
            openSongFile (fc.getResult());
    });
}

void MainComponent::openSongFile (const File& f)
{
    ctx.engine.stop();
    PluginWindows::closeAll();
    pianoRoll.setRegion ({});
    drummerEditor.setRegion ({});
    ctx.edit.selectRegion ({});

    String error;
    if (! ctx.project.loadFrom (f, error))
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Ouverture impossible", error);
        return;
    }

    ctx.engine.returnToStart();
    ctx.edit.selectTrack (ctx.project.getTracks().getChild (0)[IDs::id]);
    addRecentFile (f);
    dirty = false;
    updateTitle();
}

void MainComponent::saveSong (std::function<void (bool)> onDone)
{
    if (ctx.project.getFile() == File())
    {
        saveSongAs (onDone);
        return;
    }

    const bool ok = ctx.project.saveTo (ctx.project.getFile());

    if (ok)
    {
        addRecentFile (ctx.project.getFile());
        dirty = false;
        updateTitle();
    }
    else
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Enregistrement impossible",
                                          ctx.project.getFile().getFullPathName());
    }

    if (onDone)
        onDone (ok);
}

void MainComponent::saveSongAs (std::function<void (bool)> onDone)
{
    auto folder = getSongsFolder();
    folder.createDirectory();

    if (Platform::isMobile)
    {
        // un simple nom : le morceau va dans le dossier de l'application
        auto* w = new AlertWindow ("Enregistrer le morceau", "Nom du morceau :", MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", ctx.project.getName());
        w->addButton ("Enregistrer", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Annuler", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([this, w, folder, onDone] (int result)
        {
            const auto name = File::createLegalFileName (w->getTextEditorContents ("name").trim());
            const bool ok = result == 1 && name.isNotEmpty() && ctx.project.saveTo (folder.getChildFile (name + songExtension));

            if (ok)
            {
                addRecentFile (ctx.project.getFile());
                dirty = false;
                updateTitle();
            }

            if (onDone)
                onDone (ok);
        }), true);
        return;
    }

    chooser = std::make_unique<FileChooser> ("Enregistrer le morceau",
                                             folder.getChildFile (ctx.project.getName() + songExtension),
                                             "*" + songExtension);
    chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting,
                          [this, onDone] (const FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == File())
        {
            if (onDone) onDone (false);
            return;
        }

        f = f.withFileExtension (songExtension);
        const bool ok = ctx.project.saveTo (f);

        if (ok)
        {
            addRecentFile (f);
            dirty = false;
            updateTitle();
        }

        if (onDone)
            onDone (ok);
    });
}

void MainComponent::importFile()
{
    chooser = std::make_unique<FileChooser> ("Importer un fichier audio ou MIDI",
                                             Platform::isMobile ? File() : File::getSpecialLocation (File::userMusicDirectory),
                                             "*.wav;*.aif;*.aiff;*.caf;*.flac;*.mp3;*.ogg;*.mid;*.midi");
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& fc)
    {
        auto f = fc.getResult();

       #if JUCE_ANDROID
        // le sélecteur rend un document (content://) : on le copie dans le dossier de l'application
        if (! f.existsAsFile() && ! fc.getURLResult().isEmpty())
        {
            const auto doc = AndroidDocument::fromDocument (fc.getURLResult());
            auto name = File::createLegalFileName (doc.getInfo().getName());
            auto in = doc.createInputStream();

            if (in != nullptr && name.isNotEmpty())
            {
                auto folder = Platform::getUserFolder().getChildFile ("Importés"_u);
                folder.createDirectory();
                f = folder.getNonexistentChildFile (File (name).getFileNameWithoutExtension(), File (name).getFileExtension(), false);
                FileOutputStream out (f);
                if (! out.openedOk() || out.writeFromInputStream (*in, -1) < 0)
                    f = File();
            }
        }
       #endif

        if (! f.existsAsFile())
            return;

        const auto ext = f.getFileExtension().toLowerCase();
        const double bar = ctx.beatsPerBar();
        const double beat = std::floor (ctx.engine.getPositionBeats() / bar) * bar;
        arrange.dropLoop (f, LoopLibrary::bpmFromName (f.getFileNameWithoutExtension()),
                          f.getParentDirectory().getFileName(), ext == ".mid" || ext == ".midi",
                          arrange.numTracks(), beat);
    });
}

void MainComponent::exportMix()
{
    if (ctx.project.getEndBeat() <= 0)
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Export", "Le morceau est vide : rien à exporter."_u);
        return;
    }

    if (Platform::isMobile)
    {
        // rendu dans le dossier de l'application, puis partage (voir ExportJob)
        auto folder = Platform::getUserFolder().getChildFile ("Exports");
        folder.createDirectory();
        const auto f = folder.getChildFile (File::createLegalFileName (ctx.project.getName()) + ".wav");
        ctx.engine.beginOfflineRender();
        (new ExportJob (ctx.engine, f, 24))->launchThread();
        return;
    }

    auto base = ctx.project.getFile() != File() ? ctx.project.getFile().getParentDirectory()
                                                : File::getSpecialLocation (File::userMusicDirectory);

    chooser = std::make_unique<FileChooser> ("Exporter le mixage", base.getChildFile (ctx.project.getName() + ".wav"),
                                             "*.wav;*.aiff;*.flac");
    chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting,
                          [this] (const FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == File())
            return;

        const auto ext = f.getFileExtension().toLowerCase();
        if (ext != ".wav" && ext != ".aif" && ext != ".aiff" && ext != ".flac")
            f = f.withFileExtension (".wav");

        ctx.engine.beginOfflineRender();
        (new ExportJob (ctx.engine, f, 24))->launchThread();
    });
}
