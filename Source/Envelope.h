#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <cmath>

// Break Point Functions (BPF) : enveloppes de volume relatives, en dB.
// Le temps est normalisé (0 = début de la sélection, 1 = fin).
namespace me
{
    constexpr int maxChannels  = 16;
    constexpr int numEnvelopes = maxChannels + 1;   // 0 = globale, 1..16 = canaux
    constexpr int maxPoints    = 512;
    constexpr float silentDb   = -200.0f;           // valeur d'un point "silence" (sous le plancher)

    enum class Curve { linearDb = 0, smooth = 1 };

    struct Point { float t = 0.0f, db = 0.0f; };

    inline float dbToGainRaw (float db) noexcept { return std::exp (db * 0.11512925464970229f); }   // ln(10)/20

    struct Bpf
    {
        std::array<Point, maxPoints> pts {};
        int n = 2;

        Bpf() { reset(); }

        void reset (float db = 0.0f) noexcept
        {
            n = 2;
            pts[0] = { 0.0f, db };
            pts[1] = { 1.0f, db };
        }

        bool isFlatZero() const noexcept
        {
            for (int i = 0; i < n; ++i)
                if (pts[(size_t) i].db != 0.0f)
                    return false;
            return true;
        }

        // Insère un point (trié par t). Renvoie son index, ou -1 si plein.
        int insert (float t, float db) noexcept
        {
            if (n >= maxPoints)
                return -1;
            t = juce::jlimit (0.0f, 1.0f, t);
            int i = 1;
            while (i < n - 1 && pts[(size_t) i].t <= t)
                ++i;
            for (int k = n; k > i; --k)
                pts[(size_t) k] = pts[(size_t) k - 1];
            pts[(size_t) i] = { t, db };
            ++n;
            return i;
        }

        // Les deux extrémités ne peuvent pas être supprimées
        void remove (int i) noexcept
        {
            if (i <= 0 || i >= n - 1)
                return;
            for (int k = i; k < n - 1; ++k)
                pts[(size_t) k] = pts[(size_t) k + 1];
            --n;
        }

        // Supprime les points intérieurs strictement compris entre t0 et t1
        void removeBetween (float t0, float t1) noexcept
        {
            if (t0 > t1) std::swap (t0, t1);
            for (int i = n - 2; i >= 1; --i)
                if (pts[(size_t) i].t > t0 && pts[(size_t) i].t < t1)
                    remove (i);
        }

        // Déplace le point i, contraint entre ses voisins (extrémités : vertical seulement)
        void move (int i, float t, float db) noexcept
        {
            if (! juce::isPositiveAndBelow (i, n))
                return;
            if (i == 0)          t = 0.0f;
            else if (i == n - 1) t = 1.0f;
            else                 t = juce::jlimit (pts[(size_t) i - 1].t, pts[(size_t) i + 1].t, t);
            pts[(size_t) i] = { t, db };
        }

        // Valeur d'un point une fois appliqués plafond et plancher (silentDb = silence)
        static float pointValue (float db, float floorDb, float ceilDb, bool floorIsSilence) noexcept
        {
            if (db <= floorDb + 1.0e-4f)
                return floorIsSilence ? silentDb : floorDb;
            return juce::jmin (db, ceilDb);
        }

        static float valueToGain (float v) noexcept { return v <= silentDb ? 0.0f : dbToGainRaw (v); }

        // Gain linéaire à la position u (0..1) du segment a -> b.
        // Un segment touchant le silence est interpolé en amplitude (fondu naturel vers 0), les autres en dB.
        static float segmentGain (const Point& a, const Point& b, float u, float floorDb, float ceilDb,
                                  bool floorIsSilence, Curve curve) noexcept
        {
            if (curve == Curve::smooth)
                u = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * u);
            const float va = pointValue (a.db, floorDb, ceilDb, floorIsSilence);
            const float vb = pointValue (b.db, floorDb, ceilDb, floorIsSilence);
            if (va <= silentDb || vb <= silentDb)
            {
                const float ga = valueToGain (va), gb = valueToGain (vb);
                return ga + (gb - ga) * u;
            }
            return dbToGainRaw (va + (vb - va) * u);
        }

        // Gain linéaire au temps t (0..1). cursor accélère les lectures successives croissantes.
        float gainAt (float t, int& cursor, float floorDb, float ceilDb, bool floorIsSilence, Curve curve) const noexcept
        {
            if (n < 2 || t <= pts[0].t)
                return valueToGain (pointValue (pts[0].db, floorDb, ceilDb, floorIsSilence));
            if (t >= pts[(size_t) n - 1].t)
                return valueToGain (pointValue (pts[(size_t) n - 1].db, floorDb, ceilDb, floorIsSilence));

            int k = cursor;
            if (k < 0 || k >= n - 1 || pts[(size_t) k].t > t)
            {
                int lo = 0, hi = n - 1;
                while (hi - lo > 1)
                {
                    const int mid = (lo + hi) / 2;
                    if (pts[(size_t) mid].t <= t) lo = mid; else hi = mid;
                }
                k = lo;
            }
            while (k < n - 2 && pts[(size_t) k + 1].t <= t)
                ++k;
            cursor = k;

            const auto& a = pts[(size_t) k];
            const auto& b = pts[(size_t) k + 1];
            const float span = b.t - a.t;
            return segmentGain (a, b, span > 0.0f ? (t - a.t) / span : 1.0f, floorDb, ceilDb, floorIsSilence, curve);
        }

        juce::String toString() const
        {
            juce::String s;
            for (int i = 0; i < n; ++i)
                s << juce::String (pts[(size_t) i].t, 7) << ":" << juce::String (pts[(size_t) i].db, 3) << (i < n - 1 ? " " : "");
            return s;
        }

        void fromString (const juce::String& s)
        {
            reset();
            auto tokens = juce::StringArray::fromTokens (s, " ", "");
            int count = 0;
            std::array<Point, maxPoints> tmp {};
            for (auto& tok : tokens)
            {
                auto parts = juce::StringArray::fromTokens (tok, ":", "");
                if (parts.size() != 2 || count >= maxPoints)
                    continue;
                tmp[(size_t) count++] = { juce::jlimit (0.0f, 1.0f, parts[0].getFloatValue()), parts[1].getFloatValue() };
            }
            if (count < 2)
                return;
            std::sort (tmp.begin(), tmp.begin() + count, [] (const Point& x, const Point& y) { return x.t < y.t; });
            tmp[0].t = 0.0f;
            tmp[(size_t) count - 1].t = 1.0f;
            pts = tmp;
            n = count;
        }

    };

    struct EnvSet
    {
        std::array<Bpf, numEnvelopes> env;

        Bpf&       global() noexcept               { return env[0]; }
        const Bpf& global() const noexcept         { return env[0]; }
        Bpf&       channel (int ch) noexcept       { return env[(size_t) ch + 1]; }
        const Bpf& channel (int ch) const noexcept { return env[(size_t) ch + 1]; }
    };
}
