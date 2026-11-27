#include "PluginHost.h"
#include "Utf8.h"
#include "BuiltinInstrument.h"
#include "Model/Ids.h"

using namespace juce;

PluginHost::PluginHost (ApplicationProperties& props) : properties (props)
{
    formatManager.addDefaultFormats();

    if (auto xml = properties.getUserSettings()->getXmlValue ("knownPlugins"))
        knownPlugins.recreateFromXml (*xml);

    knownPlugins.addChangeListener (this);
}

PluginHost::~PluginHost()
{
    knownPlugins.removeChangeListener (this);
    PluginWindows::closeAll();
}

void PluginHost::changeListenerCallback (ChangeBroadcaster*)
{
    if (auto xml = knownPlugins.createXml())
    {
        properties.getUserSettings()->setValue ("knownPlugins", xml.get());
        properties.saveIfNeeded();
    }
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
    return proc;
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
    class PluginWindow : public DocumentWindow
    {
    public:
        PluginWindow (AudioProcessor* p, const String& title)
            : DocumentWindow (title, Colour (0xff2c2c2e), DocumentWindow::closeButton),
              processor (p)
        {
            AudioProcessorEditor* editor = processor->hasEditor() ? processor->createEditorIfNeeded() : nullptr;

            if (editor == nullptr)
                editor = new GenericAudioProcessorEditor (*processor);

            setContentOwned (editor, true);
            setUsingNativeTitleBar (true);
            setResizable (editor->isResizable(), false);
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

void PluginWindows::show (AudioProcessor* processor, const String& title)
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

    getWindows().add (new PluginWindow (processor, title));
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
