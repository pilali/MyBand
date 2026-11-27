#include "LoopLibrary.h"
#include "Utf8.h"
#include "Engine/BuiltinInstrument.h"
#include <regex>

using namespace juce;

LoopLibrary::LoopLibrary (AudioFormatManager& fm, ApplicationProperties& props)
    : Thread ("MyBand Loop Scanner"), formatManager (fm), properties (props)
{
    const auto saved = properties.getUserSettings()->getValue ("loopFolders");

    if (saved.isNotEmpty())
    {
        for (auto& path : StringArray::fromLines (saved))
            if (path.isNotEmpty())
                folders.addIfNotAlreadyThere (File (path));
    }
    else
    {
        folders.add (getDefaultFolder());
    }
}

LoopLibrary::~LoopLibrary()
{
    stopThread (4000);
}

File LoopLibrary::getDefaultFolder()
{
    return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("MyBand").getChildFile ("Boucles");
}

Array<File> LoopLibrary::getFolders() const
{
    const ScopedLock sl (lock);
    return folders;
}

void LoopLibrary::addFolder (const File& f)
{
    {
        const ScopedLock sl (lock);
        folders.addIfNotAlreadyThere (f);
    }
    saveFolders();
    rescan();
}

void LoopLibrary::removeFolder (const File& f)
{
    {
        const ScopedLock sl (lock);
        folders.removeFirstMatchingValue (f);
    }
    saveFolders();
    rescan();
}

void LoopLibrary::saveFolders()
{
    StringArray paths;
    for (auto& f : getFolders())
        paths.add (f.getFullPathName());

    properties.getUserSettings()->setValue ("loopFolders", paths.joinIntoString ("\n"));
    properties.saveIfNeeded();
}

void LoopLibrary::rescan()
{
    stopThread (4000);
    startThread (Thread::Priority::low);
}

std::vector<LoopInfo> LoopLibrary::getLoops() const
{
    const ScopedLock sl (lock);
    return loops;
}

StringArray LoopLibrary::getCategories() const
{
    StringArray cats;
    const ScopedLock sl (lock);
    for (auto& l : loops)
        cats.addIfNotAlreadyThere (l.category);
    cats.sortNatural();
    return cats;
}

double LoopLibrary::bpmFromName (const String& fileName)
{
    static const std::regex re ("([0-9]{2,3})\\s*_?bpm", std::regex::icase);
    std::smatch m;
    const auto s = fileName.toStdString();

    if (std::regex_search (s, m, re))
    {
        const double v = std::stod (m[1].str());
        if (v >= 40.0 && v <= 300.0)
            return v;
    }

    return 0.0;
}

String LoopLibrary::cleanName (const String& fileName)
{
    static const std::regex re ("[ _-]*[0-9]{2,3}\\s*_?bpm", std::regex::icase);
    auto s = String (std::regex_replace (fileName.toStdString(), re, ""));
    return s.replaceCharacter ('_', ' ').trim();
}

void LoopLibrary::run()
{
    if (getFolders().contains (getDefaultFolder()))
        createDemoLoopsIfNeeded();

    std::vector<LoopInfo> found;
    const auto audioExts = StringArray { ".wav", ".aif", ".aiff", ".caf", ".flac", ".mp3", ".ogg" };

    for (auto& folder : getFolders())
    {
        if (! folder.isDirectory())
            continue;

        for (const auto& entry : RangedDirectoryIterator (folder, true, "*", File::findFiles))
        {
            if (threadShouldExit())
                return;

            const auto file = entry.getFile();
            const auto ext = file.getFileExtension().toLowerCase();
            LoopInfo info;
            info.file = file;
            info.isMidi = (ext == ".mid" || ext == ".midi");

            if (! info.isMidi && ! audioExts.contains (ext))
                continue;

            info.name = cleanName (file.getFileNameWithoutExtension());
            info.category = file.getParentDirectory() == folder ? String ("Divers")
                                                                : file.getParentDirectory().getFileName();
            info.bpm = bpmFromName (file.getFileNameWithoutExtension());

            if (info.bpm <= 0.0 && ! info.isMidi)
            {
                std::unique_ptr<AudioFormatReader> reader (formatManager.createReaderFor (file));
                if (reader != nullptr)
                {
                    for (auto key : { "tempo", "beats per minute", "bpm", "acid tempo" })
                    {
                        const auto v = reader->metadataValues.getValue (key, {}).getDoubleValue();
                        if (v > 20.0) { info.bpm = v; break; }
                    }
                }
            }

            found.push_back (std::move (info));
        }
    }

    std::sort (found.begin(), found.end(), [] (const LoopInfo& a, const LoopInfo& b)
    {
        return a.name.compareNatural (b.name) < 0;
    });

    {
        const ScopedLock sl (lock);
        loops = std::move (found);
    }

    sendChangeMessage();
}

//==============================================================================
bool LoopLibrary::readMidiLoop (const File& file, std::vector<NoteData>& notes, double& lengthBeats)
{
    FileInputStream in (file);
    MidiFile mf;

    if (! in.openedOk() || ! mf.readFrom (in))
        return false;

    const int tpq = mf.getTimeFormat() > 0 ? mf.getTimeFormat() : 480;
    double lastTick = 0.0;

    for (int t = 0; t < mf.getNumTracks(); ++t)
    {
        MidiMessageSequence seq (*mf.getTrack (t));
        seq.updateMatchedPairs();

        for (int i = 0; i < seq.getNumEvents(); ++i)
        {
            auto* ev = seq.getEventPointer (i);
            lastTick = jmax (lastTick, ev->message.getTimeStamp());

            if (ev->message.isNoteOn())
            {
                const double on = ev->message.getTimeStamp();
                const double off = ev->noteOffObject != nullptr ? ev->noteOffObject->message.getTimeStamp() : on + tpq / 4.0;
                notes.push_back ({ ev->message.getNoteNumber(), on / tpq, jmax (1.0 / 32.0, (off - on) / tpq),
                                   (int) ev->message.getVelocity() });
                lastTick = jmax (lastTick, off);
            }
        }
    }

    lengthBeats = jmax (4.0, std::ceil (lastTick / tpq / 4.0 - 0.01) * 4.0);
    return ! notes.empty();
}

//==============================================================================
// Pack de démonstration (généré par les instruments intégrés)

namespace
{
    using Pattern = std::vector<NoteData>;

    void writeMidi (const Pattern& notes, double lengthBeats, double bpm, const File& file)
    {
        constexpr int tpq = 480;
        MidiMessageSequence seq;
        seq.addEvent (MidiMessage::tempoMetaEvent ((int) (60000000.0 / bpm)), 0.0);

        for (auto& n : notes)
        {
            seq.addEvent (MidiMessage::noteOn (1, n.pitch, (uint8) n.velocity), n.start * tpq);
            seq.addEvent (MidiMessage::noteOff (1, n.pitch), (n.start + n.length) * tpq);
        }

        auto eot = MidiMessage::endOfTrack();
        seq.addEvent (eot, lengthBeats * tpq);
        seq.sort();
        seq.updateMatchedPairs();

        MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        mf.addTrack (seq);

        file.deleteFile();
        FileOutputStream out (file);
        if (out.openedOk())
            mf.writeTo (out);
    }

    void renderAudio (const Pattern& notes, double lengthBeats, double bpm, const String& preset, const File& file)
    {
        constexpr double sr = 44100.0;
        constexpr int block = 512;
        const double spb = sr * 60.0 / bpm;
        const int loopLen = (int) std::round (lengthBeats * spb);
        const int total = loopLen + (int) sr * 2;

        BuiltinInstrument synth (preset);
        synth.setRateAndBufferSizeDetails (sr, block);
        synth.prepareToPlay (sr, block);

        AudioBuffer<float> out (2, total);
        out.clear();
        AudioBuffer<float> tmp (2, block);

        for (int pos = 0; pos < total; pos += block)
        {
            const int n = jmin (block, total - pos);
            MidiBuffer midi;

            for (auto& note : notes)
            {
                const auto on = (int64) (note.start * spb);
                const auto off = (int64) ((note.start + note.length) * spb);
                if (on >= pos && on < pos + n)   midi.addEvent (MidiMessage::noteOn (1, note.pitch, (uint8) note.velocity), (int) (on - pos));
                if (off >= pos && off < pos + n) midi.addEvent (MidiMessage::noteOff (1, note.pitch), (int) (off - pos));
            }

            AudioBuffer<float> view (tmp.getArrayOfWritePointers(), 2, n);
            synth.processBlock (view, midi);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, pos, view, ch, 0, n);
        }

        // la queue des dernières notes est repliée au début : la boucle s'enchaîne sans coupure
        for (int ch = 0; ch < 2; ++ch)
            out.addFrom (ch, 0, out, ch, loopLen, total - loopLen);

        out.setSize (2, loopLen, true);
        const float peak = out.getMagnitude (0, loopLen);
        if (peak > 0.0f)
            out.applyGain (0.7f / peak);

        file.deleteFile();
        std::unique_ptr<OutputStream> stream (file.createOutputStream().release());
        WavAudioFormat wav;
        if (auto writer = wav.createWriterFor (stream, AudioFormatWriterOptions{}
                                                           .withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
            writer->writeFromAudioSampleBuffer (out, 0, loopLen);
    }

    /** Grille de doubles-croches : une chaîne par instrument, 'x' = frappe, 'o' = frappe légère. */
    void addSteps (Pattern& p, int pitch, const String& steps, int bars = 1, int velocity = 110)
    {
        const int n = steps.length();
        for (int bar = 0; bar < bars; ++bar)
            for (int i = 0; i < n; ++i)
            {
                const auto c = steps[i];
                if (c == 'x' || c == 'o')
                    p.push_back ({ pitch, bar * 4.0 + i * 0.25, 0.2, c == 'x' ? velocity : velocity / 2 });
            }
    }

    void addChord (Pattern& p, std::initializer_list<int> pitches, double start, double length, int vel = 90)
    {
        for (auto pitch : pitches)
            p.push_back ({ pitch, start, length, vel });
    }
}

void LoopLibrary::createDemoLoopsIfNeeded()
{
    auto root = getDefaultFolder();

    if (root.isDirectory() && root.getNumberOfChildFiles (File::findFilesAndDirectories) > 0)
        return;

    auto drums = root.getChildFile ("Batterie");
    auto bass = root.getChildFile ("Basse");
    auto keys = root.getChildFile ("Claviers");
    auto synths = root.getChildFile ("Synthé"_u);

    for (auto f : { drums, bass, keys, synths })
        f.createDirectory();

    // --- Batterie (audio) ---
    {
        Pattern p;
        addSteps (p, 36, "x-------x-x-----", 2);
        addSteps (p, 38, "----x-------x---", 2);
        addSteps (p, 42, "x-x-x-x-x-x-x-x-", 2, 90);
        renderAudio (p, 8, 120, "Batterie", drums.getChildFile ("Rock Beat 120bpm.wav"));
    }
    {
        Pattern p;
        addSteps (p, 36, "x--x------x--x--", 2);
        addSteps (p, 38, "----x--o-o--x--o", 2);
        addSteps (p, 42, "xoxoxoxoxoxoxoxo", 2, 100);
        renderAudio (p, 8, 100, "Batterie", drums.getChildFile ("Funk Groove 100bpm.wav"));
    }
    {
        Pattern p;
        addSteps (p, 36, "x------x--x-----", 2);
        addSteps (p, 38, "----x-------x---", 2);
        addSteps (p, 42, "x-x-x-x-x-x-x-xx", 2, 85);
        renderAudio (p, 8, 90, "Batterie", drums.getChildFile ("Hip Hop Beat 90bpm.wav"));
    }
    {
        Pattern p;
        addSteps (p, 36, "x---x---x---x---", 2);
        addSteps (p, 39, "----x-------x---", 2);
        addSteps (p, 46, "--x---x---x---x-", 2, 80);
        addSteps (p, 42, "x-o-x-o-x-o-x-o-", 2, 70);
        writeMidi (p, 8, 124, drums.getChildFile ("Four On The Floor 124bpm.mid"));
        renderAudio (p, 8, 124, "Batterie", drums.getChildFile ("House Beat 124bpm.wav"));
    }

    // --- Basse ---
    {
        Pattern p;
        const int roots[] = { 36, 43, 45, 41 };  // Do, Sol, La, Fa
        for (int bar = 0; bar < 4; ++bar)
            for (int i = 0; i < 8; ++i)
                p.push_back ({ roots[bar] + (i == 6 ? 12 : 0), bar * 4.0 + i * 0.5, 0.4, i % 2 == 0 ? 110 : 85 });
        renderAudio (p, 16, 120, "Basse", bass.getChildFile ("Basse Pop 120bpm.wav"));
        writeMidi (p, 16, 120, bass.getChildFile ("Basse Pop 120bpm.mid"));
    }
    {
        Pattern p;
        const char* line = "x--x--x-x-x--x-x";
        const int notes[] = { 40, 0, 0, 40, 0, 0, 52, 0, 43, 0, 45, 0, 0, 47, 0, 40 };
        for (int bar = 0; bar < 2; ++bar)
            for (int i = 0; i < 16; ++i)
                if (line[i] == 'x')
                    p.push_back ({ notes[i], bar * 4.0 + i * 0.25, 0.2, 110 });
        writeMidi (p, 8, 100, bass.getChildFile ("Basse Funk 100bpm.mid"));
    }

    // --- Claviers ---
    {
        Pattern p;
        addChord (p, { 48, 52, 55, 60 }, 0, 3.8);
        addChord (p, { 43, 50, 55, 59 }, 4, 3.8);
        addChord (p, { 45, 52, 57, 60 }, 8, 3.8);
        addChord (p, { 41, 48, 53, 57 }, 12, 3.8);
        writeMidi (p, 16, 120, keys.getChildFile ("Accords Pop 120bpm.mid"));
    }
    {
        Pattern p;
        const std::vector<std::vector<int>> chords { { 48, 55, 60, 64 }, { 45, 52, 57, 60 }, { 41, 48, 53, 57 }, { 43, 50, 55, 59 } };
        for (int bar = 0; bar < 4; ++bar)
        {
            auto& c = chords[(size_t) bar];
            const int seq[] = { 0, 1, 2, 3, 2, 1, 2, 3 };
            for (int i = 0; i < 8; ++i)
                p.push_back ({ c[(size_t) seq[i]], bar * 4.0 + i * 0.5, 0.9, i == 0 ? 100 : 75 });
        }
        writeMidi (p, 16, 80, keys.getChildFile ("Piano Ballade 80bpm.mid"));
    }
    {
        Pattern p;
        addChord (p, { 48, 52, 55, 59 }, 0, 1.5, 85);
        addChord (p, { 48, 52, 55, 59 }, 2.5, 1.0, 75);
        addChord (p, { 45, 48, 52, 55 }, 4, 1.5, 85);
        addChord (p, { 45, 48, 52, 55 }, 6.5, 1.0, 75);
        renderAudio (p, 8, 100, "Piano électrique"_u, keys.getChildFile ("Rhodes Soul 100bpm.wav"));
    }

    // --- Synthé ---
    {
        Pattern p;
        const int arp[] = { 57, 60, 64, 69, 64, 60 };
        for (int i = 0; i < 32; ++i)
            p.push_back ({ arp[i % 6] + (i >= 16 ? -2 : 0), i * 0.25, 0.2, 95 });
        renderAudio (p, 8, 120, "Synthé Lead"_u, synths.getChildFile ("Arpège Synthé 120bpm.wav"_u));
    }
    {
        Pattern p;
        addChord (p, { 57, 60, 64 }, 0, 7.9, 80);
        addChord (p, { 53, 57, 60 }, 8, 7.9, 80);
        writeMidi (p, 16, 90, synths.getChildFile ("Nappe Douce 90bpm.mid"));
    }
}
