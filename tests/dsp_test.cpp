#include <cstdio>
#include "../Source/Dsp.h"

int main()
{
    const double sr = 48000;
    FxParams p;
    p.gain[2] = 6.f;
    Eq eq; eq.sr = sr;
    double peak = 0;
    for (int i = 0; i < 96000; ++i)
    {
        const double y = eq.tick (0.25 * std::sin (2 * kPi * 500 * i / sr), p);
        if (i > 48000) peak = std::max (peak, std::abs (y));
    }
    const double db = 20 * std::log10 (peak / 0.25);
    printf ("EQ +6 dB a 500 Hz -> %.2f dB\n", db);

    p.decay = 20.f; p.size = 1.5f; p.mod = 1.f; p.bright = 18000.f;
    Hall h; h.prepare (sr);
    double first = 0, last = 0;
    bool finite = true;
    const int total = (int) sr * 60;
    for (int i = 0; i < total; ++i)
    {
        const Frame f = h.tick (i == 0 ? 1.0 : 0.0, p);
        const double e = f.l * f.l + f.r * f.r;
        finite = finite && std::isfinite (e);
        if (i < sr) first += e;
        if (i >= total - sr) last += e;
    }
    printf ("Reverb al maximo: finito=%d energia inicial=%g final=%g\n", finite, first, last);
    return (std::abs (db - 6) < 0.3 && finite && first > 0 && last < first * 0.01) ? 0 : 1;
}
