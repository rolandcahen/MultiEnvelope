#pragma once

#include "mcd/AudioCache.h"
#include <cmath>

// Les tests gardent leurs captures dans un dossier a eux, efface a la fin
struct TestCache
{
    TestCache()  { mcd::AudioCache::folder() = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("mcd-test", {}); }
    ~TestCache() { mcd::AudioCache::folder().deleteRecursively(); }
};

// Preecoute d'Audition 2027 telle que relevee par le journal de diagnostic du 27/12/2026 : preparation, un bloc de
// 7 echantillons transport arrete, l'annonce de la lecture, des blocs de 472, un dernier plus court, puis plus aucun appel.
struct AuditionPreview : juce::AudioPlayHead
{
    static constexpr double rate = 44100.0;
    double sec = 0.0; bool playing = false;
    int preroll = 7;                           // latence du plug-in ; 0 : aucun bloc avant la lecture
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i; i.setIsPlaying (playing); i.setTimeInSeconds (sec); i.setBpm (120.0); return i;
    }

    template <typename Prepare, typename Process>
    void listen (int channels, double from, juce::int64 length, Prepare&& prepare, Process&& process)
    {
        const auto block = [&] (int n)
        {
            juce::AudioBuffer<float> b (channels, n);
            for (int c = 0; c < channels; ++c)
                for (int s = 0; s < n; ++s) b.setSample (c, s, 0.3f * std::sin (0.05f * (float) (s + 1)));
            process (b);
        };
        prepare();
        sec = from; playing = false;
        if (preroll > 0) block (preroll);
        juce::Thread::sleep (5);
        playing = true;
        for (juce::int64 done = 0; done < length;)
        {
            const int n = (int) juce::jmin ((juce::int64) 472, length - done);
            sec = from + (double) done / rate;
            block (n);
            done += n;
        }
    }
    static void silence() { juce::Thread::sleep (450); }       // le DAW n'appelle plus le plug-in
};
