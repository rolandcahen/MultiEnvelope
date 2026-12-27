#pragma once

#include "HostClock.h"
#include "SelectionCapture.h"

namespace mcd
{
    enum class TimeBase
    {
        renderStart = 0,   // compteur interne, remis a zero a chaque depart
        hostTimeline = 1,  // position de la session tant que le transport joue
        automatic = 2      // session si la selection y a ete situee par la capture, sinon compteur
    };

    // Moteur dynamique commun : situe chaque bloc audio dans la selection capturee.
    // Phase 0 = debut de la selection, 1 = fin. Tout traitement dynamique (enveloppe, trajectoire,
    // suite de snapshots) se lit a cette phase.
    class SelectionTimeline
    {
    public:
        struct Phase
        {
            double start = 0.0, perSample = 0.0;
            double at (int sample) const noexcept { return start + perSample * sample; }
        };

        SelectionCapture capture;

        void prepare() noexcept         { clock.prepare(); }
        void requestRestart() noexcept  { clock.requestRestart(); }
        bool isRunning() const noexcept { return clock.isRunning(); }

        // Lecture effective, pour l'affichage. Certains hotes appellent le plug-in transport arrete (avec du
        // silence), d'autres jouent sans l'annoncer : du son recent compte comme une lecture.
        bool isPlaying() const noexcept
        {
            return clock.isRunning() && (playing.load() || juce::Time::getMillisecondCounterHiRes() - lastSoundMs.load() < 1000.0);
        }

        // Pendant une capture la duree n'est pas connue : l'affichage s'elargit au besoin
        double viewDuration() const noexcept
        {
            double d = juce::jmax (0.01, duration.load());
            if (capture.getState() == CaptureState::recording)
                while (capture.getView().seconds() > d) d *= 2.0;
            return d;
        }
        float viewPhase() const noexcept
        {
            return capture.getState() == CaptureState::recording ? (float) (capture.getView().seconds() / viewDuration()) : playPhase.load();
        }

        // Faux pendant le bref bloc que certains hotes envoient avant la lecture : sa position n'a pas de sens
        bool isPositionReliable() const noexcept { return playing.load() || sinceStart.load() > 0.1; }

        // Phase affichee quand le plug-in rejoue lui-meme la selection
        void overridePlayPhase (float p) noexcept { playPhase = p; }

        double getDuration() const noexcept    { return duration.load(); }
        void   setDuration (double s) noexcept { duration = juce::jlimit (0.01, 24.0 * 3600.0, s); }

        float getPlayPhase() const noexcept             { return playPhase.load(); }
        juce::int64 getPosition() const noexcept        { return position; }
        const HostClock::Block& lastBlock() const noexcept { return block; }

        // Incremente a chaque fin de capture ou changement hors editeur
        std::atomic<int> changeCount { 0 };

        // Thread message, regulierement tant que l'editeur est ouvert. En fin de lecture, Audition cesse
        // d'appeler le plug-in sans annoncer l'arret : la capture se termine alors d'elle-meme.
        void closeCaptureIfSilentHost()
        {
            if (capture.getState() == CaptureState::recording && ! isRunning())
                finishCapture();
        }

        // Thread message
        void stopCapture()
        {
            if (capture.getState() == CaptureState::recording)
            {
                if (isRunning()) requestRestart();       // le prochain bloc audio cloturera la capture
                else             finishCapture();
            }
            else
            {
                capture.disarm();
            }
        }

        // Thread audio, avant tout traitement : `buffer` contient encore le signal d'origine.
        // onStart et onCaptureEnd servent au journal de diagnostic.
        template <typename OnStart, typename OnCaptureEnd>
        Phase advance (const juce::AudioBuffer<float>& buffer, int numChannels, juce::AudioPlayHead* playHead,
                       double sampleRate, bool nonRealtime, TimeBase timeBase, OnStart&& onStart, OnCaptureEnd&& onCaptureEnd)
        {
            const int n = buffer.getNumSamples();
            block = clock.advance (playHead, n, sampleRate, nonRealtime);
            playing = ! block.known || block.playing || nonRealtime;
            for (int c = 0; c < juce::jmin (numChannels, buffer.getNumChannels()); ++c)
                if (buffer.getMagnitude (c, 0, n) > 1.0e-5f) { lastSoundMs = block.wallMs; break; }

            if (block.hostStopped && capture.getState() == CaptureState::recording)
            {
                finishCapture();
                onCaptureEnd();
            }

            if (block.startReason != nullptr)
            {
                position = 0;
                // Audition envoie un bloc de quelques echantillons transport arrete, puis annonce la lecture :
                // ce faux depart est ecarte et la capture repart aussitot de ce bloc-ci.
                if (capture.getState() == CaptureState::recording && finishCapture())
                    onCaptureEnd();
                else if (capture.getState() == CaptureState::armed)
                {
                    capture.begin (numChannels, sampleRate, block.hasTime, block.seconds);
                    heardPlaying = false;
                }
                onStart (block.startReason);
            }

            if (capture.getState() == CaptureState::recording)
            {
                // Au premier bloc, certains hotes annoncent encore l'ancienne position : on resitue la
                // selection chaque fois que la position avance
                if (block.hasTime && block.playing && block.estimate == block.seconds)
                    capture.correctHostStart (block.seconds - capture.getView().seconds());
                capture.write (buffer, numChannels, n);
                heardPlaying = heardPlaying || playing.load();
            }

            // Pendant un rendu destructif (Audition « Appliquer »), l'hote annonce l'arret et une position
            // figee : on prend alors le compteur interne, remis a zero au debut du rendu.
            const bool followHost = block.playing && block.hasTime
                                    && (timeBase == TimeBase::hostTimeline
                                        || (timeBase == TimeBase::automatic && capture.hasHostStart()));
            const double dur = juce::jmax (0.001, duration.load());
            Phase p;
            p.perSample = 1.0 / (dur * sampleRate);
            p.start = followHost ? (block.estimate - capture.getHostStart()) / dur
                                 : (double) position * p.perSample;
            playPhase = (float) p.start;
            position += n;
            sinceStart = (double) position / sampleRate;
            return p;
        }

    private:
        // Faux si l'extrait est sans valeur (essai de l'hote, bloc isole avant la lecture, ecoute aussitot
        // interrompue) : la capture est alors rearmee.
        bool finishCapture() noexcept
        {
            const bool automatic = capture.wasAutoStarted();
            const bool valid = capture.finish();
            const double seconds = capture.getView().seconds();
            const bool keep = valid && seconds >= (automatic || ! heardPlaying.load() ? minAutoSeconds : SelectionCapture::minSeconds);
            if (keep) duration = seconds;
            else      capture.discardAndRearm (automatic);
            ++changeCount;
            return keep;
        }

        static constexpr double minAutoSeconds = 0.3;
        std::atomic<bool> heardPlaying { false };      // l'hote a-t-il annonce la lecture pendant la capture ?

        HostClock clock;
        HostClock::Block block;
        juce::int64 position = 0;
        std::atomic<double> duration { 10.0 };
        std::atomic<float> playPhase { -1.0f };
        std::atomic<bool> playing { false };
        std::atomic<double> sinceStart { 0.0 };
        std::atomic<double> lastSoundMs { -1.0e9 };
    };
}
