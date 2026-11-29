#include <JuceHeader.h>
#include "Platform.h"
#include "Utf8.h"
#include "Model/Project.h"
#include "Engine/AudioEngine.h"
#include "Engine/PluginHost.h"
#include "Engine/ModGui.h"
#include "Library/LoopLibrary.h"
#include "UI/AppContext.h"
#include "UI/MainComponent.h"
#include "UI/Theme.h"
#include "Drummer/DrummerManager.h"
#include "Model/SongSections.h"

using namespace juce;

class MyBandApplication : public JUCEApplication
{
public:
    const String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override       { return false; }

    void initialise (const String& commandLine) override
    {
        PropertiesFile::Options options;
        options.applicationName = "MyBand";
        options.filenameSuffix = ".settings";
        options.folderName = "MyBand";
        options.osxLibrarySubFolder = "Application Support";
        properties.setStorageParameters (options);

        LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        formatManager.registerBasicFormats();

        auto savedDevice = properties.getUserSettings()->getXmlValue ("audioDevice");

       #if JUCE_ANDROID
        // le micro demande une autorisation : sortie seule d'abord, entrées ajoutées une fois l'accès accordé
        deviceManager.initialise (0, 2, nullptr, true);
        RuntimePermissions::request (RuntimePermissions::recordAudio, [this] (bool granted)
        {
            if (granted)
                deviceManager.initialise (2, 2, nullptr, true);
        });
       #else
        const auto err = deviceManager.initialise (2, 2, savedDevice.get(), true);
        if (err.isNotEmpty())
            DBG ("Audio : " << err);
       #endif

        for (auto& midiIn : MidiInput::getAvailableDevices())
            deviceManager.setMidiInputDeviceEnabled (midiIn.identifier, true);

        pluginHost = std::make_unique<PluginHost> (properties);
        pluginHost->getPluginFilesFolder = [this] { return project.getPluginFilesFolder(); };
        project.resetToNew();
        engine = std::make_unique<AudioEngine> (project, *pluginHost, deviceManager, formatManager);
        engine->setLatencyCorrectionMs (properties.getUserSettings()->getDoubleValue ("latencyCorrectionMs", 0.0));
        engine->setMasterOutput (properties.getUserSettings()->getIntValue ("masterOutput", 0));
        drummers = std::make_unique<DrummerManager> (project);
        sectionExtender = std::make_unique<SongSections::AutoExtender> (project);
        loops = std::make_unique<LoopLibrary> (formatManager, properties);
        loops->rescan();

        // Mode sans interface : MyBand --export morceau.myband sortie.wav
        const auto args = StringArray::fromTokens (commandLine, true);
        if (args.size() >= 3 && args[0] == "--export")
        {
            setApplicationReturnValue (exportFromCommandLine (File::getCurrentWorkingDirectory().getChildFile (args[1].unquoted()),
                                                              File::getCurrentWorkingDirectory().getChildFile (args[2].unquoted())) ? 0 : 1);
            quit();
            return;
        }

        // Diagnostic : MyBand --modgui-json <uri> (description du plugin au format de mod-ui)
        if (args.size() >= 2 && args[0] == "--modgui-json")
        {
            const auto json = ModGui::getEffectJson (args[1].unquoted());
            std::cout << (json.isNotEmpty() ? json : String ("(pas de modgui)")) << std::endl;
            setApplicationReturnValue (json.isNotEmpty() ? 0 : 1);
            quit();
            return;
        }

        // Diagnostic : MyBand --test-plugin-files <dossier> <uri> <fichier>
        if (args.size() >= 4 && args[0] == "--test-plugin-files")
        {
            setApplicationReturnValue (testPluginFiles (File (args[1].unquoted()), args[2].unquoted(), File (args[3].unquoted())));
            quit();
            return;
        }

        // Diagnostic : MyBand --test-modgui <filtre> (ouvre l'interface MOD des plugins choisis)
        if (args.size() >= 2 && args[0] == "--test-modgui")
        {
            modGuiTester = std::make_unique<ModGuiTester> (*pluginHost, args[1].unquoted());
            return;
        }

        // Diagnostic : MyBand --test-plugins [filtre] [--editors]
        if (args.size() >= 1 && args[0] == "--test-plugins")
        {
            const bool withEditors = args.contains ("--editors");
            auto filter = args[1] == "--editors" ? String() : args[1].unquoted();
            setApplicationReturnValue (testPlugins (filter, withEditors));
            quit();
            return;
        }

        context.reset (new AppContext { project, *engine, *pluginHost, *loops, deviceManager, properties });
        mainWindow = std::make_unique<MainWindow> (*this, *context);

        const File toOpen (commandLine.unquoted().trim());
        if (commandLine.isNotEmpty() && toOpen.existsAsFile())
            mainWindow->content->openSongFile (toOpen);
    }

    bool exportFromCommandLine (const File& song, const File& output)
    {
        String error;
        if (! project.loadFrom (song, error))
        {
            std::cerr << "Erreur : " << error << std::endl;
            return false;
        }

        drummers->flush();
        engine->rebuildNow();
        engine->beginOfflineRender();
        const bool ok = engine->renderToFile (output, 24, {}, error);
        engine->endOfflineRender();

        if (ok) std::cout << "Exporté : "_u << output.getFullPathName() << std::endl;
        else    std::cerr << "Erreur : " << error << std::endl;
        return ok;
    }

    /** Charge chaque plugin connu (dont le nom ou l'identifiant contient `filter`), le prépare,
        traite quelques blocs, puis (avec --editors) ouvre et ferme son éditeur. Chaque étape est écrite avant
        d'être exécutée : en cas de crash, la dernière ligne indique le plugin et l'étape fautifs. */
    int testPlugins (const String& filter, bool withEditors)
    {
        auto log = [] (const String& s) { std::cout << s << std::endl; };
        int failures = 0;

        for (auto& desc : pluginHost->knownPlugins.getTypes())
        {
            if (filter.isNotEmpty() && ! desc.name.containsIgnoreCase (filter)
                 && ! desc.fileOrIdentifier.containsIgnoreCase (filter))
                continue;

            // MYBAND_TEST_SKIP="nom1;nom2" : plugins à ignorer
            if (StringArray::fromTokens (SystemStats::getEnvironmentVariable ("MYBAND_TEST_SKIP", {}), ";", {}).contains (desc.name))
                continue;

            log ("== " + desc.name + " (" + desc.pluginFormatName + ") " + desc.fileOrIdentifier);
            log ("   instanciation");

            const double sr = 48000.0;
            const int bs = SystemStats::getEnvironmentVariable ("MYBAND_TEST_BLOCK", "512").getIntValue();
            auto node = PluginHost::makePluginNode (desc.isInstrument ? IDs::INSTRUMENT : IDs::PLUGIN, desc);
            String error;
            auto proc = pluginHost->createProcessor (node, sr, bs, error);

            if (proc == nullptr)
            {
                log ("   ECHEC : " + error);
                ++failures;
                continue;
            }

            log ("   E/S : " + String (proc->getTotalNumInputChannels()) + " / "
                 + String (proc->getTotalNumOutputChannels()));
            log ("   traitement");

            AudioBuffer<float> buffer (jmax (2, proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels()), bs);
            MidiBuffer midi;

            for (int i = 0; i < 8; ++i)
            {
                buffer.clear();
                midi.clear();
                if (i == 1) midi.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
                if (i == 6) midi.addEvent (MidiMessage::noteOff (1, 60), 0);
                proc->processBlock (buffer, midi);
            }

            log ("   état"_u);
            MemoryBlock state;
            proc->getStateInformation (state);

            if (withEditors && proc->hasEditor())
            {
                log ("   éditeur"_u);
                PluginWindows::show (proc.get(), desc.name);
                PluginWindows::closeFor (proc.get());
            }

            log ("   destruction");
            proc->releaseResources();
            proc = nullptr;
            log ("   OK");
        }

        log (String (failures) + " échec(s)"_u);
        return failures == 0 ? 0 : 1;
    }

    /** Vérifie le rangement des fichiers de plugins : import dans le projet, copie lors d'un
        « Enregistrer sous », renvoi au plugin quand il est recréé. Tout se passe dans `dir`. */
    int testPluginFiles (const File& dir, const String& uri, const File& source)
    {
        auto log = [] (const String& s) { std::cout << s << std::endl; };
        int failures = 0;
        auto check = [&] (bool ok, const String& what) { log ((ok ? "   OK  " : "   ÉCHEC "_u) + what); if (! ok) ++failures; };

        PluginDescription desc;
        for (auto& d : pluginHost->knownPlugins.getTypes())
            if (d.fileOrIdentifier == uri)
                desc = d;

        if (desc.fileOrIdentifier.isEmpty())
        {
            log ("plugin inconnu : " + uri);
            return 1;
        }

        String error;
        auto probe = pluginHost->createProcessor (PluginHost::makePluginNode (IDs::PLUGIN, desc), 48000.0, 512, error);
        const auto pathParams = probe != nullptr ? ModGui::getPathParameters (*probe) : std::map<String, String>();
        probe = nullptr;

        if (pathParams.empty())
        {
            log ("ce plugin n'a pas de paramètre fichier");
            return 1;
        }

        const auto paramUri = pathParams.begin()->first;
        log ("paramètre fichier : "_u + paramUri);

        dir.deleteRecursively();
        dir.createDirectory();
        const auto songA = dir.getChildFile ("A").getChildFile ("Morceau A.myband");
        const auto songB = dir.getChildFile ("B").getChildFile ("Morceau B.myband");
        songA.getParentDirectory().createDirectory();
        songB.getParentDirectory().createDirectory();

        project.resetToNew();
        auto track = project.addTrack (TrackTypes::audio, "Guitare");
        auto node = PluginHost::makePluginNode (IDs::PLUGIN, desc);
        track.getChildWithName (IDs::EFFECTS).appendChild (node, nullptr);
        check (project.saveTo (songA), "enregistrement de A");

        const auto imported = pluginHost->importPluginFile (node, paramUri, source);
        check (imported == project.getPluginFilesFolder().getChildFile (source.getFileName()) && imported.existsAsFile(),
               "copie dans « Morceau A - Fichiers »"_u);
        log ("   pluginFiles = " + node[IDs::pluginFiles].toString().replaceCharacters ("\r\n", "  "));

        check (project.saveTo (songB), "enregistrer sous B");
        const auto inB = Project::pluginFilesFolderFor (songB).getChildFile (source.getFileName());
        check (inB.existsAsFile(), "copie dans « Morceau B - Fichiers »"_u);

        check (project.loadFrom (songB, error), "rechargement de B");
        ValueTree loadedNode;
        for (const auto& t : project.getTracks())
            if (auto fx = t.getChildWithName (IDs::EFFECTS).getChild (0); fx.isValid())
                loadedNode = fx;
        auto proc = pluginHost->createProcessor (loadedNode, 48000.0, 512, error);
        check (proc != nullptr, "recréation du plugin"_u + (proc == nullptr ? " : " + error : String()));

        if (proc != nullptr)
        {
            AudioBuffer<float> buffer (jmax (2, proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels()), 512);
            MidiBuffer midi;

            // le plugin charge le fichier sur son thread de travail : on lui laisse le temps
            for (int i = 0; i < 40; ++i)
            {
                buffer.clear();
                proc->processBlock (buffer, midi);
                Thread::sleep (25);
            }

            MemoryBlock state;
            proc->getStateInformation (state);
            log ("   état : "_u + state.toString().fromFirstOccurrenceOf ("#json", true, false).substring (0, 300));
            check (state.toString().contains (inB.getFullPathName()) || state.toString().contains (inB.getFullPathName().replace (" ", "%20")),
                   "état du plugin pointant vers le fichier de B"_u);
        }

        log (String (failures) + " échec(s)"_u);
        return failures == 0 ? 0 : 1;
    }

    /** Ouvre tour à tour l'interface modgui de chaque plugin LV2 dont le nom contient le filtre,
        quelques secondes chacune, en écrivant le journal des pages dans la console. */
    class ModGuiTester : private Timer
    {
    public:
        ModGuiTester (PluginHost& h, const String& filter) : host (h)
        {
            ModGui::setLogger ([] (const String& m) { std::cout << "   [page] " << m << std::endl; });

            for (auto& d : host.knownPlugins.getTypes())
                if (d.pluginFormatName == "LV2" && d.name.containsIgnoreCase (filter) && ModGui::hasModGui (d.fileOrIdentifier))
                    queue.add (d);

            std::cout << queue.size() << " plugin(s) avec modgui" << std::endl;
            startTimer (100);
        }

    private:
        PluginHost& host;
        Array<PluginDescription> queue;
        std::unique_ptr<AudioProcessor> current;
        int ticks = 0;

        static File testFolder()
        {
            return File::getSpecialLocation (File::tempDirectory).getChildFile ("MyBand-test-modgui");
        }

        void timerCallback() override
        {
            if (current != nullptr && ++ticks < 50)
            {
                // fait tourner le plugin : les messages qu'on lui envoie sont livrés pendant le traitement
                AudioBuffer<float> buffer (jmax (2, current->getTotalNumInputChannels(), current->getTotalNumOutputChannels()), 512);
                MidiBuffer midi;
                for (int i = 0; i < 9; ++i)
                {
                    buffer.clear();
                    current->processBlock (buffer, midi);
                }
                return;
            }

            if (current != nullptr)
            {
                PluginWindows::closeFor (current.get());
                current = nullptr;
            }

            if (queue.isEmpty())
            {
                stopTimer();
                JUCEApplication::getInstance()->quit();
                return;
            }

            const auto desc = queue.removeAndReturn (0);
            std::cout << "== " << desc.name << " " << desc.fileOrIdentifier << std::endl;

            String error;
            current = host.createProcessor (PluginHost::makePluginNode (IDs::PLUGIN, desc), 48000.0, 512, error);
            ticks = 0;

            if (current == nullptr)
                std::cout << "   ECHEC : " << error << std::endl;
            else
            {
                ModGui::EditorContext ctx;
                ctx.selfTest = true;
                ctx.getFilesFolder = [] { return testFolder(); };
                ctx.importFile = [] (const String& uri, const File& src)
                {
                    auto dst = testFolder().getChildFile (src.getFileName());
                    testFolder().createDirectory();
                    src.copyFileTo (dst);
                    std::cout << "   [import] " << uri << " : " << dst.getFullPathName() << std::endl;
                    return dst;
                };
                PluginWindows::show (current.get(), desc.name, std::move (ctx));
            }
        }
    };

    std::unique_ptr<ModGuiTester> modGuiTester;

    void shutdown() override
    {
        modGuiTester = nullptr;
        if (engine != nullptr)
            engine->stop();

        if (auto xml = deviceManager.createStateXml())
            properties.getUserSettings()->setValue ("audioDevice", xml.get());

        mainWindow = nullptr;
        PluginWindows::closeAll();
        context = nullptr;
        loops = nullptr;
        sectionExtender = nullptr;
        drummers = nullptr;
        engine = nullptr;
        pluginHost = nullptr;
        deviceManager.closeAudioDevice();
        properties.closeFiles();
        LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        if (mainWindow == nullptr)
        {
            quit();
            return;
        }

        mainWindow->content->askToSaveIfNeeded ([] (bool ok)
        {
            if (ok)
                JUCEApplication::getInstance()->quit();
        });
    }

    void anotherInstanceStarted (const String& commandLine) override
    {
        const File f (commandLine.unquoted().trim());
        if (mainWindow != nullptr && f.existsAsFile())
        {
            auto* content = mainWindow->content;
            content->askToSaveIfNeeded ([content, f] (bool ok) { if (ok) content->openSongFile (f); });
        }
    }

    //==============================================================================
    class MainWindow : public DocumentWindow
    {
    public:
        MainWindow (MyBandApplication& a, AppContext& ctx)
            : DocumentWindow ("MyBand", Theme::background, DocumentWindow::allButtons), app (a)
        {
            content = new MainComponent (ctx);
            content->onTitleChanged = [this] (const String& t) { setName (t); };
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);

           #if JUCE_ANDROID
            // plein écran ; l'interface, pensée pour une tablette, est réduite si l'écran est plus petit
            if (auto* display = Desktop::getInstance().getDisplays().getPrimaryDisplay())
            {
                const auto area = display->userArea;
                const auto scale = jmin (1.0, area.getWidth() / 1000.0, area.getHeight() / 620.0);
                Desktop::getInstance().setGlobalScaleFactor ((float) scale);
            }
            setFullScreen (true);
           #else
            setResizable (true, true);
            setResizeLimits (900, 600, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
           #endif
            setVisible (true);
            content->grabKeyboardFocus();
            setName ("MyBand — "_u + ctx.project.getName());
        }

        void closeButtonPressed() override
        {
            app.systemRequestedQuit();
        }

        MainComponent* content = nullptr;

    private:
        MyBandApplication& app;
    };

private:
    MyBandLookAndFeel lookAndFeel;
    ApplicationProperties properties;
    AudioDeviceManager deviceManager;
    AudioFormatManager formatManager;
    Project project;
    std::unique_ptr<PluginHost> pluginHost;
    std::unique_ptr<AudioEngine> engine;
    std::unique_ptr<DrummerManager> drummers;
    std::unique_ptr<SongSections::AutoExtender> sectionExtender;
    std::unique_ptr<LoopLibrary> loops;
    std::unique_ptr<AppContext> context;
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (MyBandApplication)
