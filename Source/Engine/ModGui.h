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

    /** Crée l'éditeur modgui de `processor`, ou nullptr s'il n'en a pas.
        `getBypass`/`setBypass` relient le footswitch de la pédale au bypass de MyBand (facultatifs). */
    std::unique_ptr<juce::AudioProcessorEditor> createEditor (juce::AudioProcessor& processor,
                                                              std::function<bool()> getBypass = {},
                                                              std::function<void (bool)> setBypass = {});

    /** Reçoit les messages des pages modgui (journal JS, erreurs, taille) : pour les tests. */
    void setLogger (std::function<void (const juce::String&)> logger);

    /** Description JSON du plugin au format de mod-ui (pour les tests). */
    juce::String getEffectJson (const juce::String& uri);
}
