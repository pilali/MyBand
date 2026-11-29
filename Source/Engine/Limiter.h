#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

/** Limiteur stéréo à anticipation (lookahead), sans réglage pour l'utilisateur.

    Le gain nécessaire pour qu'aucun échantillon ne dépasse le plafond est calculé
    à l'avance : maintien du minimum sur la fenêtre d'anticipation, puis moyenne
    glissante sur la même fenêtre. La réduction de gain démarre donc en douceur et
    atteint exactement la valeur voulue au moment où la crête sort du retard :
    le plafond n'est jamais dépassé, sans écrêtage ni déformation.

    Aucune allocation : les tampons ont une taille fixe, ce qui permet de changer
    de fréquence d'échantillonnage depuis le thread audio. */
class Limiter
{
public:
    /** ceiling : plafond linéaire ; lookaheadMs : anticipation (et latence) ; releaseMs : retour au gain unité. */
    Limiter (float ceilingLinear, double lookahead, double release)
        : ceiling (ceilingLinear), lookaheadMs (lookahead), releaseMs (release) {}

    void prepare (double sampleRate)
    {
        if (sampleRate <= 0.0 || std::abs (sampleRate - preparedRate) < 0.5)
            return;

        preparedRate = sampleRate;
        window = juce::jlimit (1, maxWindow, (int) std::round (sampleRate * lookaheadMs / 1000.0));
        releaseCoeff = (float) (1.0 - std::exp (-1.0 / (sampleRate * releaseMs / 1000.0)));
        reset();
    }

    void reset()
    {
        delayL.fill (0.0f);
        delayR.fill (0.0f);
        held.fill (1.0f);
        dequeValue.fill (1.0f);
        dequeIndex.fill (0);
        dequeHead = dequeTail = 0;
        pos = 0;
        counter = 0;
        released = 1.0f;
        boxSum = (double) window;
    }

    /** Latence introduite, en échantillons. */
    int getLatency() const noexcept   { return window - 1; }

    void process (float* left, float* right, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = left[i], r = right[i];
            const float peak = std::max (std::abs (l), std::abs (r));
            const float needed = peak > ceiling ? ceiling / peak : 1.0f;

            // attaque immédiate, relâchement exponentiel
            released = std::min (needed, released + (1.0f - released) * releaseCoeff);

            // minimum glissant sur la fenêtre (file monotone)
            while (dequeTail != dequeHead && dequeValue[(size_t) ((dequeTail - 1) & mask)] >= released)
                --dequeTail;
            dequeValue[(size_t) (dequeTail & mask)] = released;
            dequeIndex[(size_t) (dequeTail & mask)] = counter;
            ++dequeTail;
            while (dequeIndex[(size_t) (dequeHead & mask)] <= counter - window)
                ++dequeHead;
            const float windowMin = dequeValue[(size_t) (dequeHead & mask)];

            // moyenne glissante du minimum : rampe douce vers la réduction nécessaire
            const int slot = pos % window;
            boxSum += (double) windowMin - (double) held[(size_t) slot];
            held[(size_t) slot] = windowMin;
            const float gain = std::min (1.0f, (float) (boxSum / window));

            // retard de window - 1 échantillons
            const int delayed = (pos + 1) % window;
            const float outL = (window > 1 ? delayL[(size_t) delayed] : l);
            const float outR = (window > 1 ? delayR[(size_t) delayed] : r);
            delayL[(size_t) slot] = l;
            delayR[(size_t) slot] = r;

            left[i] = juce::jlimit (-ceiling, ceiling, outL * gain);
            right[i] = juce::jlimit (-ceiling, ceiling, outR * gain);

            pos = (pos + 1) % window;
            ++counter;

            // limite la dérive de la somme flottante
            if ((counter & 0xffff) == 0)
            {
                boxSum = 0.0;
                for (int k = 0; k < window; ++k)
                    boxSum += held[(size_t) k];
            }
        }
    }

private:
    static constexpr int maxWindow = 1024;          // 5 ms à 192 kHz
    static constexpr int mask = maxWindow * 2 - 1;  // file monotone : puissance de deux > window

    float ceiling;
    double lookaheadMs, releaseMs;
    double preparedRate = 0.0;
    int window = 1;
    float releaseCoeff = 0.001f;

    std::array<float, maxWindow> delayL {}, delayR {}, held {};
    std::array<float, maxWindow * 2> dequeValue {};
    std::array<juce::int64, maxWindow * 2> dequeIndex {};
    juce::int64 dequeHead = 0, dequeTail = 0, counter = 0;
    int pos = 0;
    float released = 1.0f;
    double boxSum = 1.0;
};
