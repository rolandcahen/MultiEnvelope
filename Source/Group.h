#pragma once

#include <mcd/Bpf.h>

// Édition de groupe : ce que deviennent les autres canaux choisis quand on en modifie un
namespace me
{
    using namespace mcd;

    // Le canal tenu passe de `before` à `now` : les autres gardent leur écart en dB. Le silence n'a pas d'écart :
    // au silence, tout le groupe s'y met ; un canal muet n'en sort qu'avec un canal tenu qui en sort aussi.
    inline float followDb (float before, float now, float other, float lo, float hi, bool floorIsSilence) noexcept
    {
        const auto silent = [&] (float v) { return floorIsSilence && v <= lo + 1.0e-4f; };
        if (silent (now))                     return silentDb;
        if (silent (other))                   return silent (before) ? now : silentDb;
        if (silent (before) || juce::exactlyEqual (now, before)) return other;
        const auto in = [&] (float v) { return juce::jlimit (lo, hi, v); };
        return juce::jlimit (floorIsSilence ? lo + 0.1f : lo, hi, in (other) + in (now) - in (before));
    }

    // Point intérieur placé à l'instant t, -1 s'il n'y en a pas
    inline int innerPointAt (const Bpf& b, float t) noexcept
    {
        int best = -1;
        float distance = 0.003f;
        for (int k = 1; k < b.n - 1; ++k)
            if (const float d = std::abs (b.pts[(size_t) k].t - t); d < distance) { distance = d; best = k; }
        return best;
    }

    // Point de `other` placé au même instant que le point `i` de `mine`, -1 s'il n'y en a pas.
    // Les extrémités se correspondent toujours.
    inline int partnerPoint (const Bpf& mine, int i, const Bpf& other) noexcept
    {
        if (! juce::isPositiveAndBelow (i, mine.n)) return -1;
        if (i == 0)          return 0;
        if (i == mine.n - 1) return other.n - 1;
        const float t = mine.pts[(size_t) i].t;
        if (other.n == mine.n && std::abs (other.pts[(size_t) i].t - t) < 1.0e-6f)
            return i;                                          // deux points au même instant : même rang
        return innerPointAt (other, t);
    }

    // Niveau de la courbe affichée au temps t
    inline float levelAt (const Bpf& b, float t, float lo, float hi, bool floorIsSilence, Curve curve) noexcept
    {
        if (t <= 0.0f) return b.pts[0].db;
        if (t >= 1.0f) return b.pts[(size_t) b.n - 1].db;
        int k = 0;
        while (k < b.n - 2 && b.pts[(size_t) k + 1].t <= t) ++k;
        const float t0 = b.pts[(size_t) k].t, span = b.pts[(size_t) k + 1].t - t0;
        return b.segmentDb (k, span > 0.0f ? (t - t0) / span : 1.0f, lo, hi, floorIsSilence, curve);
    }
}
