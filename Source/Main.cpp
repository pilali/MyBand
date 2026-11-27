#include <JuceHeader.h>
#include "Utf8.h"
#include "Model/Project.h"
#include "Engine/AudioEngine.h"
#include "Engine/PluginHost.h"
#include "Library/LoopLibrary.h"
#include "UI/AppContext.h"
#include "UI/MainComponent.h"
#include "UI/Theme.h"
#include "Drummer/DrummerManager.h"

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
        const auto err = deviceManager.initialise (2, 2, savedDevice.get(), true);
        if (err.isNotEmpty())
            DBG ("Audio : " << err);

        for (auto& midiIn : MidiInput::getAvailableDevices())
            deviceManager.setMidiInputDeviceEnabled (midiIn.identifier, true);

        pluginHost = std::make_unique<PluginHost> (properties);
        project.resetToNew();
        engine = std::make_unique<AudioEngine> (project, *pluginHost, deviceManager, formatManager);
        drummers = std::make_unique<DrummerManager> (project);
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

    void shutdown() override
    {
        if (engine != nullptr)
            engine->stop();

        if (auto xml = deviceManager.createStateXml())
            properties.getUserSettings()->setValue ("audioDevice", xml.get());

        mainWindow = nullptr;
        PluginWindows::closeAll();
        context = nullptr;
        loops = nullptr;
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
            setResizable (true, true);
            setResizeLimits (900, 600, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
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
    std::unique_ptr<LoopLibrary> loops;
    std::unique_ptr<AppContext> context;
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (MyBandApplication)
