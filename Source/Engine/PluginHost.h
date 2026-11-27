#pragma once

#include <JuceHeader.h>
#include "ModGui.h"

/** Gestion des plugins tiers (VST3, Audio Unit, LV2 — et LADSPA sous Linux) :
    liste des plugins connus, scan, instanciation, fenêtres d'édition.

    Dans le modèle, un instrument ou un effet est décrit par un nœud :
      kind = "builtin" → preset = nom d'un instrument intégré
      kind = "plugin"  → desc = PluginDescription (XML), state = état base64,
                         pluginFiles = fichiers choisis pour les paramètres fichier (JSON uri → chemin,
                         relatif au dossier des fichiers du projet quand il y est rangé) */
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

    //==============================================================================
    // Fichiers des plugins (modèles, IR…) rangés avec le projet

    /** Dossier des fichiers de plugins du projet en cours (fourni par l'application). */
    std::function<juce::File()> getPluginFilesFolder;

    /** Copie `source` dans le dossier du projet (si elle n'y est pas), mémorise le choix dans `node`
        pour le paramètre `uri` et renvoie le fichier à donner au plugin. */
    juce::File importPluginFile (juce::ValueTree node, const juce::String& uri, const juce::File& source);

    /** Fichiers mémorisés dans `node`, en chemins absolus (relatifs à `folder`). */
    static std::map<juce::String, juce::File> getPluginFiles (const juce::ValueTree& node, const juce::File& folder);

    /** Contexte d'éditeur modgui pour le nœud `node` (bypass, fichiers). */
    ModGui::EditorContext makeEditorContext (juce::ValueTree node, juce::UndoManager* undo);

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
    void show (juce::AudioProcessor* processor, const juce::String& title, ModGui::EditorContext context = {});
    void closeFor (juce::AudioProcessor* processor);
    void closeAll();
}
