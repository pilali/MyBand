#pragma once

#include <JuceHeader.h>

/** Gestion des plugins tiers (VST3, Audio Unit, LV2 — et LADSPA sous Linux) :
    liste des plugins connus, scan, instanciation, fenêtres d'édition.

    Dans le modèle, un instrument ou un effet est décrit par un nœud :
      kind = "builtin" → preset = nom d'un instrument intégré
      kind = "plugin"  → desc = PluginDescription (XML), state = état base64 */
class PluginHost : private juce::ChangeListener
{
public:
    explicit PluginHost (juce::ApplicationProperties& props);
    ~PluginHost() override;

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;

    /** Crée et prépare le processeur décrit par `node` (INSTRUMENT ou PLUGIN). */
    std::unique_ptr<juce::AudioProcessor> createProcessor (const juce::ValueTree& node,
                                                           double sampleRate, int blockSize,
                                                           juce::String& error);

    /** Clé identifiant le type de processeur (sans son état) pour savoir s'il faut le recréer. */
    static juce::String getProcessorKey (const juce::ValueTree& node);

    static juce::ValueTree makeBuiltinNode (const juce::Identifier& type, const juce::String& preset);
    static juce::ValueTree makePluginNode (const juce::Identifier& type, const juce::PluginDescription&);
    static juce::String getDisplayName (const juce::ValueTree& node);

    juce::Array<juce::PluginDescription> getInstruments() const;
    juce::Array<juce::PluginDescription> getEffects() const;

    /** Ajoute à `menu` les plugins par fabricant, avec des IDs à partir de `firstId`. */
    static void addPluginsToMenu (juce::PopupMenu& menu, const juce::Array<juce::PluginDescription>&, int firstId);

    /** Ouvre la fenêtre de gestion/scan des plugins. */
    void showPluginManager();

    juce::String getFormatsDescription() const;

private:
    juce::ApplicationProperties& properties;
    std::unique_ptr<juce::DocumentWindow> managerWindow;

    juce::FileSearchPath getLv2SearchPaths (juce::AudioPluginFormat&) const;
    void loadLv2SearchPaths();
    void updateModGuiSearchPaths();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
};

//==============================================================================
/** Fenêtres flottantes contenant l'interface graphique des plugins. */
namespace PluginWindows
{
    /** Accès au bypass de MyBand pour un effet (relié au footswitch des modgui). */
    struct BypassAccess
    {
        std::function<bool()> get;
        std::function<void (bool)> set;
    };

    void show (juce::AudioProcessor* processor, const juce::String& title, BypassAccess bypass = {});
    void closeFor (juce::AudioProcessor* processor);
    void closeAll();
}
