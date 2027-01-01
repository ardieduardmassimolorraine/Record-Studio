#pragma once
#include <JuceHeader.h>
#include <atomic>
#include "Dsp.h"

constexpr int kPat = 4, kDrums = 3, kSteps = 16, kKeys = 24, kBars = 16, kLow = 36;

struct Song
{
    std::atomic<bool> drum[kPat][kDrums][kSteps] {};
    std::atomic<bool> note[kPat][kKeys][kSteps] {};   // fila 0 = nota mas aguda
    std::atomic<bool> clip[kPat][kBars] {};
    std::atomic<float> autom[kBars] {};               // apertura del filtro
    std::atomic<float> vol[6] {};   // 4 instrumentos, reverb, delay
    std::atomic<float> bpm { 120.0f };
    FxParams fx;

    int length() const
    {
        int n = 1;
        for (int p = 0; p < kPat; ++p)
            for (int b = 0; b < kBars; ++b)
                if (clip[p][b]) n = juce::jmax (n, b + 1);
        return n;
    }
};

class Engine
{
public:
    std::atomic<int> step { -1 };   // posicion global en pasos
    struct Sample { juce::AudioBuffer<float> data; double rate = 44100; juce::String path; };
    Sample samples[kDrums];

    void prepare (double sr)
    {
        rate = sr;
        echo.assign ((size_t) (sr * 2), 0.0f);
        fx.prepare (sr);
        reset();
    }
    void reset()
    {
        for (auto& a : drumAge) a = 1000;
        std::fill (echo.begin(), echo.end(), 0.0f);
        fx.reset(); pos = 0;
        for (int i = 0; i < kKeys; ++i) { age[i] = 10; phase[i] = 0; }
        next = 0; toNext = 0; low = 0; cutoff = 0.5f; step = -1;
    }
    Frame process (const Song& s, bool songMode, int pattern)
    {
        const double stepLen = rate * 60.0 / s.bpm / 4.0;
        if (toNext <= 0)
        {
            if (next >= (songMode ? s.length() * kSteps : kSteps)) next = 0;
            const int st = next % kSteps, bar = next / kSteps;
            for (int p = 0; p < kPat; ++p)
            {
                if (songMode ? ! s.clip[p][bar] : p != pattern) continue;
                for (int d = 0; d < kDrums; ++d) if (s.drum[p][d][st]) drumAge[d] = 0;
                for (int k = 0; k < kKeys; ++k) if (s.note[p][k][st]) age[k] = 0;
            }
            cutoff = songMode ? s.autom[bar].load() : 0.5f;
            step = next++;
            toNext += stepLen;
        }
        toNext -= 1;

        const double tp = juce::MathConstants<double>::twoPi, dt = 1.0 / rate;
        const double k = drumAge[0], c = drumAge[1], h = drumAge[2];
        const float noise = random.nextFloat() * 2 - 1;
        double kick = std::sin (tp * (50 * k + 100 * (1 - std::exp (-30 * k)) / 30)) * std::exp (-8 * k);
        double snare = noise * 0.7 * std::exp (-20 * c) + 0.5 * std::sin (tp * 180 * c) * std::exp (-30 * c);
        double hat = (noise - lastNoise) * 0.5 * std::exp (-60 * h);
        lastNoise = noise;
        double* hits[] = { &kick, &snare, &hat };
        for (int d = 0; d < kDrums; ++d)
            if (samples[d].data.getNumSamples() > 0) *hits[d] = read (d);
        for (auto& a : drumAge) a += dt;

        double synth = 0;
        for (int i = 0; i < kKeys; ++i)
        {
            if (age[i] > 1.5) continue;
            const int midi = kLow + kKeys - 1 - i;
            phase[i] = std::fmod (phase[i] + juce::MidiMessage::getMidiNoteInHertz (midi) * dt, 1.0);
            synth += (2 * phase[i] - 1) * std::exp (-5 * age[i]) * juce::jmin (1.0, age[i] * 400);
            age[i] += dt;
        }
        low += (0.01 + 0.5 * cutoff * cutoff) * (synth - low);

        float out = (float) std::tanh (0.6 * (kick * s.vol[0] + snare * s.vol[1] + hat * s.vol[2] + low * s.vol[3]));

        const size_t lag = (size_t) juce::jlimit (1.0, (double) echo.size() - 1, stepLen * 3);
        const float e = echo[(pos + echo.size() - lag) % echo.size()];
        echo[pos] = out + e * 0.4f;
        pos = (pos + 1) % echo.size();
        out += e * s.vol[5];
        return fx.process (out, s.fx, s.vol[4]);
    }
private:
    double read (int d) const
    {
        const auto& sm = samples[d];
        const double x = drumAge[d] * sm.rate;
        if (x >= sm.data.getNumSamples() - 1) return 0;
        const int i = (int) x;
        const float a = sm.data.getSample (0, i), b = sm.data.getSample (0, i + 1);
        return a + (b - a) * (x - i);
    }
    std::vector<float> echo;
    size_t pos = 0;
    Master fx;
    double rate = 44100, toNext = 0, low = 0, drumAge[kDrums] {}, age[kKeys] {}, phase[kKeys] {};
    float cutoff = 0.5f, lastNoise = 0;
    int next = 0;
    juce::Random random;
};
