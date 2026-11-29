#include "AudioEngine.h"
#include "Platform.h"
#include "Utf8.h"
#include "BuiltinInstrument.h"

using namespace juce;

namespace
{
    constexpr int clickLengthMs = 30;
    constexpr double echoBeats = 0.75;   // croche pointée, comme l'« Écho » de GarageBand
    constexpr float echoFeedback = 0.38f;
}

AudioEngine::AudioEngine (Project& p, PluginHost& host, AudioDeviceManager& dm, AudioFormatManager& fm)
    : clipCache (fm), project (p), pluginHost (host), deviceManager (dm)
{
    recordedMidi.reserve (65536);
    writerThread.startThread();

    for (int i = 0; i < maxInputChannels; ++i)
        inputMap[(size_t) i] = i;

    for (int i = 0; i < maxOutputChannels; ++i)
        outputPhysical[(size_t) i] = i;

    Reverb::Parameters rp;
    rp.roomSize = 0.7f;
    rp.damping = 0.45f;
    rp.wetLevel = 1.0f;
    rp.dryLevel = 0.0f;
    rp.width = 1.0f;
    reverb.setParameters (rp);

    prepareAll();
    project.state.addListener (this);
    project.onBeforeSave = [this] { storePluginStates(); };

    deviceManager.addMidiInputDeviceCallback ({}, &midiCollector);
    deviceManager.addAudioCallback (this);
    handleAsyncUpdate();
}

AudioEngine::~AudioEngine()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.removeMidiInputDeviceCallback ({}, &midiCollector);
    project.state.removeListener (this);
    project.onBeforeSave = nullptr;

    if (recording)
        finishRecording();

    PluginWindows::closeAll();
    writerThread.stopThread (2000);

    const ScopedLock sl (graphLock);
    players.clear();
}

//==============================================================================
// Transport

double AudioEngine::getPositionBeats() const
{
    const ScopedLock sl (graphLock);
    if (snapshot == nullptr || snapshot->samplesPerBeat <= 0)
        return 0.0;

    return (double) position.load() / snapshot->samplesPerBeat;
}

void AudioEngine::setPositionBeats (double beats)
{
    const ScopedLock sl (graphLock);
    if (snapshot == nullptr || snapshot->samplesPerBeat <= 0)
        return;

    if (recording)
        return;

    position = (int64) (jmax (0.0, beats) * snapshot->samplesPerBeat);
    needsAllNotesOff = true;
    previewPos = 0;
}

void AudioEngine::play()
{
    stopPreview();
    playing = true;
}

void AudioEngine::stop()
{
    if (recording)
        finishRecording();

    playing = false;
    needsAllNotesOff = true;
}

void AudioEngine::toggleRecord()
{
    if (recording)
    {
        stop();
        return;
    }

    // pistes armées ; à défaut, la piste sélectionnée
    std::vector<ValueTree> targets;
    for (auto t : project.getTracks())
        if ((bool) t[IDs::armed])
            targets.push_back (t);

    if (targets.empty())
    {
        auto selected = project.findTrack (selectedTrack);
        if (selected.isValid())
            targets.push_back (selected);
    }

    if (targets.empty())
    {
        if (onError)
            onError ("Sélectionnez la piste sur laquelle enregistrer, ou armez une ou plusieurs pistes (bouton rond)."_u);
        return;
    }

    handleUpdateNowIfNeeded();
    stopPreview();

    // les entrées d'abord : activer un canal peut redémarrer le périphérique (et changer sa latence)
    for (auto& t : targets)
        if (! Project::isMidiTrack (t))
            ensureInputEnabled ((int) t.getProperty (IDs::inputChannel, 0), (bool) t.getProperty (IDs::inputStereo, false));

    const auto audioOffset = getAudioRecordingOffset();
    const auto midiOffset = getMidiRecordingOffset();
    const auto stamp = Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");

    std::vector<Take> newTakes;

    for (auto& t : targets)
    {
        Take take;
        take.trackId = t[IDs::id];
        take.isMidi = Project::isMidiTrack (t);
        take.offset = take.isMidi ? midiOffset : audioOffset;

        if (! take.isMidi)
        {
            take.inputChannel = jlimit (0, maxInputChannels - 1, (int) t.getProperty (IDs::inputChannel, 0));
            take.stereo = (bool) t.getProperty (IDs::inputStereo, false) && take.inputChannel + 1 < maxInputChannels;
            // le son joué à la position P revient à l'entrée « offset » échantillons plus tard :
            // on ignore ce début pour que l'échantillon 0 du fichier tombe sur le début de la prise
            take.skipLeft = take.offset;

            auto folder = getRecordingsFolder();
            folder.createDirectory();
            take.file = folder.getNonexistentChildFile (File::createLegalFileName ("Prise " + t[IDs::name].toString() + " " + stamp), ".wav");

            std::unique_ptr<OutputStream> stream (take.file.createOutputStream().release());
            std::unique_ptr<AudioFormatWriter> w;

            if (stream != nullptr)
            {
                WavAudioFormat wav;
                w = wav.createWriterFor (stream, AudioFormatWriterOptions{}
                                                     .withSampleRate (getSampleRate())
                                                     .withNumChannels (take.stereo ? 2 : 1)
                                                     .withBitsPerSample (24));
            }

            if (w == nullptr)
            {
                for (auto& done : newTakes)
                {
                    done.writer.reset();
                    done.file.deleteFile();
                }
                take.file.deleteFile();

                if (onError)
                    onError ("Impossible de créer le fichier d'enregistrement :\n"_u + take.file.getFullPathName());
                return;
            }

            take.writer = std::make_unique<AudioFormatWriter::ThreadedWriter> (w.release(), writerThread, 65536);
        }

        newTakes.push_back (std::move (take));
    }

    const ScopedLock sl (graphLock);
    takes = std::move (newTakes);
    recordHasMidi = std::any_of (takes.begin(), takes.end(), [] (const Take& t) { return t.isMidi; });
    recordStart = position;
    recordedSamples = 0;
    recordedMidi.clear();
    recording = true;
    playing = true;
}

void AudioEngine::finishRecording()
{
    std::vector<Take> finished;
    std::vector<std::pair<int64, MidiMessage>> midiEvents;
    int64 start, recorded;
    double spb;

    {
        const ScopedLock sl (graphLock);
        recording = false;
        finished.swap (takes);
        midiEvents.swap (recordedMidi);
        recordedMidi.reserve (65536);
        start = recordStart;
        recorded = recordedSamples;
        spb = snapshot != nullptr ? snapshot->samplesPerBeat : 0.0;
    }

    for (auto& take : finished)
        take.writer.reset();   // vide le tampon et ferme le fichier

    bool transactionStarted = false;
    auto beginTransaction = [&]
    {
        if (! transactionStarted)
            project.undo.beginNewTransaction ("Enregistrement");
        transactionStarted = true;
    };

    for (auto& take : finished)
    {
        auto track = project.findTrack (take.trackId);

        // la prise audio a perdu ses « offset » premiers échantillons (latence compensée)
        const int64 length = take.isMidi ? recorded : recorded - take.offset;

        if (! track.isValid() || spb <= 0 || length <= 0)
        {
            if (! take.isMidi && length <= 0)
                take.file.deleteFile();   // prise plus courte que la latence compensée : rien d'utile
            continue;
        }

        const double startBeat = (double) start / spb;
        const double lengthBeats = (double) length / spb;

        if (! take.isMidi)
        {
            if (lengthBeats > 0.05)
            {
                beginTransaction();
                project.addAudioRegion (track, take.file, startBeat, lengthBeats, 0.0, false, track[IDs::name].toString());
            }
            else
            {
                take.file.deleteFile();
            }
            continue;
        }

        // MIDI : appariement note-on / note-off, recalé de la latence de sortie
        std::vector<NoteData> notes;
        std::map<int, std::pair<int64, int>> held;
        const int64 endTime = start + length;

        for (auto& [rawTime, msg] : midiEvents)
        {
            const int64 time = rawTime - take.offset;

            if (msg.isNoteOn())
            {
                held[msg.getNoteNumber()] = { time, msg.getVelocity() };
            }
            else if (msg.isNoteOff())
            {
                auto it = held.find (msg.getNoteNumber());
                if (it != held.end())
                {
                    notes.push_back ({ msg.getNoteNumber(), (double) it->second.first / spb,
                                       jmax (0.05, (double) (time - it->second.first) / spb), it->second.second });
                    held.erase (it);
                }
            }
        }

        for (auto& [note, onInfo] : held)
            notes.push_back ({ note, (double) onInfo.first / spb, jmax (0.05, (double) (endTime - onInfo.first) / spb), onInfo.second });

        if (notes.empty())
            continue;

        // La région commence à la mesure de départ et se termine à la mesure suivant la fin.
        const double beatsPerBar = project.getBeatsPerBar();
        const double regionStart = std::floor (startBeat / beatsPerBar) * beatsPerBar;
        const double regionEnd = std::ceil ((startBeat + lengthBeats) / beatsPerBar) * beatsPerBar;

        for (auto& n : notes)
            n.start = jmax (0.0, n.start - regionStart);   // note jouée juste avant le début, recalée

        beginTransaction();
        project.addMidiRegion (track, regionStart, jmax (beatsPerBar, regionEnd - regionStart),
                               track[IDs::name].toString(), notes);
    }
}

File AudioEngine::getRecordingsFolder() const
{
    auto projectFile = project.getFile();

    if (projectFile != File())
        return projectFile.getSiblingFile (projectFile.getFileNameWithoutExtension() + " - Audio");

    return Platform::getUserFolder().getChildFile ("Enregistrements");
}

void AudioEngine::ensureInputEnabled (int firstChannel, bool stereo)
{
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return;

    const int available = device->getInputChannelNames().size();

    if (firstChannel + (stereo ? 1 : 0) >= available)
    {
        if (onError)
            onError ("L'entrée "_u + String (firstChannel + 1) + (stereo ? "-" + String (firstChannel + 2) : String())
                     + " n'existe pas sur « "_u + device->getName() + " » ("_u + String (available)
                     + " entrées) : la piste enregistrera du silence. Choisissez une autre entrée dans ses réglages."_u);
    }

    auto setup = deviceManager.getAudioDeviceSetup();
    auto wanted = setup.inputChannels;

    if (setup.useDefaultInputChannels)
        wanted = device->getActiveInputChannels();

    bool changed = false;
    for (int ch = firstChannel; ch <= firstChannel + (stereo ? 1 : 0); ++ch)
    {
        if (ch < available && ! wanted[ch])
        {
            wanted.setBit (ch);
            changed = true;
        }
    }

    if (! changed)
        return;

    setup.useDefaultInputChannels = false;
    setup.inputChannels = wanted;
    const auto err = deviceManager.setAudioDeviceSetup (setup, true);

    if (err.isNotEmpty() && onError)
        onError ("Impossible d'activer l'entrée audio :\n"_u + err);
}

void AudioEngine::setMasterOutput (int firstChannel)
{
    masterOutput = jlimit (0, maxOutputChannels - 2, firstChannel);
    ensureOutputsEnabled();

    const ScopedLock sl (graphLock);
    updateOutputMap (deviceManager.getCurrentAudioDevice());
}

void AudioEngine::updateOutputMap (AudioIODevice* device)
{
    // appelé sous graphLock
    outputActive = 0;
    masterOutL = 0;
    masterOutR = 1;

    if (device == nullptr)
        return;

    const auto active = device->getActiveOutputChannels();
    std::array<int, maxOutputChannels> activeIndexOf;
    int index = 0;

    for (int ch = 0; ch < maxOutputChannels; ++ch)
    {
        activeIndexOf[(size_t) ch] = -1;
        if (active[ch])
        {
            outputActive |= (uint64) 1 << ch;
            activeIndexOf[(size_t) ch] = index;
            outputPhysical[(size_t) index++] = ch;
        }
    }

    // paire principale ; si elle n'est pas active, les deux premières sorties actives
    const int m = masterOutput.load();
    if (activeIndexOf[(size_t) m] >= 0)
    {
        masterOutL = activeIndexOf[(size_t) m];
        masterOutR = activeIndexOf[(size_t) m + 1] >= 0 ? activeIndexOf[(size_t) m + 1] : -1;
    }
    else
    {
        masterOutL = 0;
        masterOutR = index > 1 ? 1 : -1;
    }
}

void AudioEngine::ensureOutputsEnabled()
{
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return;

    // paires demandées : la sortie principale et les sorties séparées des pistes
    std::vector<int> pairs { masterOutput.load() };
    for (auto t : project.getTracks())
    {
        const int o = (int) t.getProperty (IDs::outputChannel, -1);
        if (o >= 0)
            pairs.push_back (o);
    }

    const int available = device->getOutputChannelNames().size();
    auto setup = deviceManager.getAudioDeviceSetup();
    auto wanted = setup.useDefaultOutputChannels ? device->getActiveOutputChannels() : setup.outputChannels;

    bool changed = false;
    for (int first : pairs)
    {
        for (int ch = first; ch <= first + 1; ++ch)
        {
            if (ch >= 0 && ch < jmin (available, maxOutputChannels) && ! wanted[ch])
            {
                wanted.setBit (ch);
                changed = true;
            }
        }
    }

    if (! changed)
        return;

    setup.useDefaultOutputChannels = false;
    setup.outputChannels = wanted;
    const auto err = deviceManager.setAudioDeviceSetup (setup, true);

    if (err.isNotEmpty() && onError)
        onError ("Impossible d'activer la sortie audio :\n"_u + err);
}

const float* AudioEngine::getInput (const float* const* inputs, int numInputs, int physical, int offset) const
{
    if (inputs == nullptr || physical < 0 || physical >= maxInputChannels)
        return nullptr;

    const int index = inputMap[(size_t) physical];

    if (index < 0 || index >= numInputs || inputs[index] == nullptr)
        return nullptr;

    return inputs[index] + offset;
}

int64 AudioEngine::getAudioRecordingOffset() const
{
    const auto correction = (int64) std::round (latencyCorrectionMs.load() * getSampleRate() / 1000.0);
    return jmax<int64> (0, (int64) inputLatency.load() + (int64) outputLatency.load() + correction);
}

int64 AudioEngine::getMidiRecordingOffset() const
{
    return outputLatency.load();
}

float AudioEngine::getTrackLevel (int trackId) const
{
    if (auto* p = findPlayer (trackId))
        return p->level.load();
    return 0.0f;
}

//==============================================================================
// Pré-écoute

void AudioEngine::startPreviewAudio (const File& file, double sourceBpm)
{
    handleUpdateNowIfNeeded();
    auto clip = clipCache.getClip (file);

    if (clip == nullptr)
        return;

    if (sourceBpm <= 0)
        sourceBpm = clip->bpm;

    const double stretch = sourceBpm > 0 ? sourceBpm / project.getTempo() : 1.0;
    auto buffer = clipCache.getResampled (file, getSampleRate() / clip->sampleRate * stretch);

    const ScopedLock sl (graphLock);
    previewEvents.clear();
    previewSynth.reset();
    previewBuffer = buffer;
    previewLength = buffer != nullptr ? buffer->getNumSamples() : 0;
    previewPos = 0;
}

void AudioEngine::startPreviewMidi (const std::vector<NoteData>& notes, double lengthBeats, const String& preset)
{
    const double spb = getSampleRate() * 60.0 / project.getTempo();
    std::vector<MidiEvent> events;

    for (auto& n : notes)
    {
        events.push_back ({ (int64) (n.start * spb), n.pitch, n.velocity, true });
        events.push_back ({ (int64) ((n.start + n.length) * spb) - 1, n.pitch, 0, false });
    }

    std::sort (events.begin(), events.end(), [] (auto& a, auto& b)
    {
        return a.time != b.time ? a.time < b.time : (! a.isOn && b.isOn);
    });

    auto synth = std::make_unique<BuiltinInstrument> (preset);
    synth->setRateAndBufferSizeDetails (getSampleRate(), blockSize);
    synth->prepareToPlay (getSampleRate(), blockSize);
    std::unique_ptr<AudioProcessor> old;

    {
        const ScopedLock sl (graphLock);
        previewBuffer.reset();
        previewEvents = std::move (events);
        old = std::move (previewSynth);
        previewSynth = std::move (synth);
        previewLength = (int64) (lengthBeats * spb);
        previewPos = 0;
    }
}

void AudioEngine::stopPreview()
{
    AudioClipCache::BufferPtr oldBuffer;
    std::unique_ptr<AudioProcessor> oldSynth;

    const ScopedLock sl (graphLock);
    oldBuffer = std::move (previewBuffer);
    oldSynth = std::move (previewSynth);
    previewEvents.clear();
    previewLength = 0;
}

void AudioEngine::renderPreview (AudioBuffer<float>& out, int outOffset, int numSamples)
{
    if (previewLength <= 0)
        return;

    if (previewBuffer != nullptr)
    {
        auto& src = *previewBuffer;
        int done = 0;

        while (done < numSamples)
        {
            const int64 srcPos = previewPos % previewLength;
            const int count = (int) jmin<int64> (numSamples - done, previewLength - srcPos);

            for (int ch = 0; ch < 2; ++ch)
                out.addFrom (ch, outOffset + done, src, jmin (ch, src.getNumChannels() - 1), (int) srcPos, count, 0.8f);

            done += count;
            previewPos += count;
        }
        return;
    }

    if (previewSynth != nullptr && previewScratch.getNumSamples() >= numSamples)
    {
        chunkMidi.clear();
        const int64 startPos = previewPos % previewLength;

        for (int i = 0; i < numSamples; ++i)
        {
            const int64 t = (startPos + i) % previewLength;

            if (t == 0 && i > 0)
                chunkMidi.addEvent (MidiMessage::allNotesOff (1), i);

            auto it = std::lower_bound (previewEvents.begin(), previewEvents.end(), t,
                                        [] (const MidiEvent& e, int64 v) { return e.time < v; });

            for (; it != previewEvents.end() && it->time == t; ++it)
                chunkMidi.addEvent (it->isOn ? MidiMessage::noteOn (1, it->note, (uint8) it->velocity)
                                             : MidiMessage::noteOff (1, it->note), i);
        }

        AudioBuffer<float> view (previewScratch.getArrayOfWritePointers(), 2, numSamples);
        previewSynth->processBlock (view, chunkMidi);

        for (int ch = 0; ch < 2; ++ch)
            out.addFrom (ch, outOffset, view, ch, 0, numSamples, 0.8f);

        previewPos += numSamples;
    }
}

//==============================================================================
// Plugins

AudioEngine::TrackPlayer* AudioEngine::findPlayer (int trackId) const
{
    for (auto& p : players)
        if (p->trackId == trackId)
            return p.get();

    return nullptr;
}

AudioProcessor* AudioEngine::getInstrumentProcessor (int trackId) const
{
    if (auto* p = findPlayer (trackId))
        return p->instrument.get();
    return nullptr;
}

AudioProcessor* AudioEngine::getEffectProcessor (int trackId, const ValueTree& node) const
{
    if (auto* p = findPlayer (trackId))
        for (auto& e : p->effects)
            if (e->node == node)
                return e->processor.get();

    return nullptr;
}

String AudioEngine::getTrackLoadError (int trackId) const
{
    if (auto* p = findPlayer (trackId))
        return p->loadError;
    return {};
}

void AudioEngine::storePluginStates()
{
    auto store = [] (AudioProcessor* proc, ValueTree node)
    {
        if (proc == nullptr || ! node.isValid() || node[IDs::kind].toString() != "plugin")
            return;

        MemoryBlock mb;
        proc->getStateInformation (mb);
        node.setProperty (IDs::state, mb.toBase64Encoding(), nullptr);
    };

    for (auto& p : players)
    {
        store (p->instrument.get(), p->instrumentNode);

        for (auto& e : p->effects)
            store (e->processor.get(), e->node);
    }
}

std::unique_ptr<AudioProcessor> AudioEngine::createProcessor (const ValueTree& node, String& error)
{
    auto proc = pluginHost.createProcessor (node, getSampleRate(), blockSize, error);

    if (proc != nullptr)
        proc->setPlayHead (this);

    return proc;
}

void AudioEngine::destroyProcessors (std::vector<std::unique_ptr<AudioProcessor>>& procs)
{
    for (auto& p : procs)
        if (p != nullptr)
            PluginWindows::closeFor (p.get());

    procs.clear();
}

//==============================================================================
// Compilation du modèle → snapshot

void AudioEngine::valueTreePropertyChanged (ValueTree& tree, const Identifier& prop)
{
    if (prop == IDs::state)
        return;

    if (tree.hasType (IDs::TRACK))
    {
        if (prop == IDs::volume || prop == IDs::pan || prop == IDs::mute || prop == IDs::solo
             || prop == IDs::monitor || prop == IDs::inputChannel || prop == IDs::inputStereo
             || prop == IDs::armed || prop == IDs::outputChannel || prop == IDs::reverbSend || prop == IDs::echoSend || prop == IDs::name
             || prop == IDs::colour)
        {
            if (auto* p = findPlayer (tree[IDs::id]))
                applyTrackParams (*p, tree);

            // écoute de l'entrée : le canal choisi doit être actif dans le périphérique
            if ((prop == IDs::monitor || prop == IDs::inputChannel || prop == IDs::inputStereo || prop == IDs::armed)
                 && (bool) tree[IDs::monitor] && ! Project::isMidiTrack (tree))
                ensureInputEnabled ((int) tree.getProperty (IDs::inputChannel, 0), (bool) tree.getProperty (IDs::inputStereo, false));

            // sortie séparée : la paire choisie doit être active
            if (prop == IDs::outputChannel)
                ensureOutputsEnabled();
            return;
        }
    }

    if (tree.hasType (IDs::PLUGIN) && prop == IDs::bypass)
    {
        if (auto* p = findPlayer (tree.getParent().getParent()[IDs::id]))
            for (auto& e : p->effects)
                if (e->node == tree)
                    e->bypass = (bool) tree[IDs::bypass];
        return;
    }

    if (tree.hasType (IDs::PROJECT))
    {
        if (prop == IDs::masterVolume) { masterVolume = (float) (double) tree[prop]; return; }
        if (prop == IDs::metronome)    { metronomeOn = (bool) tree[prop]; return; }
        if (prop == IDs::autoLimiter)  { autoLimiter = (bool) tree[prop]; return; }
        if (prop == IDs::name || prop == IDs::key) return;
    }

    triggerAsyncUpdate();
}

void AudioEngine::applyTrackParams (TrackPlayer& p, const ValueTree& t)
{
    p.volume = (float) (double) t.getProperty (IDs::volume, 0.8);
    p.pan = (float) (double) t.getProperty (IDs::pan, 0.0);
    p.mute = (bool) t.getProperty (IDs::mute, false);
    p.solo = (bool) t.getProperty (IDs::solo, false);
    p.monitor = (bool) t.getProperty (IDs::monitor, false);
    p.inputChannel = jlimit (0, maxInputChannels - 1, (int) t.getProperty (IDs::inputChannel, 0));
    p.inputStereo = (bool) t.getProperty (IDs::inputStereo, false);
    p.armed = (bool) t.getProperty (IDs::armed, false);
    p.outputChannel = jlimit (-1, maxOutputChannels - 2, (int) t.getProperty (IDs::outputChannel, -1));
    p.reverbSend = (float) (double) t.getProperty (IDs::reverbSend, 0.0);
    p.echoSend = (float) (double) t.getProperty (IDs::echoSend, 0.0);
}

void AudioEngine::handleAsyncUpdate()
{
    masterVolume = (float) (double) project.state.getProperty (IDs::masterVolume, 0.8);
    metronomeOn = (bool) project.state.getProperty (IDs::metronome, false);
    autoLimiter = (bool) project.state.getProperty (IDs::autoLimiter, true);

    syncPlayers (compileSnapshot (getSampleRate()));

    // morceau ouvert ou pistes ajoutées : leurs sorties séparées doivent être actives
    ensureOutputsEnabled();
}

std::unique_ptr<AudioEngine::Snapshot> AudioEngine::compileSnapshot (double sr)
{
    auto s = std::make_unique<Snapshot>();
    s->sampleRate = sr;
    s->tempo = project.getTempo();
    s->numerator = project.getNumerator();
    s->denominator = project.getDenominator();
    s->samplesPerBeat = sr * 60.0 / s->tempo;
    const double spb = s->samplesPerBeat;

    s->cycleEnabled = project.state[IDs::cycleEnabled];
    s->cycleStart = (int64) ((double) project.state[IDs::cycleStart] * spb);
    s->cycleEnd = (int64) ((double) project.state[IDs::cycleEnd] * spb);
    if (s->cycleEnd - s->cycleStart < (int64) spb)
        s->cycleEnabled = false;

    for (auto track : project.getTracks())
    {
        CompiledTrack ct;
        ct.trackId = track[IDs::id];

        for (auto region : track)
        {
            if (! region.hasType (IDs::REGION))
                continue;

            const double start = region[IDs::start];
            const double length = region[IDs::length];
            const double offset = region[IDs::offset];
            const bool looped = region[IDs::looped];

            if (region.hasProperty (IDs::file))
            {
                File file (region[IDs::file].toString());
                auto clip = clipCache.getClip (file);

                if (clip == nullptr)
                    continue;

                const double srcBpm = region[IDs::sourceBpm];
                const double stretch = srcBpm > 0 ? srcBpm / s->tempo : 1.0;

                CompiledAudioRegion r;
                r.buffer = clipCache.getResampled (file, sr / clip->sampleRate * stretch);
                if (r.buffer == nullptr || r.buffer->getNumSamples() == 0)
                    continue;

                r.start = (int64) (start * spb);
                r.end = (int64) ((start + length) * spb);
                r.offset = (int64) (offset * spb);
                r.looped = looped;

                if (looped)
                {
                    // seule la portion du fichier couverte par la région au moment du bouclage est répétée
                    const int64 bufLen = r.buffer->getNumSamples();
                    r.loopStart = jlimit<int64> (0, bufLen - 1, (int64) ((double) region[IDs::loopStart] * spb));
                    r.loopLength = (int64) ((double) region.getProperty (IDs::contentLength, length) * spb);
                    if (r.loopLength <= 0 || r.loopStart + r.loopLength > bufLen)
                        r.loopLength = bufLen - r.loopStart;
                }

                r.gain = (float) (double) region.getProperty (IDs::gain, 1.0);
                ct.audio.push_back (std::move (r));
            }
            else
            {
                const double content = jmax (0.25, (double) region.getProperty (IDs::contentLength, length));

                auto addNote = [&] (double relStart, double noteLen, int pitch, int vel)
                {
                    if (relStart < 0 || relStart >= length)
                        return;
                    const double relEnd = jmin (relStart + noteLen, length);
                    ct.midi.push_back ({ (int64) ((start + relStart) * spb), pitch, vel, true });
                    ct.midi.push_back ({ (int64) ((start + relEnd) * spb) - 1, pitch, 0, false });
                };

                for (auto note : region)
                {
                    const double ns = note[IDs::start];
                    const double nl = note[IDs::length];
                    const int pitch = note[IDs::pitch];
                    const int vel = jlimit (1, 127, (int) note[IDs::velocity]);

                    if (! looped)
                    {
                        addNote (ns - offset, nl, pitch, vel);
                    }
                    else
                    {
                        auto rep = (int64) std::ceil ((offset - ns - nl) / content);
                        for (;; ++rep)
                        {
                            const double rel = ns + (double) rep * content - offset;
                            if (rel >= length)
                                break;
                            addNote (rel, jmin (nl, content), pitch, vel);
                        }
                    }
                }
            }
        }

        std::sort (ct.midi.begin(), ct.midi.end(), [] (const MidiEvent& a, const MidiEvent& b)
        {
            return a.time != b.time ? a.time < b.time : (! a.isOn && b.isOn);
        });

        s->tracks.push_back (std::move (ct));
    }

    return s;
}

void AudioEngine::syncPlayers (std::unique_ptr<Snapshot> newSnapshot)
{
    // 1) Préparation hors verrou : nouveaux processeurs à créer
    struct EffectPlan
    {
        int reuseIndex = -1;
        std::unique_ptr<Effect> fresh;
    };

    struct TrackPlan
    {
        ValueTree track;
        TrackPlayer* existing = nullptr;
        std::unique_ptr<TrackPlayer> fresh;
        bool replaceInstrument = false;
        std::unique_ptr<AudioProcessor> instrument;
        ValueTree instrumentNode;
        String instrumentKey, error;
        bool effectsChanged = false;
        std::vector<EffectPlan> effects;
    };

    std::vector<TrackPlan> plans;

    for (auto track : project.getTracks())
    {
        TrackPlan plan;
        plan.track = track;
        plan.existing = findPlayer (track[IDs::id]);

        TrackPlayer* p = plan.existing;
        if (p == nullptr)
        {
            plan.fresh = std::make_unique<TrackPlayer>();
            plan.fresh->trackId = track[IDs::id];
            p = plan.fresh.get();
        }

        p->isMidi = Project::isMidiTrack (track);
        applyTrackParams (*p, track);

        // Instrument
        auto instNode = track.getChildWithName (IDs::INSTRUMENT);
        const auto key = p->isMidi ? PluginHost::getProcessorKey (instNode) : String();
        plan.instrumentNode = instNode;
        plan.instrumentKey = key;

        if (key != p->instrumentKey || (p->instrument == nullptr && key.isNotEmpty() && p->loadError.isEmpty()))
        {
            plan.replaceInstrument = true;
            if (key.isNotEmpty())
                plan.instrument = createProcessor (instNode, plan.error);
        }

        // Effets
        auto fxList = track.getChildWithName (IDs::EFFECTS);
        plan.effectsChanged = (fxList.getNumChildren() != (int) p->effects.size());

        for (int i = 0; i < fxList.getNumChildren(); ++i)
        {
            auto node = fxList.getChild (i);
            const auto fxKey = PluginHost::getProcessorKey (node);
            EffectPlan ep;

            for (int j = 0; j < (int) p->effects.size(); ++j)
                if (p->effects[(size_t) j]->node == node && p->effects[(size_t) j]->key == fxKey)
                    ep.reuseIndex = j;

            if (ep.reuseIndex != i)
                plan.effectsChanged = true;

            if (ep.reuseIndex < 0)
            {
                ep.fresh = std::make_unique<Effect>();
                ep.fresh->node = node;
                ep.fresh->key = fxKey;
                ep.fresh->bypass = (bool) node[IDs::bypass];
                String err;
                ep.fresh->processor = createProcessor (node, err);
                if (ep.fresh->processor == nullptr && err.isNotEmpty())
                    plan.error = err;
            }

            plan.effects.push_back (std::move (ep));
        }

        plans.push_back (std::move (plan));
    }

    // 2) Échange sous verrou
    std::vector<std::unique_ptr<AudioProcessor>> graveyard;
    std::vector<std::unique_ptr<TrackPlayer>> removedPlayers;
    std::unique_ptr<Snapshot> oldSnapshot;

    {
        const ScopedLock sl (graphLock);

        // conserver la position musicale si le tempo a changé
        if (snapshot != nullptr && snapshot->samplesPerBeat > 0 && newSnapshot->samplesPerBeat > 0
             && snapshot->samplesPerBeat != newSnapshot->samplesPerBeat && ! recording)
            position = (int64) ((double) position.load() * newSnapshot->samplesPerBeat / snapshot->samplesPerBeat);

        std::vector<std::unique_ptr<TrackPlayer>> newPlayers;

        for (auto& plan : plans)
        {
            std::unique_ptr<TrackPlayer> player;

            if (plan.existing != nullptr)
            {
                for (auto& old : players)
                    if (old.get() == plan.existing)
                        player = std::move (old);
            }
            else
            {
                player = std::move (plan.fresh);
            }

            if (player == nullptr)
                continue;

            if (plan.replaceInstrument)
            {
                graveyard.push_back (std::move (player->instrument));
                player->instrument = std::move (plan.instrument);
                player->instrumentKey = plan.instrumentKey;
                player->midi.clear();
            }

            player->instrumentNode = plan.instrumentNode;

            if (plan.effectsChanged)
            {
                std::vector<std::unique_ptr<Effect>> newEffects;

                for (auto& ep : plan.effects)
                {
                    if (ep.reuseIndex >= 0)
                        newEffects.push_back (std::move (player->effects[(size_t) ep.reuseIndex]));
                    else
                        newEffects.push_back (std::move (ep.fresh));
                }

                for (auto& e : player->effects)
                    if (e != nullptr)
                        graveyard.push_back (std::move (e->processor));

                player->effects = std::move (newEffects);
            }

            if (plan.error.isNotEmpty() || plan.replaceInstrument)
                player->loadError = plan.error;

            // taille du buffer = max des canaux de la chaîne
            int numChannels = 2;
            auto consider = [&] (AudioProcessor* proc)
            {
                if (proc != nullptr)
                    numChannels = jmax (numChannels, proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels());
            };
            consider (player->instrument.get());
            for (auto& e : player->effects)
                consider (e->processor.get());

            if (player->buffer.getNumChannels() != numChannels || player->buffer.getNumSamples() != blockSize)
                player->buffer.setSize (numChannels, blockSize, false, true, true);

            player->compiled = nullptr;
            for (auto& ct : newSnapshot->tracks)
                if (ct.trackId == player->trackId)
                    player->compiled = &ct;

            newPlayers.push_back (std::move (player));
        }

        for (auto& old : players)
            if (old != nullptr)
                removedPlayers.push_back (std::move (old));

        players = std::move (newPlayers);
        oldSnapshot = std::move (snapshot);
        snapshot = std::move (newSnapshot);
    }

    // 3) Destruction hors verrou
    for (auto& p : removedPlayers)
    {
        graveyard.push_back (std::move (p->instrument));
        for (auto& e : p->effects)
            graveyard.push_back (std::move (e->processor));
    }

    destroyProcessors (graveyard);

    for (auto& plan : plans)
        if (plan.error.isNotEmpty() && onError)
            onError ("Piste « "_u + plan.track[IDs::name].toString() + " » : "_u + plan.error);
}

//==============================================================================
// Audio

void AudioEngine::prepareAll()
{
    const double sr = getSampleRate();
    const int bs = jmax (32, blockSize);

    masterBuffer.setSize (2, bs);
    reverbBus.setSize (2, bs);
    echoBus.setSize (2, bs);
    previewScratch.setSize (2, bs);
    directBuffer.setSize (maxOutputChannels, bs);
    directBuffer.clear();
    directUsed = 0;
    liveMidi.ensureSize (4096);
    chunkMidi.ensureSize (4096);
    reverb.setSampleRate (sr);
    reverb.reset();
    echoLine.setSize (2, (int) (sr * 4.0) + 1);
    echoLine.clear();
    echoWritePos = 0;
    midiCollector.reset (sr);
}

void AudioEngine::audioDeviceAboutToStart (AudioIODevice* device)
{
    const double newRate = device->getCurrentSampleRate();
    const int newBlock = device->getCurrentBufferSizeSamples();
    inputLatency = jmax (0, device->getInputLatencyInSamples());
    outputLatency = jmax (0, device->getOutputLatencyInSamples());

    // le callback ne reçoit que les entrées actives, dans l'ordre : index = rang parmi elles
    std::array<int, maxInputChannels> map;
    const auto active = device->getActiveInputChannels();
    int index = 0;
    for (int ch = 0; ch < maxInputChannels; ++ch)
        map[(size_t) ch] = active[ch] ? index++ : -1;

    const ScopedLock sl (graphLock);
    inputMap = map;
    updateOutputMap (device);
    const bool changed = newRate != sampleRate || newBlock != blockSize;
    sampleRate = newRate;
    blockSize = newBlock;
    prepareAll();

    if (changed)
    {
        auto prepare = [&] (AudioProcessor* p)
        {
            if (p != nullptr)
            {
                p->releaseResources();
                p->setRateAndBufferSizeDetails (sampleRate, blockSize);
                p->prepareToPlay (sampleRate, blockSize);
            }
        };

        for (auto& p : players)
        {
            prepare (p->instrument.get());
            for (auto& e : p->effects)
                prepare (e->processor.get());
            p->buffer.setSize (jmax (2, p->buffer.getNumChannels()), blockSize, false, true, true);
        }

        prepare (previewSynth.get());
        triggerAsyncUpdate();
    }
}

void AudioEngine::audioDeviceStopped()
{
    // On garde les plugins préparés : l'export hors-ligne retire temporairement ce callback.
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                    float* const* outputs, int numOutputs,
                                                    int numSamples, const AudioIODeviceCallbackContext&)
{
    ScopedNoDenormals noDenormals;

    int done = 0;

    while (done < numSamples)
    {
        const int n = jmin (numSamples - done, masterBuffer.getNumSamples());
        AudioBuffer<float> view (masterBuffer.getArrayOfWritePointers(), 2, n);

        const float* offsetInputs[maxInputChannels] = {};
        const int numIn = jmin (numInputs, maxInputChannels);
        for (int i = 0; i < numIn; ++i)
            offsetInputs[i] = inputs[i] != nullptr ? inputs[i] + done : nullptr;

        renderBlock (view, n, offsetInputs, numIn, true);

        // mixage principal sur sa paire, sorties séparées des pistes sur les leurs, silence ailleurs
        // (renderBlock a rempli directBuffer et directUsed sous graphLock ; seul ce thread les lit ici)
        for (int a = 0; a < numOutputs; ++a)
        {
            auto* dest = outputs[a];
            if (dest == nullptr)
                continue;

            dest += done;

            if (a == masterOutL)
                FloatVectorOperations::copy (dest, view.getReadPointer (0), n);
            else if (a == masterOutR)
                FloatVectorOperations::copy (dest, view.getReadPointer (1), n);
            else
                FloatVectorOperations::clear (dest, n);

            const int physical = a < maxOutputChannels ? outputPhysical[(size_t) a] : -1;
            if (physical >= 0 && (directUsed & ((uint64) 1 << physical)) != 0)
                FloatVectorOperations::add (dest, directBuffer.getReadPointer (physical), n);
        }

        done += n;
    }
}

void AudioEngine::renderBlock (AudioBuffer<float>& out, int numSamples,
                               const float* const* inputs, int numInputs, bool live)
{
    out.clear();

    const ScopedLock sl (graphLock);

    // sorties séparées : on repart de zéro pour ce bloc
    for (int ch = 0; ch < maxOutputChannels; ++ch)
        if ((directUsed & ((uint64) 1 << ch)) != 0)
            directBuffer.clear (ch, 0, directBuffer.getNumSamples());
    directUsed = 0;

    liveMidi.clear();

    if (live)
    {
        midiCollector.removeNextBlockOfMessages (liveMidi, numSamples);
        keyboardState.processNextMidiBuffer (liveMidi, 0, numSamples, true);
    }

    if (snapshot == nullptr || snapshot->sampleRate != getSampleRate())
        return;

    int done = 0;

    while (done < numSamples)
    {
        int chunk = numSamples - done;
        int64 pos = position.load();

        const bool useCycle = playing && snapshot->cycleEnabled && ! recording && ! offline;

        if (useCycle && pos >= snapshot->cycleEnd)
        {
            pos = snapshot->cycleStart;
            position = pos;
            needsAllNotesOff = true;
        }

        if (useCycle && pos < snapshot->cycleEnd)
            chunk = (int) jmin<int64> (chunk, snapshot->cycleEnd - pos);

        renderChunk (out, done, chunk, pos, inputs, numInputs, done, live);

        if (playing)
        {
            int64 next = pos + chunk;

            if (useCycle && next >= snapshot->cycleEnd)
            {
                next = snapshot->cycleStart;
                needsAllNotesOff = true;
            }

            position = next;
        }

        done += chunk;
    }
}

void AudioEngine::addAudioRegions (TrackPlayer& tp, int64 pos, int numSamples)
{
    const int64 blockEnd = pos + numSamples;

    for (auto& r : tp.compiled->audio)
    {
        if (r.end <= pos || r.start >= blockEnd)
            continue;

        auto& src = *r.buffer;
        const int64 srcLen = src.getNumSamples();
        int64 t = jmax (pos, r.start);
        const int64 to = jmin (blockEnd, r.end);

        while (t < to)
        {
            int64 srcPos = t - r.start + r.offset;
            int64 srcEnd = srcLen;

            if (r.looped)
            {
                auto phase = (srcPos - r.loopStart) % r.loopLength;
                if (phase < 0)
                    phase += r.loopLength;
                srcPos = r.loopStart + phase;
                srcEnd = r.loopStart + r.loopLength;
            }
            else if (srcPos >= srcLen)
            {
                break;
            }

            const int count = (int) jmin (to - t, srcEnd - srcPos);

            for (int ch = 0; ch < 2; ++ch)
                tp.buffer.addFrom (ch, (int) (t - pos), src, jmin (ch, src.getNumChannels() - 1), (int) srcPos, count, r.gain);

            t += count;
        }
    }
}

void AudioEngine::addMidiEvents (TrackPlayer& tp, int64 pos, int numSamples)
{
    auto& events = tp.compiled->midi;
    auto it = std::lower_bound (events.begin(), events.end(), pos,
                                [] (const MidiEvent& e, int64 v) { return e.time < v; });

    for (; it != events.end() && it->time < pos + numSamples; ++it)
    {
        const int offset = (int) (it->time - pos);
        tp.midi.addEvent (it->isOn ? MidiMessage::noteOn (1, it->note, (uint8) it->velocity)
                                   : MidiMessage::noteOff (1, it->note), offset);
    }
}

void AudioEngine::renderChunk (AudioBuffer<float>& out, int outOffset, int numSamples, int64 pos,
                               const float* const* inputs, int numInputs, int inputOffset, bool live)
{
    const bool isPlaying = playing.load();
    const bool allNotesOff = needsAllNotesOff.exchange (false);
    const int selected = selectedTrack.load();

    // MIDI live de ce morceau de bloc
    chunkMidi.clear();
    chunkMidi.addEvents (liveMidi, outOffset, numSamples, -outOffset);

    // Enregistrement
    if (recording && isPlaying && live)
    {
        // canal absent (périphérique changé en cours de prise) : silence
        previewScratch.clear (0, 0, numSamples);
        const float* silence = previewScratch.getReadPointer (0);

        for (auto& take : takes)
        {
            if (take.writer == nullptr)
                continue;

            // compensation de latence : le début de l'entrée précède le premier son entendu
            const int skip = (int) jmin<int64> (take.skipLeft, numSamples);
            take.skipLeft -= skip;
            const int toWrite = numSamples - skip;

            if (toWrite <= 0)
                continue;

            const float* chans[2] = { silence, silence };
            for (int c = 0; c < (take.stereo ? 2 : 1); ++c)
                if (auto* in = getInput (inputs, numInputs, take.inputChannel + c, inputOffset + skip))
                    chans[c] = in;

            take.writer->write (chans, toWrite);
        }

        // positions brutes : chaque prise MIDI retire sa compensation à la fin
        if (recordHasMidi)
            for (const auto meta : chunkMidi)
                if (recordedMidi.size() < recordedMidi.capacity())
                    recordedMidi.emplace_back (pos + meta.samplePosition, meta.getMessage());

        recordedSamples += numSamples;
    }

    bool anySolo = false;
    for (auto& p : players)
        anySolo = anySolo || p->solo.load();

    reverbBus.clear (0, numSamples);
    echoBus.clear (0, numSamples);

    const bool limiterOn = autoLimiter.load();

    for (auto& pp : players)
    {
        auto& tp = *pp;
        const int numCh = tp.buffer.getNumChannels();

        if (tp.buffer.getNumSamples() < numSamples)
            continue;

        AudioBuffer<float> view (tp.buffer.getArrayOfWritePointers(), numCh, numSamples);
        view.clear();
        tp.midi.clear();

        if (allNotesOff)
        {
            tp.midi.addEvent (MidiMessage::allNotesOff (1), 0);
            tp.midi.addEvent (MidiMessage::allSoundOff (1), 0);
        }

        if (isPlaying && tp.compiled != nullptr)
        {
            if (tp.isMidi)
                addMidiEvents (tp, pos, numSamples);
            else
                addAudioRegions (tp, pos, numSamples);
        }

        // jeu en direct : la piste sélectionnée et les pistes armées
        if (live && (tp.trackId == selected || tp.armed.load()))
        {
            if (tp.isMidi)
            {
                tp.midi.addEvents (chunkMidi, 0, numSamples, 0);
            }
            else if (tp.monitor)
            {
                // entrée mono : au centre ; paire stéréo : gauche / droite
                const int in = tp.inputChannel.load();
                const float* left = getInput (inputs, numInputs, in, inputOffset);
                const float* right = tp.inputStereo.load() ? getInput (inputs, numInputs, in + 1, inputOffset) : left;

                if (left != nullptr)  view.addFrom (0, 0, left, numSamples);
                if (right != nullptr) view.addFrom (1, 0, right, numSamples);
            }
        }

        if (tp.isMidi)
        {
            if (tp.instrument != nullptr)
                tp.instrument->processBlock (view, tp.midi);
            else
                view.clear();
        }

        for (auto& fx : tp.effects)
        {
            if (fx->processor != nullptr && ! fx->bypass.load())
            {
                emptyMidi.clear();
                fx->processor->processBlock (view, emptyMidi);
            }
        }

        // limiteur automatique : une piste trop forte (prise, plugin) ne sature pas le mixage
        if (limiterOn)
        {
            tp.limiter.prepare (getSampleRate());
            if (! tp.limiterActive)
                tp.limiter.reset();
            tp.limiter.process (view.getWritePointer (0), view.getWritePointer (1), numSamples);
        }
        tp.limiterActive = limiterOn;

        const bool audible = ! tp.mute.load() && (! anySolo || tp.solo.load());

        // pan à puissance constante
        const float vol = audible ? tp.volume.load() : 0.0f;
        const float panPos = (tp.pan.load() + 1.0f) * 0.25f * MathConstants<float>::pi;
        const float gainL = vol * std::cos (panPos) * MathConstants<float>::sqrt2;
        const float gainR = vol * std::sin (panPos) * MathConstants<float>::sqrt2;

        // sortie séparée (en direct seulement : l'export mixe tout sur la sortie principale),
        // si sa paire est active ; sinon la piste reste dans le mixage principal
        const int o = tp.outputChannel.load();
        const bool direct = live && o >= 0 && o + 1 < maxOutputChannels && (outputActive & ((uint64) 1 << o)) != 0;

        if (direct)
        {
            directBuffer.addFromWithRamp (o,     outOffset, view.getReadPointer (0), numSamples, tp.lastGainL, gainL);
            directBuffer.addFromWithRamp (o + 1, outOffset, view.getReadPointer (1), numSamples, tp.lastGainR, gainR);
            directUsed |= ((uint64) 3 << o);
        }
        else
        {
            out.addFromWithRamp (0, outOffset, view.getReadPointer (0), numSamples, tp.lastGainL, gainL);
            out.addFromWithRamp (1, outOffset, view.getReadPointer (1), numSamples, tp.lastGainR, gainR);
        }

        if (audible)
        {
            const float rv = tp.reverbSend.load() * vol;
            const float ec = tp.echoSend.load() * vol;
            for (int ch = 0; ch < 2; ++ch)
            {
                if (rv > 0.0f) reverbBus.addFrom (ch, 0, view, ch, 0, numSamples, rv);
                if (ec > 0.0f) echoBus.addFrom (ch, 0, view, ch, 0, numSamples, ec);
            }
        }

        tp.lastGainL = gainL;
        tp.lastGainR = gainR;

        const float peak = audible ? jmax (view.getMagnitude (0, 0, numSamples), view.getMagnitude (1, 0, numSamples)) * vol : 0.0f;
        tp.level = jmax (peak, tp.level.load() * 0.9f);
    }

    processMasterEffects (out, outOffset, numSamples);

    if (live)
    {
        if (isPlaying && metronomeOn.load())
            renderMetronome (out, outOffset, numSamples, pos);

        renderPreview (out, outOffset, numSamples);
    }

    const float mv = masterVolume.load();
    out.applyGain (outOffset, numSamples, mv);

    // limiteur automatique de la sortie : pas de saturation numérique, même quand tout pousse
    if (limiterOn)
    {
        masterLimiter.prepare (getSampleRate());
        if (! masterLimiterActive)
            masterLimiter.reset();
        masterLimiter.process (out.getWritePointer (0, outOffset), out.getWritePointer (1, outOffset), numSamples);
    }
    masterLimiterActive = limiterOn;

    masterLevel = jmax (out.getMagnitude (outOffset, numSamples), masterLevel.load() * 0.9f);
}

void AudioEngine::processMasterEffects (AudioBuffer<float>& out, int outOffset, int numSamples)
{
    reverb.processStereo (reverbBus.getWritePointer (0), reverbBus.getWritePointer (1), numSamples);

    const int delaySamples = jlimit (1, echoLine.getNumSamples() - 1,
                                     (int) (snapshot->samplesPerBeat * echoBeats));
    const int lineLen = echoLine.getNumSamples();

    for (int i = 0; i < numSamples; ++i)
    {
        const int readPos = (echoWritePos - delaySamples + lineLen) % lineLen;

        for (int ch = 0; ch < 2; ++ch)
        {
            // ping-pong : chaque répétition change de côté
            const float delayed = echoLine.getSample (1 - ch, readPos);
            echoLine.setSample (ch, echoWritePos, echoBus.getSample (ch, i) + delayed * echoFeedback);
            out.addSample (ch, outOffset + i, delayed + reverbBus.getSample (ch, i) * 0.6f);
        }

        echoWritePos = (echoWritePos + 1) % lineLen;
    }
}

void AudioEngine::renderMetronome (AudioBuffer<float>& out, int outOffset, int numSamples, int64 pos)
{
    const double spb = snapshot->samplesPerBeat;
    const double beatLen = spb * 4.0 / snapshot->denominator;
    const int clickLen = (int) (getSampleRate() * clickLengthMs / 1000.0);

    auto beat = (int64) std::ceil ((double) pos / beatLen);
    int nextClick = (int) ((double) beat * beatLen - (double) pos);

    for (int i = 0; i < numSamples; ++i)
    {
        if (i == nextClick)
        {
            clickSamplesLeft = clickLen;
            clickPhase = 0.0f;
            clickFreq = (beat % snapshot->numerator == 0) ? 1600.0f : 1000.0f;
            ++beat;
            nextClick = (int) ((double) beat * beatLen - (double) pos);
        }

        if (clickSamplesLeft > 0)
        {
            const float env = (float) clickSamplesLeft / (float) clickLen;
            const float s = std::sin (clickPhase) * env * env * 0.5f;
            clickPhase += MathConstants<float>::twoPi * clickFreq / (float) getSampleRate();
            out.addSample (0, outOffset + i, s);
            out.addSample (1, outOffset + i, s);
            --clickSamplesLeft;
        }
    }
}

Optional<AudioPlayHead::PositionInfo> AudioEngine::getPosition() const
{
    PositionInfo info;

    if (snapshot == nullptr)
        return info;

    const double spb = snapshot->samplesPerBeat;
    const auto pos = position.load();
    const double ppq = spb > 0 ? (double) pos / spb : 0.0;
    const double beatsPerBar = snapshot->numerator * 4.0 / snapshot->denominator;

    info.setBpm (snapshot->tempo);
    info.setTimeSignature (TimeSignature { snapshot->numerator, snapshot->denominator });
    info.setTimeInSamples (pos);
    info.setTimeInSeconds ((double) pos / getSampleRate());
    info.setPpqPosition (ppq);
    info.setPpqPositionOfLastBarStart (std::floor (ppq / beatsPerBar) * beatsPerBar);
    info.setIsPlaying (playing.load());
    info.setIsRecording (recording.load());
    info.setIsLooping (snapshot->cycleEnabled);

    if (snapshot->cycleEnabled && spb > 0)
        info.setLoopPoints (LoopPoints { (double) snapshot->cycleStart / spb, (double) snapshot->cycleEnd / spb });

    return info;
}

//==============================================================================
// Export

void AudioEngine::beginOfflineRender()
{
    stop();
    stopPreview();
    handleUpdateNowIfNeeded();
    deviceManager.removeAudioCallback (this);

    if (sampleRate <= 0)
    {
        sampleRate = 44100.0;
        prepareAll();
        triggerAsyncUpdate();
        handleUpdateNowIfNeeded();
    }

    // l'export repart d'un état propre, sans résidu de la lecture précédente
    masterLimiterActive = false;
    for (auto& p : players)
        p->limiterActive = false;

    offline = true;
}

void AudioEngine::endOfflineRender()
{
    offline = false;
    playing = false;
    position = 0;
    needsAllNotesOff = true;

    for (auto& p : players)
    {
        if (p->instrument != nullptr) p->instrument->setNonRealtime (false);
        for (auto& e : p->effects)
            if (e->processor != nullptr) e->processor->setNonRealtime (false);
    }

    deviceManager.addAudioCallback (this);
}

bool AudioEngine::renderToFile (const File& file, int bitDepth,
                                const std::function<bool (double)>& progressCallback, String& error)
{
    // le morceau entier, parties comprises (une fin silencieuse de partie fait partie du morceau)
    const double endBeat = project.getEndBeat() > 0.0 ? project.getSongEndBeat() : 0.0;

    if (endBeat <= 0.0)
    {
        error = "Le morceau est vide : rien à exporter."_u;
        return false;
    }

    AudioFormat* format = nullptr;
    WavAudioFormat wav;
    AiffAudioFormat aiff;
    FlacAudioFormat flac;

    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".aif" || ext == ".aiff")  format = &aiff;
    else if (ext == ".flac")              format = &flac;
    else                                  format = &wav;

    if (format == &flac)
        bitDepth = jmin (bitDepth, 24);

    file.deleteFile();
    std::unique_ptr<OutputStream> stream (file.createOutputStream().release());

    if (stream == nullptr)
    {
        error = "Impossible d'écrire "_u + file.getFullPathName();
        return false;
    }

    auto writer = format->createWriterFor (stream, AudioFormatWriterOptions{}
                                                       .withSampleRate (getSampleRate())
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (bitDepth));
    if (writer == nullptr)
    {
        error = "Format de sortie non pris en charge.";
        return false;
    }

    double spb;
    {
        const ScopedLock sl (graphLock);
        spb = snapshot != nullptr ? snapshot->samplesPerBeat : getSampleRate() * 0.5;

        for (auto& p : players)
        {
            if (p->instrument != nullptr) p->instrument->setNonRealtime (true);
            for (auto& e : p->effects)
                if (e->processor != nullptr) e->processor->setNonRealtime (true);
        }

        reverb.reset();
        echoLine.clear();
    }

    const int64 total = (int64) (endBeat * spb + getSampleRate() * 2.0);  // + 2 s de queue (réverb…)
    position = 0;
    needsAllNotesOff = true;
    playing = true;

    AudioBuffer<float> buffer (2, masterBuffer.getNumSamples());
    int64 done = 0;
    bool ok = true;

    while (done < total)
    {
        const int n = (int) jmin<int64> (buffer.getNumSamples(), total - done);
        AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, n);
        renderBlock (view, n, nullptr, 0, false);

        if (! writer->writeFromAudioSampleBuffer (view, 0, n))
        {
            error = "Erreur d'écriture (disque plein ?)"_u;
            ok = false;
            break;
        }

        done += n;

        if (progressCallback && ! progressCallback ((double) done / (double) total))
        {
            error = "Export annulé."_u;
            ok = false;
            break;
        }
    }

    playing = false;
    writer.reset();

    if (! ok)
        file.deleteFile();

    return ok;
}
