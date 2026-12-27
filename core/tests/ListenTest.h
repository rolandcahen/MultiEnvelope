#pragma once

#include "AuditionPreview.h"
#include "mcd/CursorLane.h"
#include <functional>
#include <memory>

// Les deux modes de lecture, verifies de la meme facon dans chaque plug-in dynamique : meme geste, meme resultat.
// Avec et sans le petit bloc qu'Audition envoie avant la lecture aux plug-ins qui ont une latence.
struct ListenTest
{
    std::function<std::unique_ptr<juce::AudioProcessor>()> create;
    std::function<mcd::SelectionTimeline& (juce::AudioProcessor&)> timelineOf;
    std::function<mcd::CursorReplay& (juce::AudioProcessor&)> replayOf;
    std::function<mcd::CursorLane& (juce::AudioProcessorEditor&)> laneOf;
    std::function<juce::Component& (juce::AudioProcessorEditor&)> tracksOf;           // composant qui porte la regle
    std::function<juce::Rectangle<int> (juce::AudioProcessorEditor&)> timeAreaOf;      // dans ce composant
    std::function<void (juce::AudioProcessorEditor&)> refresh;
    std::function<void (juce::AudioProcessorEditor&, bool)> showDynamic;
    std::function<void (bool, const juce::String&)> check;

    void run() { for (int preroll : { 7, 0 }) run (preroll); }

private:
    static bool close (double a, double b, double tol = 0.012) { return std::abs (a - b) < tol; }

    void run (int preroll)
    {
        const juce::String tag = preroll > 0 ? " (hote avec bloc d'amorce)" : " (hote sans bloc d'amorce)";
        AuditionPreview host; host.preroll = preroll;
        std::unique_ptr<juce::AudioProcessor> p;
        std::unique_ptr<juce::AudioProcessorEditor> ed;
        std::vector<double> heard;
        std::vector<float> sound;
        juce::MidiBuffer midi;

        const auto open = [&] { ed.reset (p->createEditor()); showDynamic (*ed, true); refresh (*ed); };
        const auto play = [&] (double seconds, std::function<void()> halfway = {})
        {
            heard.clear(); sound.clear();
            const auto length = (juce::int64) (seconds * host.rate);
            juce::int64 done = 0;
            host.listen (8, 28.0, length, [&] { p->prepareToPlay (host.rate, 512); }, [&] (juce::AudioBuffer<float>& b)
            {
                for (int c = 0; c < 8; ++c)
                    for (int s = 0; s < b.getNumSamples(); ++s)
                    {
                        const double t = host.sec - 28.0 + s / host.rate;
                        b.setSample (c, s, (float) ((0.02 + 0.03 * t) * std::sin (900.0 * t)));
                    }
                p->processBlock (b, midi);
                refresh (*ed);
                if (! host.playing) return;
                heard.push_back (replayOf (*p).cursor);
                sound.insert (sound.end(), b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
                done += b.getNumSamples();
                if (halfway && done > length / 2) std::exchange (halfway, nullptr)();
            });
            host.silence(); refresh (*ed);
        };
        const auto click = [&] (double phase)
        {
            auto& c = tracksOf (*ed);
            const auto a = timeAreaOf (*ed);
            const juce::Point<float> at ((float) a.getX() + (float) phase * (float) a.getWidth(), 8.0f);
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 1.0f, 0, 0, 0, 0, &c, &c, now, at, now, 1, false);
            c.mouseDown (e); c.mouseUp (e); refresh (*ed);
        };
        const auto mark = [&]
        {
            const auto a = timeAreaOf (*ed) + tracksOf (*ed).getPosition();
            const auto& m = laneOf (*ed).startMark();
            return m.isVisible() ? (m.getBounds().getCentreX() - a.getX()) / (double) a.getWidth() : -1.0;
        };
        const auto cursor = [&] { return replayOf (*p).cursor.load(); };
        const auto starts = [&] (double x) { return close (heard.front(), x); };
        const auto ends = [&] (double x) { return close (heard.back(), x) && close (cursor(), x); };

        p = create(); p->setPlayHead (&host); p->prepareToPlay (host.rate, 512);
        open();
        timelineOf (*p).capture.arm(); refresh (*ed);
        play (3.0);
        check (replayOf (*p).available() && close (cursor(), 0.0), "selection de 3 s capturee, curseur au debut" + tag);
        play (0.6); play (0.6);
        check (starts (0.0) && ends (0.2) && mark() < 0.0, "aucun mode : son du DAW, depuis le debut");

        // 1. Pause / reprise
        replayOf (*p).cursor = 1.0;
        laneOf (*ed).resumeBtn.onClick(); refresh (*ed);
        play (0.9); const bool first = starts (0.0) && ends (0.3);
        play (0.6); const bool second = starts (0.3) && ends (0.5);
        play (0.3); const bool third = starts (0.5) && ends (0.6);
        check (first && second && third && mark() < 0.0, "pause / reprise : du debut, puis chaque lecture reprend ou la precedente s'est arretee");
        click (0.75); play (0.3);
        check (starts (0.75) && ends (0.85), "  clic a l'arret : la lecture part de la");
        play (0.6, [&] { click (0.2); });
        check (starts (0.85) && ends (0.3), "  clic pendant la lecture : elle y saute aussitot");
        click (0.8); play (1.2);
        check (starts (0.8) && ends (0.2), "  fin de la selection : continue au debut");

        // 2. Origine fixe
        laneOf (*ed).originBtn.onClick(); refresh (*ed);
        const bool atCursor = close (mark(), 0.2);
        click (0.6);
        play (0.6); const bool once = starts (0.6) && ends (0.8) && close (mark(), 0.6);
        play (0.3); const bool twice = starts (0.6) && ends (0.7) && close (mark(), 0.6);
        check (atCursor && once && twice, "origine fixe : chaque lecture repart de la barre, qui ne bouge pas");
        play (0.6, [&] { click (0.4); });
        const bool jumped = starts (0.6) && ends (0.5) && close (mark(), 0.4);
        play (0.3);
        check (jumped && starts (0.4), "  clic pendant la lecture : nouvelle origine, entendue aussitot");
        click (0.7); play (1.2);
        check (starts (0.7) && ends (0.8), "  fin de la selection : boucle depuis la barre");
        click (0.99);
        check (close (mark(), 0.0), "  origine a l'extreme fin : la barre montre le depart reel, au debut");
        click (0.6);

        // Passer d'un mode a l'autre
        laneOf (*ed).resumeBtn.onClick(); refresh (*ed); click (0.1); play (0.3);
        const bool resumed = starts (0.1) && ends (0.2) && mark() < 0.0;
        laneOf (*ed).originBtn.onClick(); refresh (*ed);
        const bool kept = close (mark(), 0.6);
        play (0.3);
        check (resumed && kept && starts (0.6), "changer de mode ne perd pas l'origine");
        const auto before = sound;

        // Fenetre fermee puis rouverte, meme instance ; onglet Statique
        ed.reset(); open(); play (0.3);
        check (starts (0.6) && close (mark(), 0.6) && laneOf (*ed).originBtn.getToggleState(), "fenetre rouverte : meme mode, meme origine");
        showDynamic (*ed, false); play (0.3);
        const bool plain = close (timelineOf (*p).getPlayPhase(), 0.1, 0.02);
        showDynamic (*ed, true); refresh (*ed); play (0.3);
        check (plain && starts (0.6), "onglet Statique : son du DAW ; de retour en Dynamique, le mode reprend");

        // Plug-in detruit puis recree par l'hote avec son etat : le son capture revient
        juce::MemoryBlock state; p->getStateInformation (state);
        ed.reset(); p.reset();
        p = create(); p->setPlayHead (&host); p->prepareToPlay (host.rate, 512);
        p->setStateInformation (state.getData(), (int) state.getSize());
        open();
        for (int k = 0; k < 60 && ! replayOf (*p).available(); ++k) { juce::Thread::sleep (50); refresh (*ed); }
        check (replayOf (*p).available() && close (mark(), 0.6), "plug-in ferme puis rouvert : son de la selection retrouve");
        play (0.3);
        double gap = 0.0, level = 0.0;
        for (size_t k = 0; k < juce::jmin (sound.size(), before.size()); ++k)
        {
            gap = juce::jmax (gap, (double) std::abs (sound[k] - before[k]));
            level = juce::jmax (level, (double) std::abs (before[k]));
        }
        check (starts (0.6) && sound.size() == before.size() && level > 0.01 && gap < 0.01 * level, "  la lecture repart de la barre, avec le meme son");

        // « Appliquer » : transport arrete, le mode n'a aucun effet
        p->prepareToPlay (host.rate, 512); host.playing = false; host.sec = 28.0;
        for (int k = 0; k < 30; ++k) { juce::AudioBuffer<float> b (8, 512); b.clear(); p->processBlock (b, midi); }
        check (close (timelineOf (*p).getPlayPhase(), 29 * 512 / (3.0 * host.rate), 0.002), "rendu : aucun effet, depuis le debut");

        laneOf (*ed).originBtn.onClick(); refresh (*ed); play (0.3);
        check (starts (0.0) && mark() < 0.0 && ! laneOf (*ed).originBtn.getToggleState(), "bouton releve : retour au son du DAW");

        // Une nouvelle capture remplace l'ancienne
        timelineOf (*p).capture.arm(); play (1.5);
        laneOf (*ed).resumeBtn.onClick(); refresh (*ed); play (0.3);
        check (close (timelineOf (*p).getDuration(), 1.5, 1e-3) && starts (0.0) && ends (0.2), "nouvelle selection : la lecture repart du debut");
        ed.reset(); p->setPlayHead (nullptr);
    }
};
