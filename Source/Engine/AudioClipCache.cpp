#include "AudioClipCache.h"

using namespace juce;

double AudioClipCache::bpmFromMetadata (const StringPairArray& meta)
{
    for (auto key : { "tempo", "beats per minute", "bpm", "acid tempo" })
    {
        const auto v = meta.getValue (key, {});
        if (v.getDoubleValue() > 20.0)
            return v.getDoubleValue();
    }

    return 0.0;
}

double AudioClipCache::readBpmFromMetadata (const File& file)
{
    std::unique_ptr<AudioFormatReader> reader (formatManager.createReaderFor (file));
    return reader != nullptr ? bpmFromMetadata (reader->metadataValues) : 0.0;
}

AudioClipCache::ClipPtr AudioClipCache::getClip (const File& file)
{
    const auto key = file.getFullPathName();

    {
        const ScopedLock sl (lock);
        auto it = clips.find (key);
        if (it != clips.end())
            return it->second;
    }

    std::unique_ptr<AudioFormatReader> reader (formatManager.createReaderFor (file));

    if (reader == nullptr)
        return nullptr;

    auto clip = std::make_shared<Clip>();
    const auto numChannels = (int) jlimit (1u, 2u, reader->numChannels);
    const auto numSamples = (int) jmin<int64> (reader->lengthInSamples, std::numeric_limits<int>::max() / 2);
    clip->buffer.setSize (numChannels, numSamples);
    clip->sampleRate = reader->sampleRate > 0 ? reader->sampleRate : 44100.0;
    clip->bpm = bpmFromMetadata (reader->metadataValues);
    reader->read (&clip->buffer, 0, numSamples, 0, true, numChannels > 1);

    const ScopedLock sl (lock);
    clips[key] = clip;
    return clip;
}

AudioClipCache::BufferPtr AudioClipCache::getResampled (const File& file, double lengthRatio)
{
    const auto key = file.getFullPathName() + "|" + String (lengthRatio, 6);

    {
        const ScopedLock sl (lock);
        auto it = resampled.find (key);
        if (it != resampled.end())
            return it->second;
    }

    auto clip = getClip (file);

    if (clip == nullptr)
        return nullptr;

    std::shared_ptr<AudioBuffer<float>> out;

    if (std::abs (lengthRatio - 1.0) < 1.0e-6)
    {
        out = std::make_shared<AudioBuffer<float>> (clip->buffer);
    }
    else
    {
        const int inLen = clip->buffer.getNumSamples();
        const int outLen = (int) std::ceil (inLen * lengthRatio);
        out = std::make_shared<AudioBuffer<float>> (clip->buffer.getNumChannels(), outLen);

        for (int ch = 0; ch < clip->buffer.getNumChannels(); ++ch)
        {
            // marge de zéros pour que l'interpolateur puisse lire au-delà de la fin
            HeapBlock<float> padded ((size_t) inLen + 8, true);
            FloatVectorOperations::copy (padded.get(), clip->buffer.getReadPointer (ch), inLen);

            LagrangeInterpolator interp;
            interp.process (1.0 / lengthRatio, padded.get(), out->getWritePointer (ch), outLen);
        }
    }

    const ScopedLock sl (lock);
    resampled[key] = out;
    return out;
}

AudioClipCache::PeaksPtr AudioClipCache::getPeaks (const File& file)
{
    const auto key = file.getFullPathName();

    {
        const ScopedLock sl (lock);
        auto it = peaks.find (key);
        if (it != peaks.end())
            return it->second;
    }

    auto clip = getClip (file);

    if (clip == nullptr)
        return nullptr;

    auto p = std::make_shared<Peaks>();
    p->sampleRate = clip->sampleRate;
    p->numSamples = clip->buffer.getNumSamples();
    const int n = (int) ((p->numSamples + p->samplesPerPeak - 1) / p->samplesPerPeak);
    p->mins.resize ((size_t) n);
    p->maxs.resize ((size_t) n);

    for (int i = 0; i < n; ++i)
    {
        const int s0 = i * p->samplesPerPeak;
        const int len = jmin (p->samplesPerPeak, (int) p->numSamples - s0);
        float lo = 0.0f, hi = 0.0f;

        for (int ch = 0; ch < clip->buffer.getNumChannels(); ++ch)
        {
            auto r = clip->buffer.findMinMax (ch, s0, len);
            lo = jmin (lo, r.getStart());
            hi = jmax (hi, r.getEnd());
        }

        p->mins[(size_t) i] = lo;
        p->maxs[(size_t) i] = hi;
    }

    const ScopedLock sl (lock);
    peaks[key] = p;
    return p;
}

void AudioClipCache::clearResampled()
{
    const ScopedLock sl (lock);
    resampled.clear();
}
