#pragma once

#include "Config.h"

namespace mcd
{
    // Lit la position de l'hote a chaque bloc et detecte les nouveaux departs (lecture, preecoute
    // en boucle, rendu). Chaque hote a ses particularites ; elles sont traitees ici une fois pour toutes.
    class HostClock
    {
    public:
        struct Block
        {
            const char* startReason = nullptr;     // non nul : nouveau depart a ce bloc
            bool newPlayback = false;              // vrai depart de l'hote, et non un saut ou une boucle
            bool hostStopped = false;              // le transport vient de s'arreter
            bool known = false, playing = false, hasTime = false, looping = false, hasLoop = false, nonRealtime = false;
            double seconds = 0.0;                  // position brute annoncee par l'hote
            double estimate = 0.0;                 // position extrapolee si l'hote ne la met pas a jour a chaque bloc
            double loopStart = 0.0, loopEnd = 0.0, bpm = 0.0, wallMs = 0.0;
        };

        void requestRestart() noexcept { restartRequested = true; }
        void prepare() noexcept        { restartRequested = true; timeMoving = false; }
        bool isRunning() const noexcept { return juce::Time::getMillisecondCounterHiRes() - lastCallMs.load() < 300.0; }

        Block advance (juce::AudioPlayHead* playHead, int numSamples, double sampleRate, bool nonRealtime) noexcept
        {
            Block b;
            b.nonRealtime = nonRealtime;
            b.wallMs = juce::Time::getMillisecondCounterHiRes();
            const double previousMs = lastCallMs.exchange (b.wallMs);
            if (restartRequested.exchange (false))      b.startReason = "restart";
            else if (b.wallMs - previousMs > gapMs)     b.startReason = "gap";

            if (playHead != nullptr)
            {
                if (auto pos = playHead->getPosition())
                {
                    b.known = true;
                    b.playing = pos->getIsPlaying();
                    if (auto ts = pos->getTimeInSeconds())        { b.seconds = *ts; b.hasTime = true; }
                    else if (auto tsmp = pos->getTimeInSamples()) { b.seconds = (double) *tsmp / sampleRate; b.hasTime = true; }
                    b.looping = pos->getIsLooping();
                    if (auto lp = pos->getLoopPoints()) { b.hasLoop = true; b.loopStart = lp->ppqStart; b.loopEnd = lp->ppqEnd; }
                    if (auto tempo = pos->getBpm()) b.bpm = *tempo;
                }
            }

            if (b.known)
            {
                if (b.playing && ! wasPlaying && b.startReason == nullptr)
                    b.startReason = "play";
                b.hostStopped = ! b.playing && wasPlaying;
                wasPlaying = b.playing;
            }

            b.newPlayback = b.startReason != nullptr;

            if (b.hasTime)
            {
                const double lastBlock = (double) lastNumSamples / sampleRate;

                // Position figee depuis le bloc precedent (Audition la met a jour un bloc sur deux) : on extrapole
                estimate = (b.seconds == previousSeconds && ! b.newPlayback) ? estimate + lastBlock : b.seconds;
                previousSeconds = b.seconds;

                // Saut de position (boucle, clic ailleurs). On ne s'y fie que si la position avancait au bloc precedent.
                if (timeMoving && b.startReason == nullptr
                    && std::abs (b.seconds - (lastSeconds + lastBlock)) > juce::jmax (0.02, 2.0 * numSamples / sampleRate))
                    b.startReason = b.seconds < lastSeconds ? "loop" : "jump";

                const double delta = b.seconds - lastSeconds;
                timeMoving = delta > 0.0 && delta < 1.0;
                lastSeconds = b.seconds;
            }
            else
            {
                timeMoving = false;
            }
            b.estimate = estimate;
            lastNumSamples = numSamples;

            // Passage en rendu hors temps reel, ou retour au temps reel
            if (nonRealtime != lastNonRealtime && b.startReason == nullptr)
                b.startReason = nonRealtime ? "offline" : "realtime";
            lastNonRealtime = nonRealtime;
            return b;
        }

    private:
        static constexpr double gapMs = 400.0;   // sans audio au-dela de cette duree : nouveau rendu

        std::atomic<bool> restartRequested { false };
        std::atomic<double> lastCallMs { 0.0 };
        bool wasPlaying = false, timeMoving = false, lastNonRealtime = false;
        double lastSeconds = 0.0, estimate = 0.0, previousSeconds = -1.0e9;
        int lastNumSamples = 0;
    };
}
