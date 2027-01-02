#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <vector>

namespace rs {
constexpr int kTracks = 8, kBars = 32, kSteps = 16;

struct Clip { int start, len; };

struct Track
{
    juce::String name, path;
    juce::Colour colour;
    juce::AudioBuffer<float> audio;
    double rate = 44100;
    bool steps[kSteps] {};
    std::vector<Clip> clips;
    float vol = 0.75f, pan = 0;
    bool mute = false, solo = false;
    std::atomic<float> level { 0 };

    // mas de 3 s = pista de audio; menos = golpe disparado por el rack
    bool isLong() const { return audio.getNumSamples() > rate * 3; }
    int clipAt (int bar) const
    {
        for (int i = 0; i < (int) clips.size(); ++i)
            if (bar >= clips[(size_t) i].start && bar < clips[(size_t) i].start + clips[(size_t) i].len) return i;
        return -1;
    }
};

struct Cursor
{
    double pos = 0, voice[kTracks];
    int step = -1;
    Cursor() { rewind(); }
    void rewind() { pos = 0; step = -1; for (auto& v : voice) v = -1; }
};

struct Engine
{
    std::array<Track, kTracks> tracks;
    juce::CriticalSection lock;
    Cursor cursor;
    double bpm = 120, sampleRate = 48000;
    float master = 0.75f;
    bool loop = true;
    std::atomic<bool> playing { false };
    std::atomic<float> masterLevel { 0 };

    Engine() { reset(); }

    void reset()
    {
        const char* names[] = { "Kick", "Snare", "Hi-hat", "808 Bass", "Audio 1", "Audio 2", "Audio 3", "Voz" };
        const juce::uint32 colours[] = { 0xffd8747c, 0xffd99a62, 0xffc9b866, 0xff6fbf9b, 0xff8f86d6, 0xff6d9fd0, 0xff9bb86a, 0xffc57fb4 };
        const juce::ScopedLock sl (lock);
        bpm = 120; master = 0.75f; cursor.rewind();
        for (int i = 0; i < kTracks; ++i)
        {
            auto& t = tracks[(size_t) i];
            t.name = names[i]; t.colour = juce::Colour (colours[i]); t.path.clear();
            t.vol = 0.75f; t.pan = 0; t.mute = t.solo = false;
            t.clips.clear();
            for (auto& s : t.steps) s = false;
            synth (i);
        }
        for (int s = 0; s < kSteps; s += 4) { tracks[0].steps[s] = true; tracks[2].steps[s + 2] = true; }
        tracks[1].steps[4] = tracks[1].steps[12] = true;
        tracks[3].steps[0] = tracks[3].steps[10] = true;
        for (int i = 0; i < 4; ++i) tracks[(size_t) i].clips.push_back ({ 0, 4 });
    }

    // sonidos de fabrica para que suene sin cargar nada
    void synth (int i)
    {
        auto& t = tracks[(size_t) i];
        t.rate = 44100;
        const double lengths[] = { 0.5, 0.3, 0.1, 0.8 };
        if (i > 3) { t.audio.setSize (1, 0); return; }
        t.audio.setSize (1, (int) (lengths[i] * t.rate));
        juce::Random rnd (7);
        const double tp = juce::MathConstants<double>::twoPi;
        float last = 0;
        for (int n = 0; n < t.audio.getNumSamples(); ++n)
        {
            const double x = n / t.rate;
            const float noise = rnd.nextFloat() * 2 - 1;
            double v = 0;
            if (i == 0) v = std::sin (tp * (50 * x + 100 * (1 - std::exp (-30 * x)) / 30)) * std::exp (-8 * x);
            if (i == 1) v = noise * 0.5 * std::exp (-20 * x) + 0.4 * std::sin (tp * 180 * x) * std::exp (-30 * x);
            if (i == 2) v = (noise - last) * 0.3 * std::exp (-60 * x);
            if (i == 3) v = 0.7 * std::sin (tp * 55 * x) * std::exp (-3 * x);
            last = noise;
            const double fade = juce::jmin (1.0, (t.audio.getNumSamples() - n) / 200.0);
            t.audio.setSample (0, n, (float) (v * fade));
        }
    }

    double stepSamples (double sr) const { return sr * 60.0 / bpm / 4.0; }
    int barsFor (const Track& t) const
    {
        if (! t.isLong()) return 1;
        return juce::jlimit (1, kBars, (int) std::ceil (t.audio.getNumSamples() / t.rate / (240.0 / bpm)));
    }
    int lengthBars() const
    {
        int n = 1;
        for (auto& t : tracks)
            for (auto& c : t.clips) n = juce::jmax (n, c.start + c.len);
        return n;
    }

    bool load (int i, const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
        if (r == nullptr || r->lengthInSamples < 2 || r->sampleRate <= 0) return false;
        const int n = (int) juce::jmin (r->lengthInSamples, (juce::int64) (r->sampleRate * 600));
        juce::AudioBuffer<float> data (juce::jmin (2, (int) r->numChannels), n);
        if (! r->read (&data, 0, n, 0, true, true)) return false;
        const juce::ScopedLock sl (lock);
        auto& t = tracks[(size_t) i];
        std::swap (t.audio, data);
        t.rate = r->sampleRate;
        t.path = file.getFullPathName();
        t.name = file.getFileNameWithoutExtension();
        return true;
    }

    // devuelve false cuando termina la cancion
    bool render (Cursor& c, float* left, float* right, int n, double sr, bool canLoop)
    {
        const double step = stepSamples (sr), end = lengthBars() * kSteps * step;
        bool anySolo = false;
        for (auto& t : tracks) anySolo = anySolo || t.solo;
        float gl[kTracks], gr[kTracks], peak[kTracks] {}, masterPeak = 0;
        for (int i = 0; i < kTracks; ++i)
        {
            const auto& t = tracks[(size_t) i];
            const float g = (t.mute || (anySolo && ! t.solo)) ? 0.0f : std::pow (t.vol / 0.75f, 2.0f);
            gl[i] = g * juce::jmin (1.0f, 1.0f - t.pan);
            gr[i] = g * juce::jmin (1.0f, 1.0f + t.pan);
        }
        const float mg = std::pow (master / 0.75f, 2.0f);
        bool more = true;
        for (int s = 0; s < n; ++s)
        {
            if (c.pos >= end)
            {
                if (canLoop && loop) c.rewind();
                else more = false;
            }
            float l = 0, r = 0;
            if (more)
            {
                const int now = (int) (c.pos / step), bar = now / kSteps;
                if (now != c.step)
                {
                    c.step = now;
                    for (int i = 0; i < kTracks; ++i)
                    {
                        const auto& t = tracks[(size_t) i];
                        if (! t.isLong() && t.steps[now % kSteps] && t.clipAt (bar) >= 0) c.voice[i] = 0;
                    }
                }
                for (int i = 0; i < kTracks; ++i)
                {
                    const auto& t = tracks[(size_t) i];
                    double x = -1;
                    if (t.isLong())
                    {
                        const int k = t.clipAt (bar);
                        if (k >= 0) x = (c.pos - t.clips[(size_t) k].start * kSteps * step) * t.rate / sr;
                    }
                    else if (c.voice[i] >= 0) { x = c.voice[i]; c.voice[i] += t.rate / sr; }
                    if (x < 0 || x >= t.audio.getNumSamples() - 1) continue;
                    const int j = (int) x;
                    const float f = (float) (x - j);
                    const float* a = t.audio.getReadPointer (0);
                    const float* b = t.audio.getReadPointer (t.audio.getNumChannels() - 1);
                    const float va = (a[j] + f * (a[j + 1] - a[j])) * gl[i], vb = (b[j] + f * (b[j + 1] - b[j])) * gr[i];
                    l += va; r += vb;
                    peak[i] = juce::jmax (peak[i], std::abs (va), std::abs (vb));
                }
                c.pos += 1;
            }
            l = juce::jlimit (-1.0f, 1.0f, l * mg);
            r = juce::jlimit (-1.0f, 1.0f, r * mg);
            left[s] = l;
            right[s] = r;
            masterPeak = juce::jmax (masterPeak, std::abs (l), std::abs (r));
        }
        for (int i = 0; i < kTracks; ++i) tracks[(size_t) i].level = peak[i];
        masterLevel = masterPeak;
        return more;
    }

    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto x = std::make_unique<juce::XmlElement> ("recordstudio");
        x->setAttribute ("bpm", bpm);
        x->setAttribute ("master", (double) master);
        for (auto& t : tracks)
        {
            auto* e = x->createNewChildElement ("track");
            juce::String steps, clips;
            for (bool s : t.steps) steps << (s ? "1" : "0");
            for (auto& c : t.clips) clips << c.start << ":" << c.len << " ";
            e->setAttribute ("name", t.name);
            e->setAttribute ("path", t.path);
            e->setAttribute ("steps", steps);
            e->setAttribute ("clips", clips);
            e->setAttribute ("vol", (double) t.vol);
            e->setAttribute ("pan", (double) t.pan);
            e->setAttribute ("mute", t.mute);
            e->setAttribute ("solo", t.solo);
        }
        return x;
    }

    // devuelve los archivos de sonido que ya no se encontraron
    juce::String fromXml (const juce::XmlElement& x)
    {
        reset();
        juce::String missing;
        bpm = juce::jlimit (40.0, 300.0, x.getDoubleAttribute ("bpm", 120));
        master = juce::jlimit (0.0f, 1.0f, (float) x.getDoubleAttribute ("master", 0.75));
        int i = 0;
        for (auto* e : x.getChildIterator())
        {
            if (i >= kTracks) break;
            const auto path = e->getStringAttribute ("path");
            if (path.isNotEmpty() && ! (juce::File::isAbsolutePath (path) && load (i, juce::File (path)))) missing << path << juce::newLine;
            const juce::ScopedLock sl (lock);
            auto& t = tracks[(size_t) i++];
            t.name = e->getStringAttribute ("name", t.name);
            const auto steps = e->getStringAttribute ("steps");
            for (int s = 0; s < kSteps; ++s) t.steps[s] = steps[s] == '1';
            t.clips.clear();
            for (auto& token : juce::StringArray::fromTokens (e->getStringAttribute ("clips"), " ", ""))
                if (token.contains (":"))
                {
                    const int start = juce::jlimit (0, kBars - 1, token.getIntValue());
                    t.clips.push_back ({ start, juce::jlimit (1, kBars - start, token.fromFirstOccurrenceOf (":", false, false).getIntValue()) });
                }
            t.vol = juce::jlimit (0.0f, 1.0f, (float) e->getDoubleAttribute ("vol", 0.75));
            t.pan = juce::jlimit (-1.0f, 1.0f, (float) e->getDoubleAttribute ("pan", 0));
            t.mute = e->getBoolAttribute ("mute");
            t.solo = e->getBoolAttribute ("solo");
        }
        return missing;
    }
};
}
