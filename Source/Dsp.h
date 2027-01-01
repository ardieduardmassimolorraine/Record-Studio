#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <vector>

constexpr double kPi = 3.14159265358979323846;
constexpr int kBands = 6;   // corte bajo, shelf bajo, 2 campanas, shelf alto, corte alto
struct Frame { float l, r; };

struct FxParams
{
    std::atomic<float> freq[kBands] { 20.f, 120.f, 500.f, 2500.f, 8000.f, 20000.f };
    std::atomic<float> gain[kBands] {};
    std::atomic<float> q[kBands] { 0.707f, 0.707f, 1.f, 1.f, 0.707f, 0.707f };
    std::atomic<float> size { 1.f }, decay { 2.5f }, predelay { 20.f }, bright { 7000.f }, mod { 0.4f };

    std::vector<std::atomic<float>*> all()
    {
        std::vector<std::atomic<float>*> v;
        for (int i = 0; i < kBands; ++i) { v.push_back (&freq[i]); v.push_back (&gain[i]); v.push_back (&q[i]); }
        for (auto* p : { &size, &decay, &predelay, &bright, &mod }) v.push_back (p);
        return v;
    }
};

// Filtro de variable de estado (topologia de Andrew Simper), estable al moverlo en vivo
struct Band
{
    double g = 0.1, k = 1, m0 = 1, m1 = 0, m2 = 0, ic1 = 0, ic2 = 0;

    void set (int type, double f, double db, double q, double sr)
    {
        f = std::clamp (f, 10.0, sr * 0.49);
        q = std::clamp (q, 0.1, 18.0);
        const double A = std::pow (10.0, std::clamp (db, -24.0, 24.0) / 40.0);
        g = std::tan (kPi * f / sr);
        k = 1 / q;
        if (type == 0)      { m0 = 1; m1 = -k; m2 = -1; }
        else if (type == 5) { m0 = 0; m1 = 0;  m2 = 1; }
        else if (type == 1) { g /= std::sqrt (A); m0 = 1; m1 = k * (A - 1); m2 = A * A - 1; }
        else if (type == 4) { g *= std::sqrt (A); m0 = A * A; m1 = k * (1 - A) * A; m2 = 1 - A * A; }
        else                { k = 1 / (q * A); m0 = 1; m1 = k * (A * A - 1); m2 = 0; }
    }
    double tick (double x)
    {
        const double a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return m0 * x + m1 * v1 + m2 * v2;
    }
    double magDb (double f, double sr) const
    {
        const std::complex<double> s (0, std::tan (kPi * f / sr) / g);
        const auto h = m0 + (m1 * s + m2) / (s * s + k * s + 1.0);
        return 20 * std::log10 (std::abs (h) + 1e-9);
    }
};

struct Eq
{
    Band band[kBands];
    double sr = 44100, f[kBands] {}, db[kBands] {}, q[kBands] {};
    int count = 0;
    bool first = true;

    void reset() { for (auto& b : band) b.ic1 = b.ic2 = 0; first = true; count = 0; }
    double tick (double x, const FxParams& p)
    {
        if (count-- <= 0)
        {
            count = 31;
            const double c = first ? 1.0 : 0.2;   // suavizado sin chasquidos
            for (int i = 0; i < kBands; ++i)
            {
                f[i] += c * (p.freq[i] - f[i]);
                db[i] += c * (p.gain[i] - db[i]);
                q[i] += c * (p.q[i] - q[i]);
                band[i].set (i, f[i], db[i], q[i], sr);
            }
            first = false;
        }
        for (auto& b : band) x = b.tick (x);
        return x;
    }
};

struct Line
{
    std::vector<float> buf { 0.f, 0.f };
    size_t w = 0;
    void init (size_t n) { buf.assign (n, 0.f); w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.f); }
    void push (double x) { buf[w] = (float) x; w = (w + 1) % buf.size(); }
    double read (double delay) const   // interpolado, delay >= 1
    {
        double pos = (double) w - delay;
        while (pos < 0) pos += (double) buf.size();
        const size_t i = (size_t) pos;
        const double frac = pos - (double) i;
        return buf[i % buf.size()] * (1 - frac) + buf[(i + 1) % buf.size()] * frac;
    }
};

// Reverb FDN de 8 lineas: difusion, matriz Householder, amortiguacion y modulacion
struct Hall
{
    Line pre, ap[4], line[8];
    double sr = 44100, lp[8] {}, phase = 0, size = 1, preMs = 20;

    void prepare (double s)
    {
        sr = s;
        const double apMs[] = { 4.7, 3.6, 12.7, 9.3 };
        pre.init ((size_t) (sr * 0.25));
        for (int i = 0; i < 4; ++i) ap[i].init ((size_t) (apMs[i] * sr / 1000) + 2);
        for (auto& l : line) l.init ((size_t) (sr * 0.2));
        reset();
    }
    void reset()
    {
        pre.clear();
        for (auto& a : ap) a.clear();
        for (auto& l : line) l.clear();
        for (auto& v : lp) v = 0;
        phase = 0;
    }
    Frame tick (double x, const FxParams& p)
    {
        const double base[] = { 29.7, 37.1, 41.1, 43.7, 53.3, 61.3, 71.9, 79.3 };
        size += 0.0002 * (std::clamp ((double) p.size, 0.5, 1.5) - size);
        preMs += 0.0002 * (std::clamp ((double) p.predelay, 0.0, 200.0) - preMs);
        const double decay = std::clamp ((double) p.decay, 0.2, 20.0);
        const double damp = 1 - std::exp (-2 * kPi * std::clamp ((double) p.bright, 500.0, 18000.0) / sr);
        const double depth = std::clamp ((double) p.mod, 0.0, 1.0) * 10 * sr / 48000;

        pre.push (x);
        double in = pre.read (1 + preMs * sr / 1000);
        for (auto& a : ap)
        {
            const double d = a.read ((double) a.buf.size() - 1), v = in + 0.6 * d;
            a.push (v);
            in = d - 0.6 * v;
        }
        phase = std::fmod (phase + 0.5 / sr, 1.0);
        double v[8], sum = 0;
        for (int i = 0; i < 8; ++i)
        {
            const double len = base[i] * size * sr / 1000;
            const double d = line[i].read (len + depth * std::sin (2 * kPi * (phase + i / 8.0)));
            lp[i] += damp * (d - lp[i]);
            v[i] = lp[i] * std::pow (10.0, -3 * len / (sr * decay));
            sum += v[i];
        }
        for (int i = 0; i < 8; ++i) line[i].push (v[i] - sum * 0.25 + in * (i % 3 ? 0.35 : -0.35));
        return { (float) (0.5 * (v[0] - v[2] + v[4] - v[6])), (float) (0.5 * (v[1] - v[3] + v[5] - v[7])) };
    }
};

struct Master
{
    Eq eq;
    Hall hall;
    void prepare (double sr) { eq.sr = sr; eq.reset(); hall.prepare (sr); }
    void reset() { eq.reset(); hall.reset(); }
    Frame process (double dry, const FxParams& p, float wet)
    {
        const double x = eq.tick (dry, p);
        const Frame r = hall.tick (x, p);
        return { (float) std::clamp (x + r.l * wet, -1.0, 1.0), (float) std::clamp (x + r.r * wet, -1.0, 1.0) };
    }
};
