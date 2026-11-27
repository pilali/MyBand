// Tests du batteur virtuel : affiche les grooves en grille et vérifie des invariants.
// Usage : MyBandTests [--quiet]

#include <JuceHeader.h>
#include "Utf8.h"
#include "Drummer/DrummerGenerator.h"
#include "Engine/Limiter.h"
#include "Model/SongSections.h"

using namespace juce;

namespace
{
    int failures = 0;

    void check (bool condition, const String& what)
    {
        if (! condition)
        {
            ++failures;
            std::cout << "  ÉCHEC : "_u << what << std::endl;
        }
    }

    char symbolFor (const NoteData& n)
    {
        switch (n.pitch)
        {
            case 36: return 'K';
            case 37: return 'r';
            case 38: return n.velocity < 50 ? 'g' : 'S';
            case 39: return 'C';
            case 42: return 'x';
            case 44: return 'p';
            case 46: return 'O';
            case 49: return '*';
            case 51: case 53: return 'R';
            case 43: case 45: case 47: case 50: return 'T';
            default: return 'P';
        }
    }

    /** Une ligne par famille d'instruments, une colonne par double-croche. */
    void printGrid (const std::vector<NoteData>& notes, const Drummer::Meter& meter, int bars)
    {
        const char* rows[] = { "Cymb ", "Perc ", "Toms ", "Caisse", "GC   " };
        auto rowOf = [] (int pitch)
        {
            if (pitch == 42 || pitch == 44 || pitch == 46 || pitch == 49 || pitch == 51 || pitch == 53) return 0;
            if (pitch == 43 || pitch == 45 || pitch == 47 || pitch == 50) return 2;
            if (pitch == 37 || pitch == 38 || pitch == 39) return 3;
            if (pitch == 36) return 4;
            return 1;
        };

        const int cols = meter.bar16 * bars;
        std::vector<std::string> grid (5, std::string ((size_t) cols, '.'));

        for (int b = 0; b < bars; ++b)
            for (auto& p : meter.pulses)
                for (auto& line : grid)
                    if (line[(size_t) (b * meter.bar16 + p.start)] == '.')
                        line[(size_t) (b * meter.bar16 + p.start)] = ':';

        for (auto& n : notes)
        {
            const int col = (int) std::round (n.start * 4.0);
            if (col >= 0 && col < cols)
            {
                auto& cell = grid[(size_t) rowOf (n.pitch)][(size_t) col];
                if (cell == '.' || cell == ':' || n.pitch == 49 || n.pitch == 36)
                    cell = symbolFor (n);
            }
        }

        for (int r = 0; r < 5; ++r)
        {
            std::string line;
            for (int b = 0; b < bars; ++b)
                line += "|" + grid[(size_t) r].substr ((size_t) (b * meter.bar16), (size_t) meter.bar16);
            std::cout << "    " << rows[r] << " " << line << "|" << std::endl;
        }
    }

    bool hasNoteNear (const std::vector<NoteData>& notes, int pitch, double beat, double tolerance = 0.12)
    {
        for (auto& n : notes)
            if (n.pitch == pitch && std::abs (n.start - beat) <= tolerance)
                return true;
        return false;
    }

    int countInRange (const std::vector<NoteData>& notes, std::initializer_list<int> pitches, double from, double to)
    {
        int count = 0;
        for (auto& n : notes)
            if (n.start >= from && n.start < to)
                for (int p : pitches)
                    if (n.pitch == p) ++count;
        return count;
    }

    void runCase (const String& styleId, int num, int den, bool print)
    {
        const auto& style = Drummer::findStyle (styleId);
        auto params = Drummer::Params::defaultsFor (style);
        params.seed = 42;
        params.fills = 0.55f;
        const auto meter = Drummer::Meter::analyse (num, den);
        const double bpb = meter.beatsPerBar();
        const int bars = 4;
        const double tempo = 100.0;

        std::cout << style.name << " (" << style.genre << ") en " << num << "/" << den << std::endl;

        // grille lisible : sans humanisation ni swing
        auto display = params;
        display.humanize = 0.0f;
        display.swing = 0.0f;
        display.feel = 0.0f;
        auto quantised = Drummer::generate (display, num, den, tempo, 0.0, bars * bpb);
        if (print)
            printGrid (quantised, meter, bars);

        // invariants sur la version humanisée
        auto notes = Drummer::generate (params, num, den, tempo, 0.0, bars * bpb);
        auto again = Drummer::generate (params, num, den, tempo, 0.0, bars * bpb);

        check (! notes.empty(), "aucune note générée"_u);
        check (notes.size() == again.size(), "génération non déterministe"_u);

        for (size_t i = 0; i < jmin (notes.size(), again.size()); ++i)
            check (notes[i].pitch == again[i].pitch && notes[i].start == again[i].start
                     && notes[i].velocity == again[i].velocity, "génération non déterministe"_u);

        for (auto& n : notes)
        {
            check (n.start >= 0.0 && n.start < bars * bpb, "note hors de la région"_u);
            check (n.velocity >= 1 && n.velocity <= 127, "vélocité invalide"_u);
            check (n.length > 0.0, "longueur nulle");
        }

        // grosse caisse sur le premier temps de chaque mesure (sauf jazz : grosse caisse plume)
        for (int b = 0; b < bars; ++b)
            check (hasNoteNear (quantised, 36, b * bpb, 0.01), "pas de grosse caisse sur le temps 1 de la mesure " + String (b + 1));

        // fill dans la dernière mesure (fin de phrase de 4 mesures), crash au début de la suivante
        const double lastBar = (bars - 1) * bpb;
        const int fillNotes = countInRange (quantised, { 38, 43, 45, 47, 50 }, lastBar + bpb / 2, bars * bpb);
        const int earlierNotes = countInRange (quantised, { 38, 43, 45, 47, 50 }, bpb / 2, bpb);
        check (fillNotes > earlierNotes, "pas de fill audible en fin de phrase (" + String (fillNotes) + " vs " + String (earlierNotes) + ")");

        auto next = Drummer::generate (display, num, den, tempo, bars * bpb, bars * bpb);
        check (hasNoteNear (next, 49, 0.0, 0.05), "pas de crash au début de la phrase suivante"_u);

        std::cout << "    " << notes.size() << " notes sur " << bars << " mesures" << std::endl << std::endl;
    }
}

int main (int argc, char** argv)
{
    const bool quiet = argc > 1 && String (argv[1]) == "--quiet";

    std::cout << "Légende : K grosse caisse, S caisse claire, g note fantôme, r cross-stick, C clap, x charleston,"_u
              << " O charleston ouvert, p charleston au pied, R ride, * crash, T tom, P percussion" << std::endl << std::endl;

    // tous les batteurs en 4/4
    for (auto& s : Drummer::getStyles())
        runCase (s.id, 4, 4, ! quiet);

    // signatures
    for (auto [num, den] : std::vector<std::pair<int, int>> { { 3, 4 }, { 6, 8 }, { 7, 4 }, { 5, 4 }, { 7, 8 }, { 12, 8 }, { 2, 2 } })
        runCase ("leo", num, den, ! quiet);

    runCase ("hugo", 3, 4, ! quiet);
    runCase ("maya", 7, 8, ! quiet);

    // région commençant en milieu de morceau et pas sur une mesure
    {
        Drummer::Params p;
        auto notes = Drummer::generate (p, 4, 4, 120.0, 6.0, 10.0);
        for (auto& n : notes)
            check (n.start >= 0.0 && n.start < 10.0, "région décalée : note hors limites"_u);
        check (! notes.empty(), "région décalée vide"_u);
    }

    // une nouvelle « variation » (graine) change le jeu
    {
        Drummer::Params a, b;
        a.complexity = b.complexity = 0.8f;
        b.seed = 7;
        auto na = Drummer::generate (a, 4, 4, 120.0, 0.0, 16.0);
        auto nb = Drummer::generate (b, 4, 4, 120.0, 0.0, 16.0);
        bool different = na.size() != nb.size();
        for (size_t i = 0; ! different && i < na.size(); ++i)
            different = na[i].pitch != nb[i].pitch || na[i].start != nb[i].start;
        check (different, "changer la graine ne change rien");
    }

    // limiteur automatique : plafond jamais dépassé, signal calme intact (au retard près)
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Limiter lim (0.891f, 1.5, 80.0);
        lim.prepare (sr);
        const int n = (int) sr * 2, latency = lim.getLatency();
        std::vector<float> l ((size_t) n), r ((size_t) n), ref ((size_t) n);
        Random rng (42);

        for (int i = 0; i < n; ++i)
        {
            const bool loud = i > n / 4 && i < n / 2;
            const float spike = (loud && i % 3000 == 0) ? 4.0f : 0.0f;
            ref[(size_t) i] = 0.3f * std::sin ((float) i * 0.05f);
            l[(size_t) i] = ref[(size_t) i] * (loud ? 5.0f : 1.0f) + spike;
            r[(size_t) i] = (rng.nextFloat() - 0.5f) * (loud ? 3.0f : 0.1f);
        }

        for (int pos = 0; pos < n; pos += 512)
            lim.process (l.data() + pos, r.data() + pos, std::min (512, n - pos));

        float peak = 0.0f, quietError = 0.0f;
        for (int i = 0; i < n; ++i)
            peak = std::max ({ peak, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
        for (int i = latency; i < n / 4; ++i)
            quietError = std::max (quietError, std::abs (l[(size_t) i] - ref[(size_t) (i - latency)]));

        check (peak <= 0.891f + 1.0e-6f, "limiteur : plafond dépassé (" + String (peak) + ")");
        check (quietError < 1.0e-6f, "limiteur : signal calme modifié (" + String (quietError) + ")");

        // retour au gain unité après la partie forte
        float tailError = 0.0f;
        for (int i = n - n / 8; i < n; ++i)
            tailError = std::max (tailError, std::abs (l[(size_t) i] - ref[(size_t) (i - latency)]));
        check (tailError < 1.0e-3f, "limiteur : le gain ne revient pas à l'unité"_u);
    }

    // parties du morceau
    {
        namespace SS = SongSections;
        Project p;
        check (SS::getNumSections (p) == 1 && SS::getBars (SS::getSection (p, 0)) == 8, "nouveau morceau : une partie de 8 mesures");
        check (std::abs (SS::getSongEndBeat (p) - 32.0) < 1e-9, "nouveau morceau : 32 temps");

        auto track = p.addTrack (TrackTypes::midi, "T", "Piano");
        auto mk = [&] (double start, double len, int pitch)
        {
            return p.addMidiRegion (track, start, len, String (pitch), { { pitch, 0.0, 1.0, 100 } });
        };
        auto find = [&] (int pitch)
        {
            for (auto r : track)
                if (r.hasType (IDs::REGION) && r[IDs::name].toString() == String (pitch))
                    return r;
            return ValueTree();
        };
        auto countRegions = [&] (const String& name = {})
        {
            int n = 0;
            for (auto r : track)
                n += r.hasType (IDs::REGION) && (name.isEmpty() || r[IDs::name].toString() == name) ? 1 : 0;
            return n;
        };
        auto near = [] (double a, double b) { return std::abs (a - b) < 1e-9; };
        auto nameOf = [&] (int i) { return SS::getSection (p, i)[IDs::name].toString(); };

        // A (4 mesures) + B (4 mesures), une région dans chacune
        SS::setBars (p, 0, 4);
        SS::addSection (p);
        check (SS::getNumSections (p) == 2 && nameOf (1) == "Partie B", "ajout : Partie B");
        check (SS::getSelectedIndex (p) == 1, "ajout : la nouvelle partie est choisie");
        check (SS::getBars (SS::getSection (p, 1)) == 8, "ajout : 8 mesures par défaut"_u);
        SS::setBars (p, 1, 4);
        check (SS::getSelectedIndex (p) == 1 && near (p.state[IDs::cycleEnd], 32.0), "longueur : le cycle suit la partie choisie");
        mk (0.0, 16.0, 60);
        mk (16.0, 16.0, 62);

        // dupliquer A : A, C, B
        SS::duplicateSection (p, 0);
        check (SS::getNumSections (p) == 3 && nameOf (1) == "Partie C", "duplication : Partie C insérée après A"_u);
        check (countRegions() == 3 && near (find (62)[IDs::start], 32.0), "duplication : B décalée d'une partie"_u);
        check (SS::getSelectedIndex (p) == 1 && near (p.state[IDs::cycleStart], 16.0), "duplication : la copie est choisie");

        // déplacer B en tête : B, A, C
        SS::moveSection (p, 2, 0);
        check (nameOf (0) == "Partie B", "déplacement : B en tête"_u);
        check (near (find (62)[IDs::start], 0.0), "déplacement : la région de B suit"_u);
        check (SS::getSelectedIndex (p) == 2, "déplacement : C reste choisie, cycle recalé"_u);

        // supprimer A (au milieu) : B, C ; la copie de A recule
        const int before = countRegions();
        SS::deleteSection (p, 1);
        check (SS::getNumSections (p) == 2 && countRegions() == before - 1, "suppression : partie et contenu retirés"_u);
        check (near (SS::getSongEndBeat (p), 32.0), "suppression : le morceau raccourcit");

        // raccourcir B à 2 mesures : sa région est rognée, C recule
        SS::setBars (p, 0, 2);
        check (near (find (62)[IDs::length], 8.0), "longueur : région rognée à la fin de la partie raccourcie"_u);
        check (near (find (60)[IDs::start], 8.0), "longueur : la partie suivante recule"_u);

        // une région à cheval est coupée à la limite quand les parties changent de place
        mk (4.0, 8.0, 64);   // à cheval sur B | C
        SS::moveSection (p, 1, 0);
        check (countRegions ("64") == 2, "déplacement : région à cheval coupée en deux"_u);
        check (nameOf (0) == "Partie C", "déplacement : C en tête"_u);

        // annuler restaure l'état précédent
        p.undo.undo();
        check (nameOf (0) == "Partie B" && countRegions ("64") == 1, "annuler le déplacement"_u);

        // l'allongement automatique suit le contenu qui dépasse
        SongSections::AutoExtender extender (p);
        const double end = SS::getSongEndBeat (p);
        mk (end, 6.0, 66);
        check (near (SS::getSongEndBeat (p), end + 8.0), "allongement : la dernière partie couvre la nouvelle région"_u);

        // un ancien morceau sans parties : une partie couvre tout le contenu
        Project old;
        old.state.getChildWithName (IDs::SECTIONS).removeAllChildren (nullptr);
        auto t2 = old.addTrack (TrackTypes::midi, "T", "Piano");
        old.addMidiRegion (t2, 40.0, 10.0, "x");
        SS::ensureSections (old);
        check (SS::getNumSections (old) == 1 && SS::getBars (SS::getSection (old, 0)) == 13, "ancien morceau : partie de 13 mesures");
    }

    std::cout << (failures == 0 ? "TOUS LES TESTS PASSENT" : String (failures) + " ÉCHEC(S)"_u) << std::endl;
    return failures == 0 ? 0 : 1;
}
