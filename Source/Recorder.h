#pragma once
#include <JuceHeader.h>
#include <atomic>

namespace rs {
// Graba la entrada a un WAV de 24 bits; el disco se escribe en otro hilo
class Recorder
{
public:
    Recorder() { disk.startThread(); }
    ~Recorder() { stop(); }

    bool prepare (const juce::File& folder, double sampleRate)
    {
        stop();
        if (! folder.createDirectory()) return false;
        file = folder.getNonexistentChildFile ("Toma", ".wav");
        auto stream = file.createOutputStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto* w = wav.createWriterFor (stream.get(), sampleRate, 1, 24, {}, 0);
        if (w == nullptr) return false;
        stream.release();
        auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w, disk, 1 << 19);
        const juce::SpinLock::ScopedLockType sl (lock);
        writer = std::move (threaded);
        written = 0;
        lost = false;
        return true;
    }
    // samplesToSkip = cuenta previa + latencia de entrada y salida
    void go (int samplesToSkip) { skip = samplesToSkip; active = true; }
    bool isActive() const { return active; }
    bool lostAudio() const { return lost; }

    void push (const float* input, int n)
    {
        if (! active) return;
        const juce::SpinLock::ScopedTryLockType sl (lock);
        if (! sl.isLocked() || writer == nullptr) return;
        const int drop = juce::jmin (skip, n);
        skip -= drop;
        if (n == drop) return;
        const float* data[] = { input + drop };
        if (writer->write (data, n - drop)) written += n - drop;
        else lost = true;
    }
    // devuelve el archivo grabado, o uno vacio si no llego a grabar nada
    juce::File stop()
    {
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> old;
        {
            const juce::SpinLock::ScopedLockType sl (lock);
            active = false;
            old = std::move (writer);
        }
        if (old == nullptr) return {};
        old.reset();
        if (written > 0) return file;
        file.deleteFile();
        return {};
    }
private:
    juce::TimeSliceThread disk { "grabacion" };
    juce::SpinLock lock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::File file;
    std::atomic<bool> active { false }, lost { false };
    int skip = 0;
    juce::int64 written = 0;
};
}
