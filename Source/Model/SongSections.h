#pragma once

#include "Project.h"

/** Parties du morceau, façon GarageBand iOS.

    Le morceau est découpé en parties (SECTION, longueur en mesures) qui se suivent
    à partir de la mesure 1. Un nouveau morceau commence avec une seule partie de
    8 mesures. Chaque opération (longueur, ajout, duplication, suppression,
    déplacement) emporte les régions de la partie : les régions à cheval sur une
    limite sont d'abord coupées à cette limite.

    Choisir une partie revient à régler le cycle sur elle : la lecture tourne en
    boucle sur la partie. « Toutes les parties » coupe le cycle. */
namespace SongSections
{
    constexpr int defaultBars = 8;
    constexpr int maxBars = 999;

    juce::ValueTree getSections (const Project&);
    int getNumSections (const Project&);
    juce::ValueTree getSection (const Project&, int index);
    int indexOf (const Project&, const juce::ValueTree& section);

    int getBars (const juce::ValueTree& section);
    double getStartBeat (const Project&, int index);
    double getEndBeat (const Project&, int index);
    double getLengthBeats (const Project&, int index);
    double getSongEndBeat (const Project&);
    int getFirstBar (const Project&, int index);   // numéro de mesure (à partir de 1)
    juce::Colour sectionColour (int index);

    /** Partie contenant ce temps (la dernière au-delà de la fin), -1 s'il n'y en a pas. */
    int indexAtBeat (const Project&, double beat);

    /** Crée la première partie si le morceau n'en a pas : 8 mesures, ou de quoi couvrir
        le contenu d'un morceau existant. Sans annulation. */
    void ensureSections (Project&);

    /** Partie choisie (cycle réglé exactement sur elle), -1 pour « Toutes les parties ». */
    int getSelectedIndex (const Project&);
    void select (Project&, int index);   // -1 : toutes les parties

    // Opérations, avec annulation (chacune ouvre sa propre transaction)
    void setBars (Project&, int index, int bars);
    void addSection (Project&);
    void duplicateSection (Project&, int index);
    void deleteSection (Project&, int index);
    void moveSection (Project&, int from, int to);
    void renameSection (Project&, int index, const juce::String& name);

    /** Allonge la dernière partie quand du contenu dépasse la fin du morceau
        (enregistrement, boucle déposée, région étirée…). */
    class AutoExtender : private juce::ValueTree::Listener
    {
    public:
        explicit AutoExtender (Project&);
        ~AutoExtender() override;

    private:
        Project& project;
        void check (const juce::ValueTree& region);
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    };
}
