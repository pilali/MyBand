#include "PluginHost.h"
#include "Utf8.h"
#include "BuiltinInstrument.h"
#include "ModGui.h"
#include "Model/Ids.h"

using namespace juce;

PluginHost::PluginHost (ApplicationProperties& props) : properties (props)
{
    formatManager.addDefaultFormats();
    loadLv2SearchPaths();

    if (auto xml = properties.getUserSettings()->getXmlValue ("knownPlugins"))
        knownPlugins.recreateFromXml (*xml);

    knownPlugins.addChangeListener (this);
}

PluginHost::~PluginHost()
{
    knownPlugins.removeChangeListener (this);
    PluginWindows::closeAll();
}

FileSearchPath PluginHost::getLv2SearchPaths (AudioPluginFormat& format) const
{
    auto paths = PluginListComponent::getLastSearchPath (*properties.getUserSettings(), format);
    const auto env = SystemStats::getEnvironmentVariable ("LV2_PATH", {});

    if (env.isNotEmpty())
       #if JUCE_WINDOWS
        paths.addPath (FileSearchPath (env));
       #else
        paths.addPath (FileSearchPath (env.replaceCharacter (':', ';')));
       #endif

    paths.removeRedundantPaths();
    paths.removeNonExistentPaths();
    return paths;
}

void PluginHost::loadLv2SearchPaths()
{
    // Le format LV2 de JUCE ne charge au démarrage que ses dossiers par défaut : les plugins
    // trouvés au scan dans d'autres dossiers (ex. /var/modep/lv2) seraient introuvables à
    // l'instanciation. On recharge donc les dossiers du dernier scan, plus ceux de LV2_PATH.
    for (auto* format : formatManager.getFormats())
        if (format->getName() == "LV2")
            format->searchPathsForPlugins (getLv2SearchPaths (*format), true, false);

    updateModGuiSearchPaths();
}

void PluginHost::updateModGuiSearchPaths()
{
    // Les interfaces modgui sont lues dans les mêmes dossiers, plus ceux par défaut
    for (auto* format : formatManager.getFormats())
    {
        if (format->getName() != "LV2")
            continue;

        auto all = format->getDefaultLocationsToSearch();
        all.addPath (getLv2SearchPaths (*format));
        all.removeRedundantPaths();
        all.removeNonExistentPaths();
        ModGui::setSearchPaths (all);
    }
}

void PluginHost::changeListenerCallback (ChangeBroadcaster*)
{
    if (auto xml = knownPlugins.createXml())
    {
        properties.getUserSettings()->setValue ("knownPlugins", xml.get());
        properties.saveIfNeeded();
    }

    // un nouveau scan a pu ajouter des dossiers
    updateModGuiSearchPaths();
}

String PluginHost::getFormatsDescription() const
{
    StringArray names;
    for (auto* f : formatManager.getFormats())
        names.add (f->getName());
    return names.joinIntoString (", ");
}

//==============================================================================
String PluginHost::getProcessorKey (const ValueTree& node)
{
    if (! node.isValid())
        return {};

    if (node[IDs::kind].toString() == "builtin")
        return "builtin:" + node[IDs::preset].toString();

    return "plugin:" + String (node[IDs::desc].toString().hashCode64());
}

ValueTree PluginHost::makeBuiltinNode (const Identifier& type, const String& preset)
{
    ValueTree n (type);
    n.setProperty (IDs::kind, "builtin", nullptr);
    n.setProperty (IDs::preset, preset, nullptr);
    return n;
}

ValueTree PluginHost::makePluginNode (const Identifier& type, const PluginDescription& desc)
{
    ValueTree n (type);
    n.setProperty (IDs::kind, "plugin", nullptr);
    n.setProperty (IDs::name, desc.name, nullptr);

    if (auto xml = desc.createXml())
        n.setProperty (IDs::desc, xml->toString (XmlElement::TextFormat().singleLine()), nullptr);

    n.setProperty (IDs::bypass, false, nullptr);
    return n;
}

String PluginHost::getDisplayName (const ValueTree& node)
{
    if (node[IDs::kind].toString() == "builtin")
        return node[IDs::preset].toString();

    if (node.hasProperty (IDs::name))
        return node[IDs::name].toString();

    if (auto xml = parseXML (node[IDs::desc].toString()))
    {
        PluginDescription d;
        if (d.loadFromXml (*xml))
            return d.name;
    }

    return "Plugin";
}

std::unique_ptr<AudioProcessor> PluginHost::createProcessor (const ValueTree& node, double sampleRate,
                                                             int blockSize, String& error)
{
    std::unique_ptr<AudioProcessor> proc;

    if (node[IDs::kind].toString() == "builtin")
    {
        proc = std::make_unique<BuiltinInstrument> (node[IDs::preset].toString());
    }
    else
    {
        PluginDescription desc;
        auto xml = parseXML (node[IDs::desc].toString());

        if (xml == nullptr || ! desc.loadFromXml (*xml))
        {
            error = "Description de plugin invalide";
            return nullptr;
        }

        auto instance = formatManager.createPluginInstance (desc, sampleRate, blockSize, error);

        if (instance == nullptr)
        {
            if (error.isEmpty())
                error = "Impossible de charger " + desc.name;
            return nullptr;
        }

        // On privilégie une configuration stéréo quand le plugin l'accepte.
        auto layout = instance->getBusesLayout();
        if (layout.outputBuses.size() > 0)
            layout.outputBuses.getReference (0) = AudioChannelSet::stereo();
        if (layout.inputBuses.size() > 0)
            layout.inputBuses.getReference (0) = AudioChannelSet::stereo();
        if (instance->checkBusesLayoutSupported (layout))
            instance->setBusesLayout (layout);

        const auto state = node[IDs::state].toString();

        if (state.isNotEmpty())
        {
            MemoryBlock mb;
            if (mb.fromBase64Encoding (state))
                instance->setStateInformation (mb.getData(), (int) mb.getSize());
        }

        proc = std::move (instance);
    }

    proc->setRateAndBufferSizeDetails (sampleRate, blockSize);
    proc->prepareToPlay (sampleRate, blockSize);

    // Fichiers choisis pour les paramètres fichier (modèles, IR…), renvoyés après prepareToPlay :
    // JUCE y recrée l'instance LV2, ce qui perdrait les messages envoyés avant.
    const auto folder = getPluginFilesFolder != nullptr ? getPluginFilesFolder() : File();
    for (auto& [uri, file] : getPluginFiles (node, folder))
        if (file.existsAsFile())
            ModGui::sendPathParameter (*proc, uri, file);

    return proc;
}

//==============================================================================
std::map<String, File> PluginHost::getPluginFiles (const ValueTree& node, const File& folder)
{
    std::map<String, File> result;

    const auto files = JSON::parse (node[IDs::pluginFiles].toString());

    if (auto* obj = files.getDynamicObject())
    {
        for (auto& p : obj->getProperties())
        {
            const auto path = p.value.toString();
            result[p.name.toString()] = File::isAbsolutePath (path) ? File (path) : folder.getChildFile (path);
        }
    }

    return result;
}

File PluginHost::importPluginFile (ValueTree node, const String& uri, const File& source)
{
    const auto folder = getPluginFilesFolder != nullptr ? getPluginFilesFolder() : File();
    auto dest = source;

    if (folder != File() && ! source.isAChildOf (folder))
    {
        folder.createDirectory();
        dest = folder.getChildFile (source.getFileName());

        if (dest.existsAsFile() && ! dest.hasIdenticalContentTo (source))
            dest = dest.getNonexistentSibling();

        if (! dest.existsAsFile() && ! source.copyFileTo (dest))
            dest = source;   // copie impossible : on garde le fichier d'origine
    }

    DynamicObject::Ptr obj = JSON::parse (node[IDs::pluginFiles].toString()).getDynamicObject();
    if (obj == nullptr)
        obj = new DynamicObject();

    const auto stored = folder != File() && dest.isAChildOf (folder)
                          ? dest.getRelativePathFrom (folder).replaceCharacter ('\\', '/')
                          : dest.getFullPathName();

    obj->setProperty (uri, stored);
    node.setProperty (IDs::pluginFiles, JSON::toString (var (obj.get()), true), nullptr);
    return dest;
}

ModGui::EditorContext PluginHost::makeEditorContext (ValueTree node, UndoManager* undo)
{
    ModGui::EditorContext ctx;

    if (node.hasType (IDs::PLUGIN))
    {
        // le footswitch des interfaces modgui commande le bypass de l'effet
        ctx.getBypass = [node] { return (bool) node[IDs::bypass]; };
        ctx.setBypass = [node, undo] (bool b) mutable { node.setProperty (IDs::bypass, b, undo); };
    }

    ctx.getFilesFolder = [this] { return getPluginFilesFolder != nullptr ? getPluginFilesFolder() : File(); };
    ctx.importFile = [this, node] (const String& uri, const File& f) { return importPluginFile (node, uri, f); };
    return ctx;
}

Array<PluginDescription> PluginHost::getInstruments() const
{
    Array<PluginDescription> result;
    for (auto& d : knownPlugins.getTypes())
        if (d.isInstrument)
            result.add (d);
    return result;
}

Array<PluginDescription> PluginHost::getEffects() const
{
    Array<PluginDescription> result;
    for (auto& d : knownPlugins.getTypes())
        if (! d.isInstrument)
            result.add (d);
    return result;
}

void PluginHost::addPluginsToMenu (PopupMenu& menu, const Array<PluginDescription>& plugins, int firstId)
{
    std::map<String, PopupMenu> byVendor;

    for (int i = 0; i < plugins.size(); ++i)
    {
        auto& d = plugins.getReference (i);
        auto vendor = d.manufacturerName.isNotEmpty() ? d.manufacturerName : String ("Autres");
        byVendor[vendor].addItem (firstId + i, d.name + "  (" + d.pluginFormatName + ")");
    }

    for (auto& [vendor, sub] : byVendor)
        menu.addSubMenu (vendor, sub);
}

//==============================================================================
namespace
{
    class PluginManagerWindow : public DocumentWindow
    {
    public:
        PluginManagerWindow (PluginHost& host, ApplicationProperties& props)
            : DocumentWindow ("Gestionnaire de plugins (" + host.getFormatsDescription() + ")",
                              Colour (0xff2c2c2e), DocumentWindow::closeButton)
        {
            auto deadMansPedal = props.getUserSettings()->getFile().getSiblingFile ("PluginScanCrash.txt");
            auto* list = new PluginListComponent (host.formatManager, host.knownPlugins,
                                                  deadMansPedal, props.getUserSettings(), true);
            list->setOptionsButtonText ("Options / Scanner…"_u);
            list->setSize (760, 520);
            setContentOwned (list, true);
            setUsingNativeTitleBar (true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
        }

        void closeButtonPressed() override { setVisible (false); }
    };
}

void PluginHost::showPluginManager()
{
    if (managerWindow == nullptr)
        managerWindow = std::make_unique<PluginManagerWindow> (*this, properties);

    managerWindow->setVisible (true);
    managerWindow->toFront (true);
}

//==============================================================================
namespace
{
    /** Contenu d'une fenêtre de plugin : l'éditeur, et si le plugin a aussi un modgui,
        une barre pour basculer entre l'interface MOD et l'interface native. */
    class EditorHost : public Component
    {
    public:
        EditorHost (AudioProcessor& p, ModGui::EditorContext c)
            : processor (p), context (std::move (c)),
              hasModGui (ModGui::isSupported() && ModGui::hasModGui (p))
        {
            if (hasModGui)
            {
                switchButton.onClick = [this] { showEditor (! showingModGui); };
                addAndMakeVisible (switchButton);
            }

            showEditor (hasModGui);
        }

        ~EditorHost() override
        {
            editor = nullptr;
        }

        void resized() override
        {
            auto r = getLocalBounds();

            if (hasModGui)
                switchButton.setBounds (r.removeFromTop (barHeight).reduced (4, 3).removeFromRight (170));

            if (editor != nullptr)
                editor->setBounds (r);
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff2c2c2e));
        }

        void childBoundsChanged (Component* child) override
        {
            // l'éditeur choisit sa taille : la fenêtre suit
            if (child == editor.get() && ! updatingLayout)
                updateSize();
        }

        bool isResizable() const { return editor != nullptr && editor->isResizable(); }

    private:
        AudioProcessor& processor;
        ModGui::EditorContext context;
        const bool hasModGui;
        bool showingModGui = false, updatingLayout = false;
        TextButton switchButton;
        std::unique_ptr<AudioProcessorEditor> editor;
        static constexpr int barHeight = 30;

        void showEditor (bool modGui)
        {
            editor = nullptr;

            if (modGui)
                editor = ModGui::createEditor (processor, context);

            if (editor == nullptr)
            {
                modGui = false;

                if (processor.hasEditor())
                    editor.reset (processor.createEditorIfNeeded());

                if (editor == nullptr)
                    editor = std::make_unique<GenericAudioProcessorEditor> (processor);
            }

            showingModGui = modGui;
            switchButton.setButtonText (showingModGui ? "Interface du plugin" : "Interface MOD");
            addAndMakeVisible (*editor);
            updateSize();
        }

        void updateSize()
        {
            const ScopedValueSetter<bool> svs (updatingLayout, true);
            const auto top = hasModGui ? barHeight : 0;
            setSize (editor->getWidth(), editor->getHeight() + top);
            editor->setTopLeftPosition (0, top);
        }
    };

    class PluginWindow : public DocumentWindow
    {
    public:
        PluginWindow (AudioProcessor* p, const String& title, ModGui::EditorContext context)
            : DocumentWindow (title, Colour (0xff2c2c2e), DocumentWindow::closeButton),
              processor (p)
        {
            auto* host = new EditorHost (*processor, std::move (context));
            setContentOwned (host, true);
            setUsingNativeTitleBar (true);
            setResizable (host->isResizable(), false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        ~PluginWindow() override
        {
            clearContentComponent();
        }

        void closeButtonPressed() override;

        AudioProcessor* processor;
    };

    OwnedArray<PluginWindow>& getWindows()
    {
        static OwnedArray<PluginWindow> windows;
        return windows;
    }

    void PluginWindow::closeButtonPressed()
    {
        auto* self = this;
        MessageManager::callAsync ([self]
        {
            getWindows().removeObject (self);
        });
    }
}

void PluginWindows::show (AudioProcessor* processor, const String& title, ModGui::EditorContext context)
{
    if (processor == nullptr)
        return;

    for (auto* w : getWindows())
    {
        if (w->processor == processor)
        {
            w->toFront (true);
            return;
        }
    }

    getWindows().add (new PluginWindow (processor, title, std::move (context)));
}

void PluginWindows::closeFor (AudioProcessor* processor)
{
    auto& windows = getWindows();

    for (int i = windows.size(); --i >= 0;)
        if (windows[i]->processor == processor)
            windows.remove (i);
}

void PluginWindows::closeAll()
{
    getWindows().clear();
}
