#pragma once

#include "AudioCache.h"
#include "SelectionTimeline.h"
#include <thread>

namespace mcd
{
    // Deux facons de reecouter la selection capturee, communes a tous les plug-ins dynamiques. Le DAW lance et
    // arrete la lecture (barre d'espace) ; c'est le plug-in qui decide de l'endroit qu'on entend.
    enum class PlayMode
    {
        daw = 0,           // le son du DAW, tel quel
        resume = 1,        // pause / reprise : chaque lecture reprend au curseur, la ou la precedente s'est arretee
        origin = 2         // origine fixe : chaque lecture repart de la barre orange
    };

    // Reserve a l'ecoute, fenetre ouverte et transport en marche : un rendu recoit toujours le son du DAW.
    class CursorReplay
    {
    public:
        explicit CursorReplay (SelectionTimeline& t) : timeline (t) {}
        ~CursorReplay() { if (worker.joinable()) worker.join(); }

        // --- Thread message -------------------------------------------------------------------
        std::atomic<double> cursor { 0.0 };        // position affichee, 0..1 ; suit la lecture

        PlayMode getMode() const noexcept          { return (PlayMode) mode.load(); }
        void setMode (PlayMode m) noexcept
        {
            if (m == getMode())
                return;
            if (m == PlayMode::origin)
            {
                if (originPhase.load() < 0.0)      // jamais choisie : le curseur ; ensuite seul un clic la deplace
                    originPhase = cursor.load();
                requestJump (originPhase.load());
            }
            mode = (int) m;
        }

        // Clic dans la regle : la lecture en cours y saute aussitot
        void moveTo (double phase) noexcept
        {
            cursor = juce::jlimit (0.0, 1.0, phase);
            if (getMode() == PlayMode::origin)
                originPhase = cursor.load();
            requestJump (cursor.load());
        }
        void playFrom (double phase) noexcept      { setMode (PlayMode::origin); moveTo (phase); }

        // Bouton « Debut » : retour a l'origine fixe s'il y en a une, sinon au debut de la selection
        void restart() noexcept
        {
            if (getMode() == PlayMode::origin) requestJump (originPhase.load());
            else                               moveTo (0.0);
            timeline.requestRestart();
        }

        void setEditorOpen (bool open)             { editorOpen = open; if (! open) keepAudio(); }
        void setShown (bool shouldShow) noexcept   { shown = shouldShow; }       // onglet Statique : on entend le DAW

        // Regulierement tant que l'editeur est ouvert : memoire de la capture, copie sur disque, relecture
        void service (int numChannels, double sampleRate)
        {
            setFormat (numChannels, sampleRate);
            store.service (numChannels, sampleRate, timeline.capture.getState() != CaptureState::idle);
            rewindAfterCapture();
            if (busy.load())
                return;
            if (worker.joinable())
                worker.join();
            if (loadedOk.exchange (false) && loaded.id == timeline.capture.getId() && timeline.capture.getState() == CaptureState::idle)
                store.install (std::move (loaded));
            loaded = {};
            keepAudio();
            recallAudio();
        }

        // Le son de la selection affichee est-il en memoire ?
        bool available() const noexcept
        {
            return store.matches (timeline.capture.getId(), timeline.capture.getView().totalSamples, channels.load(), rate.load());
        }

        // Efface aussi le son garde sur le disque ; avant SelectionCapture::clear
        void forget()
        {
            if (const auto id = timeline.capture.getId(); id != 0 && timeline.capture.getState() != CaptureState::recording)
            {
                if (worker.joinable()) worker.join();
                AudioCache::fileFor (id).deleteFile();
            }
        }

        // Origine reelle : trop pres de la fin, il n'y aurait rien a entendre, on part du debut
        double getOrigin() const noexcept
        {
            const auto total = store.length();
            return total > 0 ? (double) sampleOf (originPhase.load(), total, rate.load()) / (double) total : originPhase.load();
        }
        bool isReplaying() const noexcept          { return replayingNow.load(); }

        juce::ValueTree toTree() const
        {
            juce::ValueTree t ("LISTEN");
            t.setProperty ("mode", mode.load(), nullptr);
            t.setProperty ("origin", originPhase.load(), nullptr);
            return t;
        }
        void fromTree (const juce::ValueTree& t)
        {
            mode = juce::jlimit (0, 2, (int) t.getProperty ("mode", 0));
            originPhase = juce::jlimit (-1.0, 1.0, (double) t.getProperty ("origin", -1.0));
        }

        // --- Thread audio ------------------------------------------------------------------------
        // Juste apres SelectionTimeline::advance. Remplace le son et la phase si l'on rejoue la selection ; rend la
        // raison du depart (nullptr si la position avance normalement).
        const char* process (juce::AudioBuffer<float>& buffer, int numChannels, double sampleRate, bool nonRealtime,
                             SelectionTimeline::Phase& phase, const char* startReason) noexcept
        {
            const int n = buffer.getNumSamples();
            setFormat (numChannels, sampleRate);

            const bool capturing = timeline.capture.getState() == CaptureState::recording;
            if (capturing)
            {
                if (! wasCapturing || startReason != nullptr)
                    store.begin (sampleRate, timeline.capture.getId());
                store.write (buffer, numChannels);
            }
            wasCapturing = capturing;
            if (capturing) captured = true;
            else           rewindAfterCapture();

            const auto& host = timeline.lastBlock();
            const auto now = getMode();
            listening = editorOpen.load() && ! nonRealtime && host.known && host.playing;
            const bool replaying = listening && shown.load() && ! capturing && now != PlayMode::daw && available();
            if (replaying)
            {
                const auto total = store.length();
                const int fade = juce::jmin (n, juce::jmax (1, (int) (0.005 * sampleRate)));
                const auto origin = now == PlayMode::origin ? sampleOf (originPhase.load(), total, sampleRate) : 0;
                const auto target = sampleOf (jumpPhase.load(), total, sampleRate);
                const bool jumping = jump.exchange (false);
                // Certains hotes n'envoient aucun bloc a l'arret : une nouvelle lecture se reconnait aussi a l'horloge
                const bool fresh = ! wasReplaying || host.newPlayback;
                const bool leaving = jumping && ! fresh;             // ce bloc termine l'ancien passage en fondu
                startReason = nullptr;                               // les departs de l'hote ne concernent plus ce qu'on entend
                if (fresh || position >= total)
                {
                    position = ! fresh ? origin
                             : now == PlayMode::origin ? origin
                             : jumping ? target : sampleOf (cursor.load(), total, sampleRate);
                    startReason = "replay";
                }
                const auto begin = position;
                if (! store.read (buffer, numChannels, begin))
                    for (int c = 0; c < numChannels; ++c) buffer.clear (c, 0, n);
                for (int c = 0; c < numChannels; ++c)
                {
                    if (startReason != nullptr || fadeIn) buffer.applyGainRamp (c, 0, fade, 0.0f, 1.0f);
                    if (leaving)                          buffer.applyGainRamp (c, n - fade, fade, 1.0f, 0.0f);
                }
                if (fadeIn)
                    startReason = "replay";
                fadeIn = leaving;
                phase.perSample = 1.0 / (double) total;
                phase.start = (double) begin * phase.perSample;
                timeline.overridePlayPhase ((float) phase.start);
                position = leaving ? target : begin + n;
            }
            else if (wasReplaying)
            {
                startReason = "replay-end";        // reprend la ou en est l'hote
                fadeIn = false;
            }
            wasReplaying = replaying;
            replayingNow = replaying;
            return startReason;
        }

        // Ecoute de travail (lecture temps reel, fenetre ouverte) ? Valable apres process ; sert aussi au solo.
        bool isListening() const noexcept { return listening; }

    private:
        void setFormat (int numChannels, double sampleRate) noexcept { channels = numChannels; rate = sampleRate; }
        // Nouvelle selection : la premiere lecture part du debut
        void rewindAfterCapture() noexcept
        {
            if (captured.load() && timeline.capture.getState() != CaptureState::recording && captured.exchange (false))
                cursor = 0.0;
        }
        void requestJump (double phase) noexcept
        {
            jumpPhase = phase;
            jump = replayingNow.load() && timeline.isRunning();      // a l'arret, le curseur ou l'origine suffit
        }

        // Dans le dernier quart de seconde, on repart du debut
        static juce::int64 sampleOf (double phase, juce::int64 total, double sampleRate) noexcept
        {
            const auto at = (juce::int64) (juce::jmax (0.0, phase) * (double) total);
            return at > total - juce::jmin (total, (juce::int64) (0.25 * sampleRate)) ? 0 : at;
        }

        // Capture terminee : copie sur le disque, en arriere-plan
        void keepAudio()
        {
            const auto id = timeline.capture.getId();
            if (busy.load() || id == 0 || id == savedId || timeline.capture.getState() != CaptureState::idle || ! available())
                return;
            savedId = id;
            run ([this, s = store.snapshot()] { AudioCache::save (s, [&] { return store.isStill (s); }); });
        }

        // Etat restaure : le son revient du disque. L'ancienne instance peut etre encore en train de l'ecrire.
        void recallAudio()
        {
            const auto id = timeline.capture.getId();
            if (busy.load() || id == 0 || store.getId() == id || timeline.capture.getState() != CaptureState::idle)
                return;
            if (id != wantedId) { wantedId = id; attempts = 0; }
            const auto now = juce::Time::getMillisecondCounter();
            if (attempts >= 6 || (attempts > 0 && now - lastAttempt < 500))
                return;
            ++attempts;
            lastAttempt = now;
            savedId = id;                          // deja sur le disque
            run ([this, id] { loadedOk = AudioCache::load (id, loaded); });
        }

        template <typename Job> void run (Job&& job)
        {
            if (worker.joinable()) worker.join();
            busy = true;
            worker = std::thread ([this, j = std::forward<Job> (job)]() mutable { j(); busy = false; });
        }

        SelectionTimeline& timeline;
        AudioStore store;
        std::atomic<int> mode { 0 }, channels { 0 };
        std::atomic<bool> editorOpen { false }, shown { true }, jump { false }, captured { false }, replayingNow { false };
        std::atomic<double> originPhase { -1.0 }, jumpPhase { 0.0 }, rate { 0.0 };
        juce::int64 position = 0;                  // thread audio
        bool wasReplaying = false, wasCapturing = false, fadeIn = false, listening = false;

        std::thread worker;
        std::atomic<bool> busy { false }, loadedOk { false };
        AudioStore::Snapshot loaded;               // au thread de travail tant que busy
        juce::int64 savedId = 0, wantedId = 0;     // thread message
        int attempts = 0;
        juce::uint32 lastAttempt = 0;
    };

    // Souris dans la regle, meme geste partout : appuyer deplace la lecture aussitot, glisser la deplace au relachement
    class RulerDrag
    {
    public:
        explicit RulerDrag (CursorReplay& r) : replay (r) {}
        void down (double phase) { active = true; moved = false; replay.moveTo (phase); }
        void drag (double phase) { moved = true; replay.cursor = phase; }
        bool up()
        {
            if (! active) return false;
            if (moved) replay.moveTo (replay.cursor.load());
            active = false;
            return true;
        }
        bool isActive() const noexcept { return active; }

    private:
        CursorReplay& replay;
        bool active = false, moved = false;
    };
}
