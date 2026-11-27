#pragma once

#include <JuceHeader.h>

// Le CMake les définit ; le projet Android (généré par le Projucer) passe par ProjectInfo.
#ifndef JUCE_APPLICATION_NAME_STRING
 #define JUCE_APPLICATION_NAME_STRING ProjectInfo::projectName
#endif
#ifndef JUCE_APPLICATION_VERSION_STRING
 #define JUCE_APPLICATION_VERSION_STRING ProjectInfo::versionString
#endif

/** Différences entre le bureau (macOS, Windows, Linux) et les appareils mobiles (Android). */
namespace Platform
{
   #if JUCE_ANDROID || JUCE_IOS
    constexpr bool isMobile = true;
   #else
    constexpr bool isMobile = false;
   #endif

    /** Dossier de travail de MyBand : morceaux, enregistrements, boucles, exports.
        Bureau : ~/Musique/MyBand. Android : le dossier privé de l'application (le stockage
        partagé n'y est accessible qu'à travers le sélecteur de documents du système). */
    inline juce::File getUserFolder()
    {
       #if JUCE_ANDROID
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("MyBand");
       #else
        return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("MyBand");
       #endif
    }

   #if JUCE_MODULE_AVAILABLE_juce_gui_basics
    /** Appui long au doigt (écrans tactiles) : appelle `action` si le doigt reste posé
        sans bouger pendant ~0,5 s. Remplace le clic droit pour ouvrir les menus contextuels.
        À appeler depuis mouseDown ; sans effet avec une souris. */
    inline void armLongPress (juce::Component& component, const juce::MouseEvent& e, std::function<void()> action)
    {
        if (! e.source.isTouch())
            return;

        const auto sourceIndex = e.source.getIndex();
        const auto downTime = e.eventTime;
        const auto start = e.getScreenPosition();

        juce::Timer::callAfterDelay (500, [safe = juce::Component::SafePointer<juce::Component> (&component),
                                           sourceIndex, downTime, start, action = std::move (action)]
        {
            auto* source = juce::Desktop::getInstance().getMouseSource (sourceIndex);

            if (safe == nullptr || source == nullptr || ! source->isDragging())   // doigt levé entre-temps
                return;

            // même appui (pas un nouveau toucher), et le doigt n'a presque pas bougé
            if (source->getLastMouseDownTime() != downTime || source->getScreenPosition().getDistanceFrom (start.toFloat()) > 10.0f)
                return;

            action();
        });
    }
   #endif
}
