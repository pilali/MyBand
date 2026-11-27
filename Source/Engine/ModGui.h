#pragma once

#include <JuceHeader.h>

/** Interfaces modgui (MOD Devices) des plugins LV2.

    Un modgui est une interface HTML/CSS/JavaScript décrite dans le .ttl du plugin
    (modgui:gui). On l'affiche dans un WebBrowserComponent avec le moteur modgui.js de mod-ui
    (embarqué dans Resources/modgui), et on relie ses contrôles aux paramètres du plugin. */
namespace ModGui
{
    /** Vrai si cette plate-forme sait afficher les modgui (navigateur intégré disponible). */
    bool isSupported();

    /** Dossiers où chercher les plugins LV2 (mêmes que ceux du scan). */
    void setSearchPaths (const juce::FileSearchPath& paths);

    /** Vrai si le plugin LV2 d'URI `uri` possède une interface modgui. */
    bool hasModGui (const juce::String& uri);

    /** Vrai si `processor` est un plugin LV2 doté d'un modgui. */
    bool hasModGui (juce::AudioProcessor& processor);

    /** Ce que l'éditeur modgui peut demander à MyBand (tout est facultatif). */
    struct EditorContext
    {
        /** Bypass de l'effet dans MyBand (relié au footswitch de la pédale). */
        std::function<bool()> getBypass;
        std::function<void (bool)> setBypass;

        /** Dossier où sont rangés les fichiers des plugins du projet (modèles, IR…). */
        std::function<juce::File()> getFilesFolder;

        /** Copie `source` dans le dossier du projet si besoin, mémorise le choix pour le
            paramètre `uri` et renvoie le fichier à donner au plugin. */
        std::function<juce::File (const juce::String& uri, const juce::File& source)> importFile;

        /** Test automatique : la page choisit le premier fichier de chaque liste. */
        bool selfTest = false;
    };

    /** Crée l'éditeur modgui de `processor`, ou nullptr s'il n'en a pas. */
    std::unique_ptr<juce::AudioProcessorEditor> createEditor (juce::AudioProcessor& processor, EditorContext context = {});

    /** Envoie au plugin LV2 la valeur d'un paramètre fichier (patch:Set d'un atom:Path). */
    bool sendPathParameter (juce::AudioProcessor& processor, const juce::String& uri, const juce::File& file);

    /** Paramètres fichier (patch:writable de type atom:Path) du plugin, avec leurs types MOD. */
    std::map<juce::String, juce::String> getPathParameters (juce::AudioProcessor& processor);

    /** Reçoit les messages des pages modgui (journal JS, erreurs, taille) : pour les tests. */
    void setLogger (std::function<void (const juce::String&)> logger);

    /** Description JSON du plugin au format de mod-ui (pour les tests). */
    juce::String getEffectJson (const juce::String& uri);
}
