#include "DrummerGenerator.h"

using namespace juce;

namespace Drummer
{
//==============================================================================
Params Params::fromRegion (const ValueTree& r)
{
    Params p;
    p.style      = r.getProperty (IDs::drummer, "leo").toString();
    p.complexity = (float) (double) r.getProperty (IDs::complexity, p.complexity);
    p.loudness   = (float) (double) r.getProperty (IDs::loudness, p.loudness);
    p.fills      = (float) (double) r.getProperty (IDs::fills, p.fills);
    p.swing      = (float) (double) r.getProperty (IDs::swing, p.swing);
    p.feel       = (float) (double) r.getProperty (IDs::feel, p.feel);
    p.humanize   = (float) (double) r.getProperty (IDs::humanize, p.humanize);
    p.percussion = (bool) r.getProperty (IDs::percussion, p.percussion);
    p.cymbal     = (int) r.getProperty (IDs::cymbal, p.cymbal);
    p.seed       = (int) r.getProperty (IDs::seed, p.seed);
    return p;
}

void Params::writeTo (ValueTree& r, UndoManager* um) const
{
    r.setProperty (IDs::drummer, style, um);
    r.setProperty (IDs::complexity, complexity, um);
    r.setProperty (IDs::loudness, loudness, um);
    r.setProperty (IDs::fills, fills, um);
    r.setProperty (IDs::swing, swing, um);
    r.setProperty (IDs::feel, feel, um);
    r.setProperty (IDs::humanize, humanize, um);
    r.setProperty (IDs::percussion, percussion, um);
    r.setProperty (IDs::cymbal, cymbal, um);
    r.setProperty (IDs::seed, seed, um);
}

Params Params::defaultsFor (const Style& s)
{
    Params p;
    p.style = s.id;
    p.swing = s.swing;

    switch (s.kind)
    {
        case Genre::funk:     p.complexity = 0.6f;  p.loudness = 0.6f;  break;
        case Genre::hipHop:   p.complexity = 0.45f; p.loudness = 0.65f; p.fills = 0.3f; break;
        case Genre::electro:  p.complexity = 0.5f;  p.loudness = 0.7f;  break;
        case Genre::jazz:     p.complexity = 0.5f;  p.loudness = 0.45f; p.fills = 0.35f; break;
        case Genre::ballad:   p.complexity = 0.3f;  p.loudness = 0.4f;  p.fills = 0.35f; break;
        case Genre::hardRock: p.complexity = 0.55f; p.loudness = 0.85f; p.fills = 0.6f; break;
        case Genre::popRock:
        default:              break;
    }

    return p;
}

//==============================================================================
Meter Meter::analyse (int numerator, int denominator)
{
    Meter m;
    m.numerator = jlimit (1, 32, numerator);
    m.denominator = denominator;

    const int unit = jmax (1, 16 / jlimit (1, 16, denominator));   // une unité de la signature en doubles-croches
    m.bar16 = m.numerator * unit;

    std::vector<int> lengths;

    if (denominator >= 8 && m.numerator % 3 == 0)
    {
        // mesure composée : groupes de trois croches
        m.compound = true;
        for (int i = 0; i < m.numerator / 3; ++i)
            lengths.push_back (3 * unit);
    }
    else if (denominator >= 8)
    {
        // 5/8, 7/8, 11/8… : groupes de 2 terminés par un groupe de 3
        int n = m.numerator;
        while (n > 0)
        {
            const int g = (n == 3) ? 3 : 2;
            lengths.push_back (g * unit);
            n -= g;
        }
    }
    else
    {
        for (int i = 0; i < m.numerator; ++i)
            lengths.push_back (unit);
    }

    // regroupement des pulsations en cellules de 2 ou 3 (appui, contretemps, [faible])
    std::vector<int> cells;
    int n = (int) lengths.size();
    if (n <= 3)
        cells.push_back (n);
    else
        while (n > 0)
        {
            const int c = (n == 3) ? 3 : 2;
            cells.push_back (c);
            n -= c;
        }

    int pos = 0, index = 0;
    for (int c : cells)
        for (int k = 0; k < c; ++k)
        {
            Pulse p;
            p.start = pos;
            p.length = lengths[(size_t) index++];
            p.role = k == 0 ? 'K' : (k == 1 ? 'S' : 'X');
            pos += p.length;
            m.pulses.push_back (p);
        }

    return m;
}

//==============================================================================
namespace
{
    namespace GM
    {
        constexpr int kick = 36, sideStick = 37, snare = 38, clap = 39, floorTom = 43, hatClosed = 42,
                      hatPedal = 44, lowTom = 45, hatOpen = 46, midTom = 47, crash = 49, highTom = 50,
                      ride = 51, rideBell = 53;
    }

    /** Générateur pseudo-aléatoire déterministe (splitmix64). */
    struct Rng
    {
        explicit Rng (uint64 seed) : state (seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}

        uint64 next()
        {
            uint64 z = (state += 0x9E3779B97F4A7C15ull);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return z ^ (z >> 31);
        }

        float uniform()                     { return (float) (next() >> 40) / (float) (1 << 24); }
        float uniform (float a, float b)    { return a + (b - a) * uniform(); }
        bool chance (float p)               { return uniform() < p; }
        int range (int n)                   { return n <= 0 ? 0 : (int) (next() % (uint64) n); }

        float gauss()
        {
            const float u1 = jmax (1.0e-6f, uniform()), u2 = uniform();
            return std::sqrt (-2.0f * std::log (u1)) * std::cos (MathConstants<float>::twoPi * u2);
        }

        uint64 state;
    };

    uint64 mix (uint64 a, uint64 b) { return a * 1000003ull ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2)); }

    enum class Kind { kick, snare, cymbal, tom, perc };

    struct Hit
    {
        double pos;      // en doubles-croches depuis le début de la mesure
        int note;
        float velocity;  // 0..1 avant application de la nuance
        Kind kind;
        double length = 0.1;
        bool inFill = false;
        float fillProgress = 0.0f;
    };

    /** Éléments du groove fixés pour toute la région (un batteur répète son motif). */
    struct Template
    {
        std::vector<int> kickExtras, ghosts, openHats;
        std::vector<bool> kickOnKPulse;
        std::vector<double> jazzComp;
        std::array<float, 64> microMs {};   // micro-placement propre à chaque position
        int fillType = 0;
    };

    class Generator
    {
    public:
        Generator (const Params& p, const Meter& m, double t)
            : params (p), style (findStyle (p.style)), meter (m), tempo (t)
        {
            c = jlimit (0.0f, 1.0f, p.complexity);
            loud = jlimit (0.0f, 1.0f, p.loudness);
            phraseLength = p.fills < 0.3f ? 8 : 4;
            buildTemplate();
        }

        std::vector<NoteData> run (double regionStart, double regionLength)
        {
            std::vector<NoteData> notes;
            const double bpb = meter.beatsPerBar();
            const double regionEnd = regionStart + regionLength;
            const int firstBar = (int) std::floor (regionStart / bpb + 1.0e-6);
            const int lastBar = jmax (firstBar, (int) std::ceil (regionEnd / bpb - 1.0e-6) - 1);

            bool crashNext = firstBar > 0 && (firstBar % phraseLength == 0 || params.fills > 0.6f);

            for (int bar = firstBar; bar <= lastBar; ++bar)
            {
                Rng rng (mix ((uint64) (uint32) params.seed, (uint64) bar + 17));
                std::vector<Hit> hits;
                const bool endsWithFill = buildBar (hits, rng, bar, bar == lastBar, crashNext);
                crashNext = endsWithFill;

                const float barDynamics = 1.0f + rng.gauss() * 0.025f * params.humanize;

                for (auto& h : hits)
                {
                    const double pos = applySwing (h.pos) + timingOffset16 (h, rng);
                    const double absBeat = bar * bpb + pos / 4.0;
                    double rel = absBeat - regionStart;

                    if (rel < -0.05 || rel >= regionLength)
                        continue;

                    rel = jmax (0.0, rel);
                    const int vel = velocityFor (h, rng, barDynamics);
                    notes.push_back ({ h.note, rel, jmin (h.length, regionLength - rel), vel });
                }
            }

            std::sort (notes.begin(), notes.end(), [] (const NoteData& a, const NoteData& b)
            {
                return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
            });

            return notes;
        }

    private:
        const Params& params;
        const Style& style;
        const Meter& meter;
        double tempo;
        float c, loud;
        int phraseLength;
        Template tpl;

        bool isJazz() const   { return style.kind == Genre::jazz; }

        //==============================================================================
        int hatRate() const
        {
            if (meter.compound)
                return c < 0.2f ? 6 : ((style.kind == Genre::funk && c > 0.8f) ? 1 : 2);

            switch (style.kind)
            {
                case Genre::funk:     return c < 0.35f ? 2 : 1;
                case Genre::hipHop:   return c < 0.5f ? 2 : 1;
                case Genre::electro:  return c < 0.6f ? 4 : 1;
                case Genre::ballad:   return c < 0.3f ? 4 : 2;
                case Genre::hardRock: return c < 0.5f ? 4 : 2;
                case Genre::popRock:
                case Genre::jazz:
                default:              return c < 0.25f ? 4 : (c < 0.75f ? 2 : 1);
            }
        }

        bool useRide() const
        {
            if (params.cymbal == 1) return false;
            if (params.cymbal == 2) return true;
            if (isJazz()) return true;
            if (style.kind == Genre::hardRock) return loud > 0.6f;
            if (style.kind == Genre::popRock)  return loud > 0.82f;
            return false;
        }

        const Meter::Pulse* pulseAt (double pos) const
        {
            for (auto& p : meter.pulses)
                if (pos >= p.start && pos < p.start + p.length)
                    return &p;
            return &meter.pulses.back();
        }

        bool isPulseStart (int pos) const
        {
            for (auto& p : meter.pulses)
                if (p.start == pos)
                    return true;
            return false;
        }

        //==============================================================================
        void buildTemplate()
        {
            Rng rng (mix ((uint64) (uint32) params.seed, (uint64) style.id.hashCode()));

            // grosses caisses sur les appuis (le hip-hop en saute parfois)
            for (auto& p : meter.pulses)
            {
                bool on = p.role == 'K';
                if (on && style.kind == Genre::hipHop && &p != &meter.pulses.front())
                    on = rng.chance (0.55f);
                tpl.kickOnKPulse.push_back (on);
            }

            // grosses caisses syncopées : candidats pondérés
            const int grid = meter.compound ? 2 : (c < 0.5f ? 2 : 1);
            struct Candidate { int pos; float weight; };
            std::vector<Candidate> candidates;

            for (size_t i = 0; i < meter.pulses.size(); ++i)
            {
                auto& p = meter.pulses[i];
                for (int o = grid; o < p.length; o += grid)
                {
                    float w = 0.6f;
                    if (o * 2 == p.length)          w = p.role == 'K' ? 1.4f : 0.9f;   // contretemps de croche
                    else if (o == p.length - 1)     w = 1.0f;                           // juste avant le temps suivant
                    else if (o == 1)                w = 0.45f;
                    candidates.push_back ({ p.start + o, w });
                }
            }

            int numExtras = (int) std::round (style.kickBusy * c * (float) meter.pulses.size() * 0.8f + rng.uniform (-0.3f, 0.5f));
            if (style.fourOnFloor)
                numExtras = c > 0.75f ? 1 : 0;

            for (int i = 0; i < numExtras && ! candidates.empty(); ++i)
            {
                float total = 0;
                for (auto& cd : candidates) total += cd.weight;
                float r = rng.uniform() * total;
                for (size_t k = 0; k < candidates.size(); ++k)
                {
                    r -= candidates[k].weight;
                    if (r <= 0 || k == candidates.size() - 1)
                    {
                        tpl.kickExtras.push_back (candidates[k].pos);
                        candidates.erase (candidates.begin() + (long) k);
                        break;
                    }
                }
            }

            // notes fantômes
            if (! isJazz())
            {
                const float prob = style.ghostNotes * (0.25f + 0.75f * c) * 0.55f;
                for (int pos = 1; pos < meter.bar16; ++pos)
                {
                    if (isPulseStart (pos))
                        continue;
                    auto* p = pulseAt (pos);
                    const bool nearBackbeat = (p->role == 'S') || (pos + 1 < meter.bar16 && pulseAt (pos + 1)->role == 'S');
                    if (rng.chance (prob * (nearBackbeat ? 1.3f : 0.8f)))
                        tpl.ghosts.push_back (pos);
                }
            }

            // charleston ouvert
            for (size_t i = 0; i < meter.pulses.size(); ++i)
            {
                auto& p = meter.pulses[i];
                const int off = p.start + p.length / 2;
                if (style.kind == Genre::electro && ! meter.compound)
                {
                    tpl.openHats.push_back (off);
                    continue;
                }
                const bool beforeBackbeat = i + 1 < meter.pulses.size() && meter.pulses[i + 1].role == 'S';
                const bool lastPulse = i + 1 == meter.pulses.size();
                if ((beforeBackbeat || lastPulse) && rng.chance (style.openHat * (0.15f + 0.6f * c) * (lastPulse ? 0.6f : 1.0f)))
                    tpl.openHats.push_back (meter.compound ? p.start + p.length - 2 : off);
            }

            // accompagnement jazz (triolets)
            if (isJazz())
                for (auto& p : meter.pulses)
                    for (int k = 0; k < 3; ++k)
                        if (rng.chance (style.ghostNotes * c * 0.35f))
                            tpl.jazzComp.push_back (p.start + p.length * k / 3.0);

            for (auto& m : tpl.microMs)
                m = rng.gauss() * 3.0f;

            tpl.fillType = rng.range (4);
        }

        //==============================================================================
        bool buildBar (std::vector<Hit>& hits, Rng& rng, int bar, bool isLastBar, bool crashAtStart)
        {
            const auto& pulses = meter.pulses;
            const int n = (int) pulses.size();

            // fill ?
            const bool phraseEnd = (bar + 1) % phraseLength == 0;
            const bool fullFill = params.fills > 0.04f && (phraseEnd || (isLastBar && params.fills > 0.2f));
            const bool miniFill = ! fullFill && params.fills > 0.55f && (bar + 1) % 2 == 0 && rng.chance (params.fills - 0.35f);

            double fillStart = meter.bar16;
            if (fullFill)
            {
                const double maxPulsesForLength = jmax (1.0, 16.0 / (meter.bar16 / (double) n));   // au plus ~4 noires
                int k = (int) std::round (1.0 + params.fills * (n - 1) * rng.uniform (0.45f, 1.0f));
                k = jlimit (1, jmin (n, (int) maxPulsesForLength), k);
                if (meter.compound && n == 2)
                    k = params.fills > 0.65f ? 2 : 1;
                fillStart = pulses[(size_t) (n - k)].start;
            }
            else if (miniFill)
            {
                auto& last = pulses.back();
                fillStart = last.start + last.length / 2;
            }

            // crash d'ouverture
            if (crashAtStart)
            {
                hits.push_back ({ 0.0, GM::crash, 0.95f, Kind::cymbal, 1.0 });
                hits.push_back ({ 0.0, GM::kick, 1.0f, Kind::kick });
            }

            if (isJazz())
                buildJazzGroove (hits, rng, fillStart, crashAtStart);
            else
                buildGroove (hits, rng, bar, fillStart, crashAtStart);

            if (fullFill || miniFill)
                buildFill (hits, rng, fillStart, miniFill);

            return fullFill;
        }

        void buildGroove (std::vector<Hit>& hits, Rng& rng, int bar, double fillStart, bool crashAtStart)
        {
            const bool ride = useRide();
            const int rate = hatRate();
            const bool variationBar = bar % 2 == 1;

            // cymbale de tempo
            for (auto& p : meter.pulses)
            {
                int step = rate > p.length ? p.length : rate;
                if (style.kind == Genre::electro && ! meter.compound)
                    step = rate == 1 ? 1 : jmax (1, p.length / 2);   // il faut au moins atteindre le contretemps
                for (int o = 0; o < p.length; o += step)
                {
                    const int pos = p.start + o;
                    if (pos >= fillStart || (crashAtStart && pos == 0))
                        continue;

                    const bool open = std::find (tpl.openHats.begin(), tpl.openHats.end(), pos) != tpl.openHats.end();
                    float v = (o == 0) ? 0.82f : ((o * 2 == p.length) ? 0.62f : 0.48f);
                    if (meter.compound && o > 0) v = (o % 2 == 0) ? 0.58f : 0.45f;

                    if (style.kind == Genre::electro && open)
                    {
                        hits.push_back ({ (double) pos, GM::hatOpen, 0.75f, Kind::cymbal, 0.4 });
                        continue;
                    }
                    if (style.kind == Genre::electro && o == 0 && c < 0.6f)
                        continue;   // l'électro garde la grosse caisse seule sur le temps

                    if (ride)
                    {
                        const bool bell = o == 0 && loud > 0.85f && style.kind == Genre::hardRock;
                        hits.push_back ({ (double) pos, bell ? GM::rideBell : GM::ride, v + 0.05f, Kind::cymbal, 0.5 });
                    }
                    else if (open && ! (variationBar && rng.chance (0.3f)))
                        hits.push_back ({ (double) pos, GM::hatOpen, v + 0.1f, Kind::cymbal, 0.4 });
                    else
                        hits.push_back ({ (double) pos, GM::hatClosed, v, Kind::cymbal });
                }

                if (ride && p.role == 'S' && p.start < fillStart)
                    hits.push_back ({ (double) p.start, GM::hatPedal, 0.55f, Kind::cymbal });
            }

            // grosse caisse
            // 3/4 : valse (appui, caisse, caisse) ; 7/8 et autres mesures à 3 groupes : appui sur le 3e groupe
            const bool waltz = meter.numerator == 3 && meter.denominator <= 4;
            const bool thirdGroupKick = meter.pulses.size() == 3 && ! meter.compound && ! waltz;
            for (size_t i = 0; i < meter.pulses.size(); ++i)
            {
                auto& p = meter.pulses[i];
                if (p.start >= fillStart || (crashAtStart && p.start == 0))
                    continue;
                const bool on = style.fourOnFloor || tpl.kickOnKPulse[i] || (thirdGroupKick && p.role == 'X');
                if (on)
                    hits.push_back ({ (double) p.start, GM::kick, p.start == 0 ? 1.0f : 0.92f, Kind::kick });
            }

            std::vector<int> extras = tpl.kickExtras;
            if (variationBar && c > 0.2f)
            {
                if (! extras.empty() && rng.chance (0.25f))
                    extras.erase (extras.begin() + rng.range ((int) extras.size()));
                if (rng.chance (0.35f * c))
                {
                    const int pos = meter.bar16 - (meter.compound ? 2 : (c > 0.6f ? 1 : 2));
                    if (! isPulseStart (pos)) extras.push_back (pos);
                }
            }
            for (int pos : extras)
                if (pos < fillStart)
                    hits.push_back ({ (double) pos, GM::kick, 0.78f, Kind::kick });

            // double pédale (hard rock, très complexe)
            if (style.kind == Genre::hardRock && c > 0.78f)
            {
                auto& last = meter.pulses.back();
                for (int o = 0; o < last.length; ++o)
                    if (last.start + o < fillStart && (bar % 2 == 1 || c > 0.9f))
                        hits.push_back ({ (double) (last.start + o), GM::kick, o % 2 == 0 ? 0.85f : 0.72f, Kind::kick });
            }

            // caisse claire
            const bool crossStick = loud < 0.3f && (style.kind == Genre::ballad || style.kind == Genre::popRock);
            for (auto& p : meter.pulses)
            {
                if (p.start >= fillStart)
                    continue;
                const bool backbeat = p.role == 'S' || (waltz && p.role == 'X');
                if (! backbeat)
                    continue;

                const float v = p.role == 'S' ? 1.0f : 0.8f;
                if (style.kind == Genre::electro)
                {
                    hits.push_back ({ (double) p.start, GM::clap, v, Kind::snare });
                    hits.push_back ({ (double) p.start, GM::snare, v * 0.6f, Kind::snare });
                }
                else
                    hits.push_back ({ (double) p.start, crossStick ? GM::sideStick : GM::snare, v, Kind::snare });
            }

            for (int pos : tpl.ghosts)
                if (pos < fillStart && ! (variationBar && rng.chance (0.2f)))
                    hits.push_back ({ (double) pos, GM::snare, rng.uniform (0.18f, 0.32f), Kind::snare });

            // percussions
            if (params.percussion && style.percussionNote > 0)
                buildPercussion (hits, fillStart);
        }

        void buildPercussion (std::vector<Hit>& hits, double fillStart)
        {
            const int note = style.percussionNote;

            for (auto& p : meter.pulses)
            {
                if (note == 82)   // shaker : doubles-croches accentuées sur le contretemps
                {
                    const int step = c > 0.4f ? 1 : 2;
                    for (int o = 0; o < p.length; o += step)
                        if (p.start + o < fillStart)
                            hits.push_back ({ (double) (p.start + o), note, (o * 2 == p.length) ? 0.6f : 0.38f, Kind::perc });
                }
                else if (note == 54)   // tambourin : contretemps + croches légères
                {
                    if (p.role == 'S' && p.start < fillStart)
                        hits.push_back ({ (double) p.start, note, 0.8f, Kind::perc });
                    if (c > 0.5f && p.start + p.length / 2 < fillStart)
                        hits.push_back ({ (double) (p.start + p.length / 2), note, 0.42f, Kind::perc });
                }
                else if (note == 56)   // cloche : sur chaque temps
                {
                    if (p.start < fillStart)
                        hits.push_back ({ (double) p.start, note, p.role == 'K' ? 0.7f : 0.55f, Kind::perc });
                }
                else if (p.role == 'S' && p.start < fillStart)
                {
                    hits.push_back ({ (double) p.start, note, 0.85f, Kind::perc });
                }
            }
        }

        void buildJazzGroove (std::vector<Hit>& hits, Rng& rng, double fillStart, bool crashAtStart)
        {
            const bool hats = params.cymbal == 1;

            for (size_t i = 0; i < meter.pulses.size(); ++i)
            {
                auto& p = meter.pulses[i];
                if (p.start >= fillStart)
                    continue;

                const int cym = hats ? GM::hatClosed : GM::ride;
                if (! (crashAtStart && p.start == 0))
                    hits.push_back ({ (double) p.start, cym, p.role == 'S' ? 0.82f : 0.72f, Kind::cymbal, 0.5 });

                // « spang-a-lang » : la note de liaison au dernier tiers des contretemps
                const bool skip = p.role == 'S' || (c > 0.65f && rng.chance (0.3f * c));
                const double skipPos = meter.compound ? p.start + p.length - 2 : p.start + p.length * 2.0 / 3.0;
                if (skip && skipPos < fillStart)
                    hits.push_back ({ skipPos, cym, 0.55f, Kind::cymbal, 0.3 });

                if (p.role == 'S')
                    hits.push_back ({ (double) p.start, GM::hatPedal, 0.6f, Kind::cymbal });

                if (c > 0.3f)   // « feathering » : grosse caisse très douce sur tous les temps
                    hits.push_back ({ (double) p.start, GM::kick, 0.22f, Kind::kick });
            }

            for (double pos : tpl.jazzComp)
            {
                if (pos >= fillStart || rng.chance (0.3f))
                    continue;
                const bool bomb = rng.chance (0.12f * c);
                hits.push_back ({ pos, bomb ? GM::kick : GM::snare, bomb ? 0.62f : rng.uniform (0.28f, 0.5f),
                                  bomb ? Kind::kick : Kind::snare });
            }
        }

        //==============================================================================
        void buildFill (std::vector<Hit>& hits, Rng& rng, double fillStart, bool mini)
        {
            const double span = meter.bar16 - fillStart;
            if (span <= 0)
                return;

            std::vector<double> positions;

            if (style.electronicFills && ! mini)
            {
                // roulement qui accélère : croches, doubles, puis triples-croches
                double pos = fillStart;
                while (pos < meter.bar16 - 1.0e-6)
                {
                    const double t = (pos - fillStart) / span;
                    positions.push_back (pos);
                    pos += t < 0.4 ? 2.0 : (t < 0.75 ? 1.0 : 0.5);
                }
            }
            else if (isJazz())
            {
                for (auto& p : meter.pulses)
                    for (int k = 0; k < 3; ++k)
                    {
                        const double pos = p.start + p.length * k / 3.0;
                        if (pos >= fillStart && rng.chance (0.45f + 0.4f * params.fills))
                            positions.push_back (pos);
                    }
            }
            else
            {
                const float busy = style.fillBusy * (0.4f + 0.6f * params.fills) * (0.6f + 0.4f * c);

                for (auto& p : meter.pulses)
                {
                    if (p.start + p.length <= fillStart)
                        continue;

                    String figure;
                    if (p.length == 6)
                    {
                        const char* options[] = { "x.x.x.", "xxx.x.", "x.xxx.", "xxxxxx" };
                        figure = options[busy < 0.35f ? 0 : (busy < 0.65f ? 1 + rng.range (2) : 2 + rng.range (2))];
                    }
                    else if (p.length == 4)
                    {
                        const char* calm[]  = { "x.x.", "x..x", "x.x." };
                        const char* mid[]   = { "x.xx", "xxx.", "xx.x", "x.x." };
                        const char* busyF[] = { "xxxx", "xxx.", "x.xx", "xxxx" };
                        figure = busy < 0.35f ? calm[rng.range (3)] : (busy < 0.65f ? mid[rng.range (4)] : busyF[rng.range (4)]);
                    }
                    else
                    {
                        for (int o = 0; o < p.length; ++o)
                            figure << ((o % 2 == 0 || busy > 0.6f) ? "x" : ".");
                    }

                    for (int o = 0; o < p.length; ++o)
                    {
                        const double pos = p.start + o;
                        if (pos >= fillStart && o < figure.length() && figure[o] == 'x')
                            positions.push_back (pos);
                    }
                }
            }

            if (mini && positions.size() > 4)
                positions.resize (4);

            // instruments du fill
            const int toms[] = { GM::highTom, GM::midTom, GM::lowTom, GM::floorTom };
            const int type = style.electronicFills ? 9 : (style.kind == Genre::ballad || mini ? 2 : (tpl.fillType + rng.range (2)) % 4);
            const size_t count = positions.size();

            for (size_t i = 0; i < count; ++i)
            {
                const float t = count > 1 ? (float) i / (float) (count - 1) : 1.0f;
                int note = GM::snare;

                switch (type)
                {
                    case 0: note = toms[jlimit (0, 3, (int) (t * 3.99f))]; break;                       // descente de toms
                    case 1: note = t < 0.35f ? GM::snare : toms[jlimit (0, 3, (int) ((t - 0.35f) / 0.65f * 3.99f))]; break;
                    case 2: note = (t > 0.7f && ! mini) ? GM::floorTom : GM::snare; break;              // caisse claire, fin au tom basse
                    case 3: note = (i % 2 == 0) ? GM::snare : toms[jlimit (0, 3, (int) (t * 3.99f))]; break;
                    default: note = GM::snare; break;
                }

                const float vel = (type == 9 ? 0.35f + 0.65f * t : 0.62f + 0.38f * t) * (mini ? 0.75f : 1.0f);
                const float styleScale = isJazz() ? 0.6f : (style.kind == Genre::ballad ? 0.8f : 1.0f);
                Hit h { positions[i], note, vel * styleScale, note == GM::snare ? Kind::snare : Kind::tom };
                h.inFill = true;
                h.fillProgress = t;
                hits.push_back (h);

                if (style.kind == Genre::electro && i + 1 == count)
                    hits.push_back ({ positions[i], GM::clap, 1.0f, Kind::snare });
            }

            // grosse caisse sous le fill
            for (auto& p : meter.pulses)
                if (p.start >= fillStart && ! mini && (p.start == fillStart || rng.chance (0.5f)))
                    hits.push_back ({ (double) p.start, GM::kick, 0.8f, Kind::kick });

            // charleston au pied pour garder le tempo
            if (! mini && ! style.electronicFills)
                for (auto& p : meter.pulses)
                    if (p.start >= fillStart && p.role == 'S')
                        hits.push_back ({ (double) p.start, GM::hatPedal, 0.45f, Kind::cymbal });
        }

        //==============================================================================
        double applySwing (double pos) const
        {
            if (meter.compound || isJazz() || params.swing <= 0.0f)
                return pos;

            auto* p = pulseAt (pos);
            if (p->length % 2 != 0)
                return pos;

            const double o = pos - p->start;
            const double half = p->length / 2.0, quarter = p->length / 4.0;

            if (style.swing16)
            {
                const double q = o / quarter;
                if (std::abs (q - std::round (q)) < 1.0e-6 && ((int) std::round (q)) % 2 == 1)
                    return pos + params.swing * p->length / 12.0;
            }
            else if (std::abs (o - half) < 1.0e-6)
            {
                return pos + params.swing * p->length / 6.0;
            }

            return pos;
        }

        double timingOffset16 (const Hit& h, Rng& rng) const
        {
            const float hum = jlimit (0.0f, 1.0f, params.humanize);
            float factor = 1.0f;
            switch (h.kind)
            {
                case Kind::kick:   factor = 0.6f; break;
                case Kind::snare:  factor = 1.0f; break;
                case Kind::cymbal: factor = 0.8f; break;
                case Kind::tom:    factor = 0.9f; break;
                case Kind::perc:   factor = 1.2f; break;
            }

            float ms = (style.feelMs + params.feel * 15.0f) * factor;
            ms += rng.gauss() * hum * style.jitterMs * 0.45f;

            if (h.kind == Kind::cymbal)
                ms += tpl.microMs[(size_t) jlimit (0, 63, (int) h.pos)] * hum;

            if (h.inFill)
                ms -= 3.0f * h.fillProgress * hum;   // les batteurs pressent légèrement leurs fills

            return ms / 1000.0 * tempo / 60.0 * 4.0;
        }

        int velocityFor (const Hit& h, Rng& rng, float barDynamics) const
        {
            float v = h.velocity * (0.38f + 0.62f * loud) * barDynamics;
            v += rng.gauss() * params.humanize * style.velocityJitter * 0.055f;

            // les notes fantômes restent fantômes quelle que soit la nuance
            if (h.velocity < 0.35f && h.kind == Kind::snare)
                v = jmin (v, 0.33f);

            return jlimit (1, 127, (int) std::round (v * 127.0f));
        }
    };
}

std::vector<NoteData> generate (const Params& params, int numerator, int denominator, double tempo,
                                double regionStart, double regionLength)
{
    if (regionLength <= 0.0)
        return {};

    const auto meter = Meter::analyse (numerator, denominator);
    Generator g (params, meter, jlimit (20.0, 400.0, tempo));
    return g.run (regionStart, regionLength);
}
}
