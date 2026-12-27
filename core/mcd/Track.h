#pragma once

#include "Config.h"
#include <algorithm>
#include <array>
#include <vector>

namespace mcd
{
    // Suite de points dates portant N valeurs (vitesse, position dans l'espace...), sur la selection :
    // t = 0 au debut, 1 a la fin. Vide = pas de courbe. Avant le premier et apres le dernier point, valeur tenue.
    template <int N>
    struct Track
    {
        using Value = std::array<float, N>;
        struct Key { float t = 0.0f; Value v {}; };
        static constexpr int maxKeys = 1024;

        std::vector<Key> keys;

        Track() { keys.reserve ((size_t) maxKeys); }
        int  size() const noexcept    { return (int) keys.size(); }
        bool isEmpty() const noexcept { return keys.empty(); }
        void clear() noexcept         { keys.clear(); }

        // Sans allocation tant que la destination a garde sa reserve (thread audio)
        void copyFrom (const Track& o) noexcept { keys.assign (o.keys.begin(), o.keys.end()); }

        int insert (float t, const Value& v)
        {
            if (size() >= maxKeys)
                return -1;
            const Key k { juce::jlimit (0.0f, 1.0f, t), v };
            const auto it = std::upper_bound (keys.begin(), keys.end(), k, [] (const Key& a, const Key& b) { return a.t < b.t; });
            return (int) (keys.insert (it, k) - keys.begin());
        }

        // Le point reste entre ses voisins
        void moveInTime (int i, float t) noexcept
        {
            const float lo = i > 0 ? keys[(size_t) i - 1].t : 0.0f, hi = i < size() - 1 ? keys[(size_t) i + 1].t : 1.0f;
            keys[(size_t) i].t = juce::jlimit (lo, hi, t);
        }

        void remove (int i) { if (juce::isPositiveAndBelow (i, size())) keys.erase (keys.begin() + i); }

        void removeBetween (float t0, float t1)
        {
            keys.erase (std::remove_if (keys.begin(), keys.end(), [=] (const Key& k) { return k.t >= t0 && k.t <= t1; }), keys.end());
        }

        int nearest (float t, float tolerance) const noexcept
        {
            int best = -1;
            for (int i = 0; i < size(); ++i)
                if (const float d = std::abs (keys[(size_t) i].t - t); d <= tolerance) { tolerance = d; best = i; }
            return best;
        }

        // Segment contenant t : indice du premier point, ou -1 hors des points
        int segmentAt (float t) const noexcept
        {
            if (size() < 2 || t <= keys.front().t || t >= keys.back().t)
                return -1;
            return (int) (std::upper_bound (keys.begin(), keys.end(), t, [] (float x, const Key& k) { return x < k.t; }) - keys.begin()) - 1;
        }

        Value at (float t, bool smooth) const noexcept
        {
            if (keys.empty())
                return {};
            const int i = segmentAt (t);
            if (i < 0)
                return t <= keys.front().t ? keys.front().v : keys.back().v;
            const auto* k = keys.data() + i;
            return interpolate (i > 0 ? k - 1 : nullptr, k[0], k[1], i + 2 < size() ? k + 2 : nullptr, t, smooth);
        }

        // Entre a et b ; les points voisins (ou nullptr) donnent les pentes de la spline
        static Value interpolate (const Key* before, const Key& a, const Key& b, const Key* after, float t, bool smooth) noexcept
        {
            const float h = b.t - a.t;
            if (h <= 0.0f)
                return b.v;
            const float u = (t - a.t) / h, u2 = u * u, u3 = u2 * u;
            Value out;
            for (size_t n = 0; n < (size_t) N; ++n)
            {
                const float d = (b.v[n] - a.v[n]) / h;
                if (! smooth)
                {
                    out[n] = a.v[n] + (b.v[n] - a.v[n]) * u;
                    continue;
                }
                // Pente ponderee par les durees : pas de depassement quand les points sont inegalement espaces
                const auto tangent = [d, h, n] (const Key* p, const Key* q)
                {
                    if (p == nullptr || q == nullptr || q->t <= p->t)
                        return d;
                    const float h2 = q->t - p->t;
                    return (d * h2 + (q->v[n] - p->v[n]) / h2 * h) / (h + h2);
                };
                const float m0 = tangent (before, &a), m1 = tangent (&b, after);
                out[n] = (2.0f * u3 - 3.0f * u2 + 1.0f) * a.v[n] + (u3 - 2.0f * u2 + u) * h * m0
                       + (3.0f * u2 - 2.0f * u3) * b.v[n] + (u3 - u2) * h * m1;
            }
            return out;
        }

        // Ne garde que les points utiles (Douglas-Peucker) : l'ecart au geste enregistre reste sous `tolerance`
        void simplify (float tolerance)
        {
            if (size() < 3)
                return;
            std::vector<char> keep (keys.size(), 0);
            keep.front() = keep.back() = 1;
            std::vector<std::pair<int, int>> todo { { 0, size() - 1 } };
            while (! todo.empty())
            {
                const auto [lo, hi] = todo.back();
                todo.pop_back();
                const auto& a = keys[(size_t) lo];
                const auto& b = keys[(size_t) hi];
                float worst = tolerance;
                int at = -1;
                for (int i = lo + 1; i < hi; ++i)
                {
                    const auto& k = keys[(size_t) i];
                    const float u = b.t > a.t ? (k.t - a.t) / (b.t - a.t) : 0.0f;
                    float d2 = 0.0f;
                    for (size_t n = 0; n < (size_t) N; ++n)
                        d2 += juce::square (k.v[n] - (a.v[n] + (b.v[n] - a.v[n]) * u));
                    if (const float d = std::sqrt (d2); d > worst) { worst = d; at = i; }
                }
                if (at > 0)
                {
                    keep[(size_t) at] = 1;
                    todo.push_back ({ lo, at });
                    todo.push_back ({ at, hi });
                }
            }
            size_t w = 0;
            for (size_t i = 0; i < keys.size(); ++i)
                if (keep[i]) keys[w++] = keys[i];
            keys.resize (w);
        }

        juce::String toString() const
        {
            juce::String s;
            for (auto& k : keys)
            {
                s << (s.isEmpty() ? "" : " ") << juce::String (k.t, 7);
                for (auto v : k.v) s << ":" << juce::String (v, 4);
            }
            return s;
        }

        void fromString (const juce::String& s)
        {
            clear();
            for (auto& token : juce::StringArray::fromTokens (s, " ", ""))
            {
                const auto parts = juce::StringArray::fromTokens (token, ":", "");
                if (parts.size() != N + 1 || size() >= maxKeys)
                    continue;
                Key k;
                k.t = juce::jlimit (0.0f, 1.0f, parts[0].getFloatValue());
                for (int n = 0; n < N; ++n) k.v[(size_t) n] = parts[n + 1].getFloatValue();
                keys.push_back (k);
            }
            std::stable_sort (keys.begin(), keys.end(), [] (const Key& a, const Key& b) { return a.t < b.t; });
        }
    };
}
