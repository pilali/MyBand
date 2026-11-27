#include "DrummerStyles.h"

using namespace juce;

namespace Drummer
{
    const std::vector<Style>& getStyles()
    {
        static const std::vector<Style> styles = []
        {
            std::vector<Style> s;

            {
                Style d;
                d.id = "leo"; d.name = "Léo"_u; d.genre = "Pop Rock";
                d.description = "Un jeu droit et solide, des fills toniques aux toms. Idéal pour la pop et le rock."_u;
                d.kit = "Batterie"; d.colour = Colour (0xffff9f0a); d.kind = Genre::popRock;
                d.feelMs = 2.0f; d.jitterMs = 6.0f; d.ghostNotes = 0.15f; d.kickBusy = 0.45f; d.openHat = 0.35f;
                d.fillBusy = 0.55f; d.percussionNote = 54;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "maya"; d.name = "Maya"; d.genre = "Funk & Soul";
                d.description = "Doubles-croches serrées, notes fantômes et grosse caisse syncopée. Ça groove."_u;
                d.kit = "Batterie Vintage"; d.colour = Colour (0xffbf5af2); d.kind = Genre::funk;
                d.swing = 0.12f; d.swing16 = true; d.feelMs = -1.0f; d.jitterMs = 4.0f; d.ghostNotes = 0.8f;
                d.kickBusy = 0.85f; d.openHat = 0.5f; d.fillBusy = 0.7f; d.percussionNote = 82;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "sam"; d.name = "Sam"; d.genre = "Hip-Hop";
                d.description = "Boom-bap nonchalant, très en arrière du temps, avec un swing de doubles-croches."_u;
                d.kit = "Boîte à rythmes 808"_u; d.colour = Colour (0xff64d2ff); d.kind = Genre::hipHop;
                d.swing = 0.35f; d.swing16 = true; d.feelMs = 9.0f; d.jitterMs = 5.0f; d.ghostNotes = 0.25f;
                d.kickBusy = 0.75f; d.openHat = 0.2f; d.fillBusy = 0.35f; d.electronicFills = true; d.percussionNote = 82;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "ines"; d.name = "Inès"_u; d.genre = "Électro / House"_u;
                d.description = "Grosse caisse à chaque temps, charleston ouvert sur les contretemps, montées en roulements."_u;
                d.kit = "Boîte à rythmes Électro"_u; d.colour = Colour (0xff30d158); d.kind = Genre::electro;
                d.feelMs = 0.0f; d.jitterMs = 1.0f; d.velocityJitter = 0.4f; d.ghostNotes = 0.0f; d.kickBusy = 0.2f;
                d.openHat = 0.9f; d.fillBusy = 0.6f; d.fourOnFloor = true; d.electronicFills = true; d.percussionNote = 39;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "hugo"; d.name = "Hugo"; d.genre = "Jazz";
                d.description = "Ride swing, charleston au pied sur 2 et 4, accompagnement léger à la caisse claire."_u;
                d.kit = "Batterie Jazz"; d.colour = Colour (0xff0a84ff); d.kind = Genre::jazz;
                d.feelMs = 3.0f; d.jitterMs = 7.0f; d.velocityJitter = 1.3f; d.ghostNotes = 0.5f; d.kickBusy = 0.3f;
                d.openHat = 0.0f; d.fillBusy = 0.4f; d.percussionNote = 0;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "nora"; d.name = "Nora"; d.genre = "Ballade / Folk";
                d.description = "Tout en retenue : cross-stick quand c'est doux, fills discrets, jeu posé."_u;
                d.kit = "Batterie Vintage"; d.colour = Colour (0xffff6482); d.kind = Genre::ballad;
                d.feelMs = 6.0f; d.jitterMs = 7.0f; d.ghostNotes = 0.1f; d.kickBusy = 0.25f; d.openHat = 0.15f;
                d.fillBusy = 0.3f; d.percussionNote = 54;
                s.push_back (d);
            }
            {
                Style d;
                d.id = "max"; d.name = "Max"; d.genre = "Hard Rock";
                d.description = "Frappe lourde sur la ride et les crashs, double pédale quand ça se complique."_u;
                d.kit = "Batterie"; d.colour = Colour (0xffff453a); d.kind = Genre::hardRock;
                d.feelMs = -2.0f; d.jitterMs = 4.0f; d.velocityJitter = 0.7f; d.ghostNotes = 0.05f; d.kickBusy = 0.7f;
                d.openHat = 0.2f; d.fillBusy = 0.8f; d.percussionNote = 56;
                s.push_back (d);
            }

            return s;
        }();

        return styles;
    }

    const Style& findStyle (const String& id)
    {
        for (auto& s : getStyles())
            if (s.id == id)
                return s;

        return getStyles().front();
    }

    StringArray getKitNames()
    {
        return { "Batterie", "Batterie Vintage", "Batterie Jazz", "Batterie Lo-Fi",
                 "Boîte à rythmes 808"_u, "Boîte à rythmes Électro"_u };
    }

    bool isDrumKit (const String& preset)
    {
        return getKitNames().contains (preset);
    }
}
