#pragma once

#include "Config.h"
#include <memory>
#include <vector>

namespace mcd
{
    // Copie en memoire du son de la selection capturee, pour la reecouter de n'importe quel endroit.
    // La memoire est reservee par le thread message (service), jamais par le thread audio.
    // Elle n'est pas enregistree avec la session, mais AudioCache en garde une copie sur le disque.
    class AudioStore
    {
    public:
        static constexpr int blockSize = 16384;
        static constexpr juce::int64 maxBytes = (juce::int64) 1 << 30;      // 1 Go

        using Block = std::shared_ptr<float[]>;     // canaux a la suite

        // Copie des blocs (sans copier le son), pour l'ecrire ou l'installer
        struct Snapshot
        {
            std::vector<Block> blocks;
            int channels = 0, generation = 0;
            juce::int64 length = 0, id = 0;
            double rate = 0.0;
            juce::int64 numBlocks() const noexcept { return (length + blockSize - 1) / blockSize; }
            size_t blockBytes() const noexcept     { return (size_t) channels * blockSize * sizeof (float); }
            juce::int64 bytes() const noexcept     { return numBlocks() * (juce::int64) blockBytes(); }
        };

        // Thread message, capture terminee. Seul ce thread change la liste des blocs : pas de verrou.
        Snapshot snapshot() const
        {
            Snapshot s;
            s.channels = channels.load();
            s.length = written.load();
            s.rate = rate.load();
            s.id = id.load();
            s.generation = generation.load();
            s.blocks.assign (blocks.begin(), blocks.begin() + (std::ptrdiff_t) s.numBlocks());
            return s;
        }
        // Faux des qu'une nouvelle capture ecrit dans les memes blocs
        bool isStill (const Snapshot& s) const noexcept { return generation.load() == s.generation; }

        void install (Snapshot&& s)
        {
            const juce::SpinLock::ScopedLockType sl (lock);
            blocks.swap (s.blocks);
            channels = s.channels;
            written = s.length;
            rate = s.rate;
            id = s.id;
            ++generation;
            valid = true;
        }
        juce::int64 getId() const noexcept { return valid.load() ? id.load() : 0; }

        // Thread message, regulierement tant que l'editeur est ouvert : garde une avance de quelques secondes
        void service (int numChannels, double sampleRate, bool recordingOrArmed)
        {
            if (! recordingOrArmed || numChannels < 1)
                return;
            if (numChannels != channels.load())
            {
                std::vector<Block> old;
                const juce::SpinLock::ScopedLockType sl (lock);
                old.swap (blocks);
                channels = numChannels;
                written = 0;
                valid = false;
            }
            const int ahead = (int) std::ceil (4.0 * sampleRate / blockSize) + 1;
            const juce::int64 bytes = (juce::int64) numChannels * blockSize * (juce::int64) sizeof (float);
            for (;;)
            {
                size_t count;
                {
                    const juce::SpinLock::ScopedLockType sl (lock);
                    count = blocks.size();
                }
                if ((juce::int64) count >= written.load() / blockSize + ahead || (juce::int64) (count + 1) * bytes > maxBytes)
                    break;
                Block b (new float[(size_t) numChannels * blockSize]);
                std::vector<Block> larger;
                larger.reserve (count + 1);
                const juce::SpinLock::ScopedLockType sl (lock);
                for (auto& x : blocks) larger.push_back (std::move (x));
                larger.push_back (std::move (b));
                blocks.swap (larger);
            }
        }

        // --- Thread audio ----------------------------------------------------------------------
        void begin (double sampleRate, juce::int64 captureId) noexcept { ++generation; written = 0; rate = sampleRate; id = captureId; valid = true; }

        void write (const juce::AudioBuffer<float>& in, int numChannels) noexcept
        {
            if (! valid.load())
                return;
            const juce::SpinLock::ScopedTryLockType tl (lock);
            const int n = in.getNumSamples();
            if (! tl.isLocked() || numChannels != channels.load() || (written.load() + n + blockSize - 1) / blockSize > (juce::int64) blocks.size())
            {
                valid = false;                     // memoire insuffisante : pas de reecoute, le reste fonctionne
                return;
            }
            each (written.load(), n, [&] (Block& b, int at, int offset, int len)
            {
                for (int c = 0; c < numChannels; ++c)
                    juce::FloatVectorOperations::copy (b.get() + c * blockSize + at, in.getReadPointer (c, offset), len);
            });
            written += n;
        }

        // Remplace l'entree par le son enregistre a partir de `position` ; silence au-dela de la fin
        bool read (juce::AudioBuffer<float>& out, int numChannels, juce::int64 position) noexcept
        {
            const juce::SpinLock::ScopedTryLockType tl (lock);
            if (! tl.isLocked() || numChannels != channels.load())
                return false;
            const int n = out.getNumSamples();
            const int len = (int) juce::jlimit ((juce::int64) 0, (juce::int64) n, written.load() - position);
            for (int c = 0; c < numChannels; ++c)
                out.clear (c, len, n - len);
            each (position, len, [&] (Block& b, int at, int offset, int count)
            {
                for (int c = 0; c < numChannels; ++c)
                    out.copyFrom (c, offset, b.get() + c * blockSize + at, count);
            });
            return true;
        }

        juce::int64 length() const noexcept { return written.load(); }

        // Le son complet de la selection affichee est-il disponible ?
        bool matches (juce::int64 captureId, juce::int64 captureLength, int numChannels, double sampleRate) const noexcept
        {
            return valid.load() && id.load() == captureId && captureLength > 0 && written.load() == captureLength && channels.load() == numChannels
                && juce::exactlyEqual (rate.load(), sampleRate);
        }

    private:
        template <typename Fn>
        void each (juce::int64 position, int n, Fn&& fn) noexcept
        {
            for (int offset = 0; offset < n;)
            {
                const auto index = (size_t) ((position + offset) / blockSize);
                const int at = (int) ((position + offset) % blockSize), len = juce::jmin (n - offset, blockSize - at);
                fn (blocks[index], at, offset, len);
                offset += len;
            }
        }

        juce::SpinLock lock;
        std::vector<Block> blocks;
        std::atomic<int> channels { 0 };
        std::atomic<juce::int64> written { 0 }, id { 0 };
        std::atomic<int> generation { 0 };
        std::atomic<double> rate { 0.0 };
        std::atomic<bool> valid { false };
    };
}
