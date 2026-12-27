#pragma once

#include "Config.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Break Point Functions (BPF) : enveloppes de volume relatives, en dB.
// Le temps est normalisé (0 = début de la sélection, 1 = fin).
namespace mcd
{
    constexpr int numEnvelopes = maxChannels + 1;   // 0 = globale, 1.. = canaux
    constexpr int maxPoints    = 512;
    constexpr float silentDb   = -200.0f;           // valeur d'un point "silence" (sous le plancher)

    // L'indice est enregistre dans les sessions : ajouter a la fin, ne pas reordonner
    enum class Curve
    {
        linearDb = 0,      // 1.1 : droite en dB, mais en amplitude si le segment touche le silence
        smooth = 1,        // 1.1 : idem, en S entre deux points
        straight = 2,      // droite a l'ecran, toujours
        linear = 3,        // amplitude lineaire
        exponential = 4,   // progressive du cote faible, rapide du cote fort
        spline = 5         // courbe lisse passant par tous les points, sans depassement
    };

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

        // Niveau affiché (dB) à la position u (0..1) du segment k -> k+1. Un point "silence" est au plancher.
        float segmentDb (int k, float u, float floorDb, float ceilDb, bool floorIsSilence, Curve curve) const noexcept
        {
            const auto level = [&] (int i) { return juce::jlimit (floorDb, ceilDb, pts[(size_t) i].db); };
            const float a = level (k), b = level (k + 1);
            switch (curve)
            {
                case Curve::straight:
                    return a + (b - a) * u;

                case Curve::exponential:
                {
                    constexpr float steep = 3.0f, norm = 1.0f / 19.085537f;      // 1 / (e^3 - 1)
                    const float x = b >= a ? u : 1.0f - u;                       // distance depuis le point le plus faible
                    return juce::jmin (a, b) + std::abs (b - a) * (std::exp (steep * x) - 1.0f) * norm;
                }

                case Curve::spline:
                {
                    // Cubique monotone (Fritsch-Carlson) : lisse, et jamais plus haut ni plus bas que ses deux points
                    const auto time = [this] (int i) { return pts[(size_t) i].t; };
                    const float h = time (k + 1) - time (k);
                    if (h <= 0.0f)
                        return b;
                    const float d = (b - a) / h;
                    const auto tangent = [&] (int other0, int other1)            // pente au point commun avec le segment voisin
                    {
                        if (other0 < 0 || other1 >= n)
                            return d;
                        const float h2 = time (other1) - time (other0);
                        if (h2 <= 0.0f)
                            return d;
                        const float d2 = (level (other1) - level (other0)) / h2;
                        if (d * d2 <= 0.0f)
                            return 0.0f;
                        // Moyenne harmonique ponderee ; identique vue des deux segments, donc sans cassure
                        const float w = h + 2.0f * h2, w2 = h2 + 2.0f * h;
                        return (w + w2) / (w / d + w2 / d2);
                    };
                    const float m0 = tangent (k - 1, k), m1 = tangent (k + 1, k + 2);
                    const float u2 = u * u, u3 = u2 * u;
                    return (2.0f * u3 - 3.0f * u2 + 1.0f) * a + (u3 - 2.0f * u2 + u) * h * m0
                         + (3.0f * u2 - 2.0f * u3) * b + (u3 - u2) * h * m1;
                }

                case Curve::linearDb: case Curve::smooth: case Curve::linear: break;
            }
            const float g = segmentGain (k, u, floorDb, ceilDb, floorIsSilence, curve);
            return g > 0.0f ? 20.0f * std::log10 (g) : silentDb;
        }

        // Gain linéaire à la position u (0..1) du segment k -> k+1
        float segmentGain (int k, float u, float floorDb, float ceilDb, bool floorIsSilence, Curve curve) const noexcept
        {
            const float va = pointValue (pts[(size_t) k].db, floorDb, ceilDb, floorIsSilence);
            const float vb = pointValue (pts[(size_t) k + 1].db, floorDb, ceilDb, floorIsSilence);
            const bool silentA = va <= silentDb, silentB = vb <= silentDb;

            if (curve == Curve::linearDb || curve == Curve::smooth || curve == Curve::linear)
            {
                if (curve == Curve::smooth)
                    u = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * u);
                if (silentA || silentB || curve == Curve::linear)
                {
                    const float ga = valueToGain (va), gb = valueToGain (vb);
                    return ga + (gb - ga) * u;
                }
                return dbToGainRaw (va + (vb - va) * u);
            }

            if (silentA && silentB)
                return 0.0f;
            const float level = segmentDb (k, u, floorDb, ceilDb, floorIsSilence, curve);
            float g = dbToGainRaw (level);
            if (silentA || silentB)
            {
                // Le trace descend droit jusqu'au plancher, mais le son doit atteindre le vrai silence sans
                // clic : les derniers dB au-dessus du plancher sont ramenes progressivement a zero.
                const float range = juce::jmin (6.0f, juce::jmax (va, vb) - floorDb);
                g *= juce::jlimit (0.0f, 1.0f, (level - floorDb) / range);
            }
            return g;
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

            const float t0 = pts[(size_t) k].t, span = pts[(size_t) k + 1].t - t0;
            return segmentGain (k, span > 0.0f ? (t - t0) / span : 1.0f, floorDb, ceilDb, floorIsSilence, curve);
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
        // Sur le tas : a 64 canaux l'ensemble pese ~270 Ko, trop pour la pile de certains hotes
        std::vector<Bpf> env { (size_t) numEnvelopes };

        Bpf&       global() noexcept               { return env[0]; }
        const Bpf& global() const noexcept         { return env[0]; }
        Bpf&       channel (int ch) noexcept       { return env[(size_t) ch + 1]; }
        const Bpf& channel (int ch) const noexcept { return env[(size_t) ch + 1]; }

        bool isFlatZero() const noexcept
        {
            return std::all_of (env.begin(), env.end(), [] (const Bpf& b) { return b.isFlatZero(); });
        }

        // Copie sans allocation (thread audio) : seuls les points utilises sont copies
        void copyPointsFrom (const EnvSet& src) noexcept
        {
            for (size_t e = 0; e < env.size(); ++e)
            {
                const int n = src.env[e].n;
                env[e].n = n;
                std::copy (src.env[e].pts.begin(), src.env[e].pts.begin() + n, env[e].pts.begin());
            }
        }
    };
}
