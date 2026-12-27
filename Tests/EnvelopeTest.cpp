#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <tests/ListenTest.h>
#include <cstdio>

static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "OK  " : "FAIL", what); if (! ok) ++fails; }
static bool near (float a, float b, float tol = 1e-3f) { return std::abs (a - b) < tol; }
static float db (float d) { return juce::Decibels::decibelsToGain (d); }

static void setParam (MultiEnvelopeProcessor& p, const char* id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static void snapshot (MultiEnvelopeProcessor& p, bool dynamic, bool perChannel, const char* name, int w = 1200, int h = 720)
{
    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* ed = dynamic_cast<MultiEnvelopeEditor*> (base.get());
    ed->setMode (dynamic, perChannel);
    ed->setSize (w, h);
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (name));
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (img, os);
}

// Vrai clic de souris sur un bouton de l'éditeur, repéré par son texte
static juce::Button* findButton (juce::Component& ed, const char* text)
{
    for (auto* c : ed.getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c))
            if (b->getButtonText() == juce::String::fromUTF8 (text)) return b;
    return nullptr;
}

static void click (juce::Component& ed, const char* text)
{
    juce::Component& b = *findButton (ed, text);
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), { 5.0f, 5.0f }, juce::ModifierKeys::leftButtonModifier,
                              1.0f, 0, 0, 0, 0, &b, &b, now, { 5.0f, 5.0f }, now, 1, false);
    b.mouseDown (e);
    b.mouseUp (e);
}

static juce::AudioProcessor::BusesLayout discrete (int n)
{
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add (juce::AudioChannelSet::discreteChannels (n));
    l.outputBuses.add (juce::AudioChannelSet::discreteChannels (n));
    return l;
}

// Hôte simulé dont on fixe la position
struct FakeHost : juce::AudioPlayHead
{
    double sec = 0.0; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i; i.setIsPlaying (playing); i.setTimeInSeconds (sec); return i;
    }
};

static void fillAll (juce::AudioBuffer<float>& b, float v)
{
    for (int c = 0; c < b.getNumChannels(); ++c) juce::FloatVectorOperations::fill (b.getWritePointer (c), v, b.getNumSamples());
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const TestCache cache;
    using namespace me;

    // --- BPF ----------------------------------------------------------------
    {
        Bpf b;
        int cur = -1;
        check (near (b.gainAt (0.5f, cur, -36, 24, true, Curve::linearDb), 1.0f), "BPF plate = 0 dB");
        b.pts[1].db = -6.0f;
        check (near (b.gainAt (0.5f, cur, -36, 24, true, Curve::linearDb), db (-3.0f)), "rampe 0 -> -6 dB : -3 dB au milieu");
        b.pts[1].db = silentDb;
        check (near (b.gainAt (0.5f, cur, -36, 24, true, Curve::linearDb), 0.5f), "fondu vers le silence : interpolation en amplitude");
        check (near (b.gainAt (1.0f, cur, -36, 24, true, Curve::linearDb), 0.0f), "plancher = silence");
        check (near (b.gainAt (1.0f, cur, -36, 24, false, Curve::linearDb), db (-36.0f)), "plancher = -36 dB si option desactivee");
        b.pts[1].db = 40.0f;
        check (near (b.gainAt (1.0f, cur, -36, 24, true, Curve::linearDb), db (24.0f), 0.01f), "plafond +24 dB");
        Bpf c; c.insert (0.25f, -12.0f); c.insert (0.75f, 6.0f);
        Bpf d; d.fromString (c.toString());
        check (d.n == 4 && near (d.pts[2].t, 0.75f) && near (d.pts[2].db, 6.0f), "BPF texte aller-retour");
    }

    // --- Armement automatique ----------------------------------------------
    {
        MultiEnvelopeProcessor a;
        check (a.getCaptureState() == CaptureState::armed && a.isAutoArmed(), "capture armee a l'ouverture");
        a.cancelAutoArm();
        check (a.getCaptureState() == CaptureState::idle, "premier trace d'enveloppe : armement automatique annule");
        a.armCapture();
        a.cancelAutoArm();
        check (a.getCaptureState() == CaptureState::armed, "armement manuel conserve");
    }

    // --- Préécoute en boucle (position de l'hôte qui revient au début) -------
    {
        struct FakeHead : juce::AudioPlayHead
        {
            double sec = 10.0; bool playing = true;
            juce::Optional<PositionInfo> getPosition() const override
            {
                PositionInfo i; i.setIsPlaying (playing); i.setTimeInSeconds (sec); return i;
            }
        } head;
        MultiEnvelopeProcessor a;
        juce::AudioProcessor::BusesLayout l8;
        l8.inputBuses.add (juce::AudioChannelSet::discreteChannels (8));
        l8.outputBuses.add (juce::AudioChannelSet::discreteChannels (8));
        a.setBusesLayout (l8);
        a.setPlayHead (&head);
        a.prepareToPlay (48000.0, 480);
        juce::AudioBuffer<float> b (8, 480); juce::MidiBuffer m;
        for (int k = 0; k < 150; ++k) { b.clear(); a.processBlock (b, m); head.sec += 0.01; }   // 1,5 s
        check (a.getCaptureState() == CaptureState::recording, "capture en cours pendant la preecoute");
        head.sec = 10.0;                                                                        // retour en boucle
        b.clear(); a.processBlock (b, m);
        check (a.getCaptureState() == CaptureState::idle && std::abs (a.getDurationSeconds() - 1.5) < 1e-6,
               "retour en boucle : capture terminee, duree 1,5 s");
        head.sec += 0.01;
        for (int k = 0; k < 10; ++k) { b.clear(); a.processBlock (b, m); head.sec += 0.01; }
        check (a.getPlayPosition() < 0.1f, "retour en boucle : enveloppe reprise au debut");
        a.setPlayHead (nullptr);
    }

    // --- Scénario Audition (d'après le journal) : mode Timeline, préécoute qui joue
    //     (position mise à jour un bloc sur deux), puis « Appliquer » transport arrêté, position figée
    {
        struct AudHead : juce::AudioPlayHead
        {
            double sec = 2.629979; bool playing = true;
            juce::Optional<PositionInfo> getPosition() const override
            {
                PositionInfo i; i.setIsPlaying (playing); i.setTimeInSeconds (sec); i.setBpm (120.0); return i;
            }
        } head;
        MultiEnvelopeProcessor a;
        juce::AudioProcessor::BusesLayout l8;
        l8.inputBuses.add (juce::AudioChannelSet::discreteChannels (8));
        l8.outputBuses.add (juce::AudioChannelSet::discreteChannels (8));
        a.setBusesLayout (l8);
        setParam (a, ParamID::timeBase, 1.0f);
        a.setPlayHead (&head);
        a.prepareToPlay (48000.0, 1024);
        a.reset();
        juce::AudioBuffer<float> b (8, 1024); juce::MidiBuffer m;
        auto fill = [&] { for (int c = 0; c < 8; ++c) for (int s2 = 0; s2 < 1024; ++s2) b.setSample (c, s2, 0.5f); };
        // Préécoute : 2,742 s, position avançant de 2048 échantillons tous les 2 blocs
        const int blocks = (int) (2.742 * 48000.0 / 1024.0);
        float tPrev = -1.0f; bool monotone = true;
        for (int k = 0; k < blocks; ++k)
        {
            fill(); a.processBlock (b, m);
            if (k > 2 && a.getPlayPosition() <= tPrev) monotone = false;
            tPrev = a.getPlayPosition();
            if (k % 2 == 1) head.sec += 2048.0 / 48000.0;
        }
        check (monotone, "Timeline : position extrapolee quand l'hote ne la met a jour qu'un bloc sur deux");
        head.playing = false; head.sec = 5.360646;          // arrêt de la préécoute
        fill(); a.processBlock (b, m);
        check (a.getCaptureState() == CaptureState::idle, "Audition : capture terminee a l'arret");
        // Dessin : 0 dB -> -24 dB -> 0 dB
        EnvSet e; e.global().insert (0.5f, -24.0f);
        a.setEnvelopes (e, true);
        // Appliquer : PREPARE + RESET, transport arrêté, position figée à 5,36 s
        a.prepareToPlay (48000.0, 1024); a.reset();
        const double dur = a.getDurationSeconds();
        const int total = (int) (dur * 48000.0);
        float atMid = 0.0f, atStart = 0.0f;
        for (int done = 0; done < total; done += 1024)
        {
            fill(); a.processBlock (b, m);
            if (done == 0) atStart = b.getSample (0, 0);
            const int mid = total / 2;
            if (mid >= done && mid < done + 1024) atMid = b.getSample (0, mid - done);
        }
        std::printf ("   Appliquer : debut %.4f, milieu %.4f (attendu %.4f)\n", atStart, atMid, 0.5f * db (-24.0f));
        check (near (atStart, 0.5f, 1e-3f) && near (atMid, 0.5f * db (-24.0f), 2e-3f),
               "Audition Appliquer (Timeline, transport arrete) : enveloppe appliquee depuis le debut");
        a.setPlayHead (nullptr);
    }

    // --- Audition 2027, séquence exacte du journal de Binauraliser --------------
    {
        MultiEnvelopeProcessor a; AuditionPreview host;
        a.setPlayHead (&host); a.armCapture();
        std::unique_ptr<juce::AudioProcessorEditor> ed (a.createEditor());
        juce::MidiBuffer m;
        host.listen (2, 28.573673, 132300, [&] { a.prepareToPlay (host.rate, 512); }, [&] (juce::AudioBuffer<float>& b) { a.processBlock (b, m); });
        host.silence();
        a.closeCaptureIfSilentHost();
        check (a.getCaptureState() == CaptureState::idle && std::abs (a.getDurationSeconds() - 3.0) < 1e-6, "Audition : 3 s capturees malgre le faux depart de 7 echantillons");
        ed.reset(); a.setPlayHead (nullptr);
    }

    // --- Canaux choisis : affichage seul, à la souris et par la liste ------------
    {
        MultiEnvelopeProcessor a;
        a.setBusesLayout (discrete (8));
        a.prepareToPlay (48000.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> base (a.createEditor());
        auto* ed = dynamic_cast<MultiEnvelopeEditor*> (base.get());
        ed->setMode (true, true);
        auto& v = ed->view;
        const auto click = [&] (juce::Point<float> p, int extra = 0)
        {
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | extra),
                                      1.0f, 0, 0, 0, 0, &v, &v, now, p, now, 1, false);
            v.mouseDown (e); v.mouseUp (e);
        };
        const auto header = [&] (int ch) { const auto r = v.laneArea (ch + 1); return juce::Point<float> (r.getX() - 30.0f, r.getCentreY()); };
        const auto shown = [&] { juce::String s; for (int i = 0; i <= 8; ++i) if (! v.laneArea (i).isEmpty()) s << i << " "; return s.trim(); };

        const float small = v.laneArea (3).getHeight();
        click (header (2)); click (header (5), juce::ModifierKeys::commandModifier);
        check (a.chosen == 0b100100 && shown() == "0 1 2 3 4 5 6 7 8" && a.getEnvelopes().isFlatZero(), "clic puis Cmd-clic sur les numeros : canaux 3 et 6 choisis, tous visibles");
        ed->setChosen (true);
        const float tall = v.laneArea (3).getHeight();
        check (shown() == "3 6" && tall > 4.0f * small, "Canaux choisis : leurs seules pistes, elargies");

        // « Modifier ensemble » décoché : un point posé dans la grande piste va à ce seul canal, à la bonne valeur
        a.groupEdit = false;
        const auto r = v.laneArea (6);
        click ({ r.getX() + 0.25f * r.getWidth(), r.getY() + 5.0f + (r.getHeight() - 10.0f) * 0.2f });        // -36..+24 : +12 dB
        const auto& env = a.getEnvelopes();
        check (env.channel (5).n == 3 && near (env.channel (5).pts[1].t, 0.25f, 2e-3f) && near (env.channel (5).pts[1].db, 12.0f, 0.4f)
                   && env.channel (2).isFlatZero() && env.global().isFlatZero(), "point pose sur le canal 6 seulement");

        juce::MemoryBlock state; a.getStateInformation (state);
        MultiEnvelopeProcessor b; b.setStateInformation (state.getData(), (int) state.getSize());
        check (b.showChosen && b.chosen == a.chosen && ! b.groupEdit, "choix enregistre avec la session");

        click (header (2), juce::ModifierKeys::commandModifier);
        check (shown() == "6", "Cmd-clic : canal retire de la vue");
        click (header (5), juce::ModifierKeys::commandModifier);
        check (shown() == "6", "le dernier canal reste affiche");
        ed->pickChannel (0); ed->pickChannel (7);
        check (shown() == "1 6 8", "liste : canaux ajoutes");
        ed->refreshNow();
        ed->pickChannel (0); ed->pickChannel (7); ed->pickChannel (5);
        check (! a.showChosen && shown() == "0 1 2 3 4 5 6 7 8", "liste videe : retour a tous les canaux");
        click (header (1)); click (header (4), juce::ModifierKeys::shiftModifier);
        check (a.chosen == 0b11110, "Maj-clic : une suite de canaux");
        ed->setMode (true, false);
        check (shown() == "0", "vue Global inchangee");
        a.chosen = (juce::uint64) 1 << 40; a.showChosen = true; ed->setMode (true, true); ed->refreshNow();
        check (shown() == "0 1 2 3 4 5 6 7 8", "canal choisi absent de la piste : tous les canaux affiches");
    }
    {   // 64 canaux : la vue des canaux choisis défile si elle est trop remplie
        MultiEnvelopeProcessor a; a.setBusesLayout (discrete (64)); a.prepareToPlay (48000.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> base (a.createEditor());
        auto* ed = dynamic_cast<MultiEnvelopeEditor*> (base.get());
        ed->setMode (true, true); a.chosen = ~(juce::uint64) 0; ed->setChosen (true);
        check (near (ed->view.laneArea (1).getHeight(), 44.0f, 1.0f) && ed->view.laneArea (64).isEmpty(), "64 canaux choisis : pistes lisibles, defilement");
        a.chosen = (juce::uint64) 1 << 63; ed->refreshNow();
        check (ed->view.laneArea (64).getHeight() > 300.0f, "canal 64 seul : pleine hauteur");
    }

    // --- Édition de groupe ---------------------------------------------------------
    {
        check (near (followDb (0, -6, 3, -36, 24, true), -3) && near (followDb (0, 20, 10, -36, 24, true), 24) && near (followDb (0, -30, -20, -36, 24, true), -35.9f),
               "groupe : ecart garde, dans la plage");
        check (followDb (0, silentDb, 10, -36, 24, true) == silentDb && followDb (-10, 0, silentDb, -36, 24, true) == silentDb
                   && followDb (silentDb, -3, silentDb, -36, 24, true) == -3 && followDb (silentDb, 20, 5, -36, 24, true) == 5,
               "groupe : silence commun, aucun bond en quittant le silence");

        MultiEnvelopeProcessor a; a.cancelAutoArm();
        a.setBusesLayout (discrete (8)); a.prepareToPlay (48000.0, 512); a.setDurationSeconds (4.0);
        std::unique_ptr<juce::AudioProcessorEditor> base (a.createEditor());
        auto* ed = dynamic_cast<MultiEnvelopeEditor*> (base.get());
        ed->setSize (1200, 1600); ed->setMode (true, true); ed->refreshNow();
        auto& v = ed->view;
        const int left = juce::ModifierKeys::leftButtonModifier, cmd = left | juce::ModifierKeys::commandModifier, alt = left | juce::ModifierKeys::altModifier;
        const auto event = [] (juce::Component& c, juce::Point<float> p, juce::Point<float> from, int mods)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (mods), 1.0f, 0, 0, 0, 0, &c, &c, now, from, now, 1, p != from);
        };
        const auto drag = [&] (juce::Component& c, std::vector<juce::Point<float>> path, int mods)
        {
            c.mouseDown (event (c, path[0], path[0], mods));
            for (size_t i = 1; i < path.size(); ++i) c.mouseDrag (event (c, path[i], path[0], mods));
            c.mouseUp (event (c, path.back(), path[0], mods));
        };
        const auto at = [&] (int ch, float t, float level)              // plage -36..+24
        {
            const auto r = v.laneArea (ch + 1).reduced (0.0f, 5.0f);
            return juce::Point<float> (r.getX() + t * r.getWidth(), r.getBottom() - (level + 36.0f) / 60.0f * r.getHeight());
        };
        const auto env = [&] (int ch) -> const Bpf& { return a.getEnvelopes().channel (ch); };
        const auto is = [&] (int ch, int i, float t, float level) { return i < env (ch).n && near (env (ch).pts[(size_t) i].t, t, 3e-3f) && near (env (ch).pts[(size_t) i].db, level, 0.7f); };

        EnvSet e; e.channel (1).reset (-6.0f); e.channel (2).reset (3.0f); e.channel (2).insert (0.5f, 9.0f); e.channel (4).reset (silentDb);
        a.setEnvelopes (e, false);
        a.chosen = 0b10110;                                            // canaux 2, 3 et 5

        drag (v, { at (1, 0.5f, 0.0f), at (1, 0.5f, 6.0f) }, left);   // canal 2 : -6 -> +6 au milieu
        check (env (1).n == 3 && is (1, 1, 0.5f, 6.0f) && env (2).n == 3 && is (2, 1, 0.5f, 21.0f) && env (3).isFlatZero() && env (0).isFlatZero() && a.getEnvelopes().global().isFlatZero(),
               "groupe : point ajoute aux canaux choisis seulement, sans doublon");
        check (env (4).n == 3 && env (4).pts[1].db == silentDb, "groupe : un canal au silence y reste");
        check (a.undo() && env (1).n == 2 && env (2).n == 3 && env (4).n == 2, "groupe : une seule annulation pour tous");

        drag (v, { at (2, 0.5f, 9.0f), at (2, 0.55f, 4.0f), at (2, 0.6f, 15.0f) }, left);   // point existant du canal 3 : +6 dB, plus tard
        check (is (2, 1, 0.6f, 15.0f) && env (2).n == 3 && is (1, 1, 0.6f, 0.0f) && env (1).n == 3, "groupe : point deplace, un seul point ajoute la ou il en manque");
        drag (v, { at (1, 0.6f, 0.0f), at (1, 0.4f, -10.0f) }, left);
        check (is (1, 1, 0.4f, -10.0f) && is (2, 1, 0.4f, 5.0f), "groupe : les points lies suivent ensemble, ecart garde");
        v.mouseMove (event (v, at (1, 0.4f, -10.0f), at (1, 0.4f, -10.0f), 0));
        {
            juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-groupe.png"));
            f.deleteFile(); juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds()), os);
        }
        drag (v, { at (1, 0.4f, -10.0f), at (1, 0.4f, -36.0f) }, left);
        check (env (1).pts[1].db == silentDb && env (2).pts[1].db == silentDb, "groupe : silence pour tous");
        a.undo();
        drag (v, { at (2, 0.0f, 3.0f), at (2, 0.0f, 8.0f) }, left);
        check (is (2, 0, 0.0f, 8.0f) && is (1, 0, 0.0f, -1.0f) && env (1).n == 3, "groupe : extremites liees");
        const auto twice = [&] (juce::Component& c, juce::Point<float> p, int mods)       // ordre de JUCE : mouseUp, puis mouseDoubleClick
        {
            drag (c, { p }, mods); drag (c, { p }, mods); c.mouseDoubleClick (event (c, p, p, mods));
        };
        // Option : un seul canal du groupe
        drag (v, { at (1, 0.4f, -10.0f), at (1, 0.4f, -20.0f) }, alt);
        check (is (1, 1, 0.4f, -20.0f) && is (2, 1, 0.4f, 5.0f) && env (1).n == 3 && a.chosen == 0b10110, "Option : point deplace sur un seul canal, le choix reste");
        a.undo();
        drag (v, { at (2, 0.7f, 10.0f) }, alt);
        check (env (2).n == 4 && env (1).n == 3 && env (4).n == 3, "Option : point ajoute sur un seul canal");
        twice (v, at (2, 0.7f, 10.0f), alt);
        check (env (2).n == 3 && env (1).n == 3, "Option + double-clic : ce point efface");
        twice (v, at (2, 0.4f, 5.0f), alt);
        check (env (2).n == 2 && env (1).n == 3 && env (4).n == 3, "Option + double-clic : point lie efface sur un seul canal");
        a.undo();
        v.mouseMove (event (v, at (2, 0.4f, 5.0f), at (2, 0.4f, 5.0f), juce::ModifierKeys::altModifier));
        v.keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey, juce::ModifierKeys (juce::ModifierKeys::altModifier), 0));
        check (env (2).n == 2 && env (1).n == 3, "Option + Suppr : un seul canal");
        a.undo();
        {
            std::vector<juce::Point<float>> line; for (int i = 0; i <= 10; ++i) line.push_back (at (1, 0.6f + 0.02f * (float) i, 5.0f));
            drag (v, line, alt | cmd);
            check (env (1).n > 8 && env (2).n == 3, "Option + Cmd : dessin libre sur un seul canal");
            a.undo();
        }
        twice (v, at (1, 0.4f, -10.0f), left);
        check (env (1).n == 2 && env (2).n == 2, "groupe : point efface partout");

        // Dessin libre
        e = EnvSet(); e.channel (1).reset (-6.0f); e.channel (2).reset (3.0f); a.setEnvelopes (e, false);
        std::vector<juce::Point<float>> path; for (int i = 0; i <= 20; ++i) path.push_back (at (1, 0.2f + 0.02f * (float) i, -6.0f + (float) (i % 10)));
        drag (v, path, cmd);
        bool same = env (1).n > 15 && env (1).n == env (2).n;
        for (int i = 0; same && i < env (1).n; ++i) same = near (env (2).pts[(size_t) i].db - env (1).pts[(size_t) i].db, 9.0f, 0.05f) && env (2).pts[(size_t) i].t == env (1).pts[(size_t) i].t;
        check (same, "groupe : dessin libre, meme trace a ecart constant");

        // Menu
        v.applyToEnvelope (2, 5);
        check (env (1).pts[0].db == silentDb && env (2).pts[0].db == silentDb && env (4).pts[0].db == silentDb && env (0).pts[0].db == 0.0f, "groupe : fondu d'entree sur chaque canal choisi");
        v.applyToEnvelope (2, 1);
        check (env (1).isFlatZero() && env (2).isFlatZero(), "groupe : remise a 0 dB");
        e = EnvSet(); a.setEnvelopes (e, false);
        drag (v, { at (0, 0.5f, 10.0f) }, left);
        check (env (0).n == 3 && env (1).n == 2 && env (2).n == 2 && a.chosen == 0b10110, "un canal hors du groupe se modifie seul, le choix reste");
        a.groupEdit = false; drag (v, { at (1, 0.5f, 10.0f) }, left);
        check (env (1).n == 3 && env (2).n == 2, "Modifier ensemble decoche : un seul canal");
        a.groupEdit = true;

        // Statique
        ed->setSize (1200, 720); ed->setMode (false, true); ed->refreshNow();
        auto& st = ed->staticView;
        const auto level = [&] (int ch) { return a.apvts.getRawParameterValue (ParamID::channelGain (ch))->load(); };
        const float w = juce::jmin (70.0f, ((float) st.getWidth() - 84.0f) / 8.0f);
        const auto column = [&] (int ch, float y) { return juce::Point<float> (84.0f + w * ((float) ch + 0.5f), y); };
        setParam (a, ParamID::channelGain (2).toRawUTF8(), -10.0f); setParam (a, ParamID::channelGain (4).toRawUTF8(), channelGainMin);
        drag (st, { column (1, 200), column (1, 250) }, left);
        check (level (1) < -4.0f && near (level (2), level (1) - 10.0f, 0.11f) && near (level (4), channelGainMin) && near (level (0), 0.0f), "Statique : faders du groupe, ecart garde, muet inchange");
        {
            juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-groupe-statique.png"));
            st.mouseMove (event (st, column (1, 200), column (1, 200), 0));
            f.deleteFile(); juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds()), os);
        }
        drag (st, { column (1, 200), column (1, 3000) }, left);
        check (near (level (1), channelGainMin) && near (level (2), channelGainMin), "Statique : tout le groupe muet en bas de course");
        twice (st, column (1, 200), left);
        check (near (level (1), 0.0f) && near (level (2), 0.0f) && near (level (4), 0.0f), "Statique : double-clic, groupe a 0 dB");
        drag (st, { column (1, 200), column (1, 250) }, alt);
        check (level (1) < -4.0f && near (level (2), 0.0f) && near (level (4), 0.0f), "Statique, Option : un seul fader");
        drag (st, { column (2, 200), column (2, 250) }, alt); twice (st, column (2, 200), alt);
        check (level (1) < -4.0f && near (level (2), 0.0f), "Statique, Option + double-clic : un seul fader a 0 dB");
        drag (st, { column (6, 8) }, left); drag (st, { column (7, 8) }, cmd);
        check (a.chosen == 0b11000000 && near (level (6), 0.0f), "Statique : choix par les noms");
        drag (st, { column (3, 200), column (3, 230) }, left);
        check (level (3) < -2.0f && near (level (6), 0.0f) && a.chosen == 0b11000000, "Statique : fader hors du groupe, seul");
    }

    // --- Les deux modes de lecture, comme dans tous les plug-ins dynamiques -----
    {
        ListenTest t;
        const auto of = [] (juce::AudioProcessor& p) -> MultiEnvelopeProcessor& { return dynamic_cast<MultiEnvelopeProcessor&> (p); };
        const auto ed = [] (juce::AudioProcessorEditor& e) -> MultiEnvelopeEditor& { return dynamic_cast<MultiEnvelopeEditor&> (e); };
        t.create = [] { auto p = std::make_unique<MultiEnvelopeProcessor>(); p->setBusesLayout (discrete (8)); return p; };
        t.timelineOf = [of] (juce::AudioProcessor& p) -> mcd::SelectionTimeline& { return of (p).getTimeline(); };
        t.replayOf   = [of] (juce::AudioProcessor& p) -> mcd::CursorReplay& { return of (p).getReplay(); };
        t.laneOf     = [ed] (juce::AudioProcessorEditor& e) -> mcd::CursorLane& { return ed (e).lane; };
        t.tracksOf   = [ed] (juce::AudioProcessorEditor& e) -> juce::Component& { return ed (e).view; };
        t.timeAreaOf = [ed] (juce::AudioProcessorEditor& e) { return ed (e).view.timeArea(); };
        t.refresh    = [ed] (juce::AudioProcessorEditor& e) { ed (e).refreshNow(); };
        t.showDynamic = [ed] (juce::AudioProcessorEditor& e, bool d) { ed (e).setMode (d, true); };
        t.check = [] (bool ok, const juce::String& s) { check (ok, s.toRawUTF8()); };
        t.run();
    }

    // --- Origine fixe, en détail : souris, son, courbe, barre de départ -------
    {
        MultiEnvelopeProcessor a; AuditionPreview host; juce::MidiBuffer m;
        a.setBusesLayout (discrete (8));
        a.setPlayHead (&host);
        a.prepareToPlay (host.rate, 512);
        std::unique_ptr<juce::AudioProcessorEditor> base (a.createEditor());
        auto& ed = *dynamic_cast<MultiEnvelopeEditor*> (base.get());
        a.armCapture();
        std::vector<float> out; std::vector<double> cursor;
        const auto run = [&] (juce::int64 length)           // niveau : 0,1 au début de la sélection, +0,1 par seconde
        {
            out.clear(); cursor.clear();
            host.listen (8, 10.0, length, [&] { a.prepareToPlay (host.rate, 512); }, [&] (juce::AudioBuffer<float>& b)
            {
                for (int c = 0; c < 8; ++c)
                    for (int s = 0; s < b.getNumSamples(); ++s) b.setSample (c, s, 0.1f + 0.1f * (float) (host.sec - 10.0 + s / host.rate));
                a.processBlock (b, m);
                ed.refreshNow();
                if (host.playing) { out.insert (out.end(), b.getReadPointer (5), b.getReadPointer (5) + b.getNumSamples()); cursor.push_back (a.getReplay().cursor); }
            });
        };
        ed.refreshNow(); run (132300); host.silence(); ed.refreshNow();
        EnvSet e; e.global().insert (0.5f, -24.0f);
        a.setEnvelopes (e, true);

        const auto area = ed.view.timeArea();
        const auto mouse = [&] (double phase)
        {
            const juce::Point<float> p ((float) area.getX() + (float) phase * (float) area.getWidth(), 8.0f);
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys::leftButtonModifier, 1.0f, 0, 0, 0, 0, &ed.view, &ed.view, now, p, now, 1, false);
        };
        const auto clickRuler = [&] (double phase) { ed.view.mouseDown (mouse (phase)); ed.refreshNow(); ed.view.mouseUp (mouse (phase)); ed.refreshNow(); };
        const auto markPhase = [&] { return (ed.lane.startMark().getBounds().getCentreX() - ed.view.getX() - area.getX()) / (double) area.getWidth(); };
        const auto close = [] (double x, double y, double tol) { return std::abs (x - y) < tol; };
        const auto expected = [&] (double phase)            // son de cet endroit, traité par la courbe du même endroit
        {
            const double d = phase < 0.5 ? -48.0 * phase : -48.0 * (1.0 - phase);
            return (0.1 + 0.3 * phase) * std::pow (10.0, d / 20.0);
        };

        clickRuler (0.6);
        check (close (a.getReplay().cursor, 0.6, 0.002) && a.getEnvelopes().global().n == 3 && ! ed.lane.startMark().isVisible(), "clic dans la regle : place le curseur, sans ajouter de point");
        run (22050);
        check (close (out[10000], expected (10000.0 / 132300.0), 1e-3), "bouton releve : on entend le DAW normalement");
        host.silence(); clickRuler (0.6);
        ed.lane.originBtn.onClick(); ed.refreshNow();
        check (ed.lane.startMark().isVisible() && close (markPhase(), 0.6, 0.002), "depuis le curseur : barre de depart affichee");
        bool sound = true, moves = true, stays = true;
        for (int k = 0; k < 2; ++k)                         // deux lectures de suite : même départ
        {
            run (22050); host.silence(); ed.refreshNow();
            for (int s : { 1000, 10000, 20000 })
                sound = sound && close (out[(size_t) s], expected (0.6 + s / 132300.0), 1e-3);
            moves = moves && close (cursor.front(), 0.6, 0.005) && close (cursor.back(), 0.6 + 22050.0 / 132300.0, 0.01);
            stays = stays && close (markPhase(), 0.6, 0.002) && close (a.getReplay().cursor, cursor.back(), 1e-4);
        }
        check (sound, "  son et enveloppe de l'endroit choisi, a chaque lecture");
        check (moves && stays, "  le curseur avance, la barre reste fixe");
        run (22050); clickRuler (0.2); run (4410);
        check (close (cursor.front(), 0.2, 0.005) && close (markPhase(), 0.2, 0.002), "  clic dans la regle : nouveau depart");
        host.silence(); ed.refreshNow();
        for (const bool perChannel : { false, true })
        {
            ed.setMode (true, perChannel); a.getReplay().playFrom (0.2); a.getReplay().cursor = 0.55; ed.refreshNow();
            juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (perChannel ? "editor-depart-canaux.png" : "editor-depart-global.png"));
            f.deleteFile(); juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (ed.createComponentSnapshot (ed.getLocalBounds()), os);
        }
        {
            EnvSet x = a.getEnvelopes(); x.channel (2).insert (0.3f, 6.0f); x.channel (5).insert (0.7f, -18.0f); a.setEnvelopes (x, true);
            a.chosen = 0b100100; ed.setChosen (true); a.getReplay().cursor = 0.55; ed.refreshNow();
            for (auto [w, h, n] : { std::tuple { 1200, 720, "editor-choisis.png" }, std::tuple { 900, 520, "editor-choisis-petit.png" } })
            {
                ed.setSize (w, h); ed.refreshNow();
                juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (n));
                f.deleteFile(); juce::FileOutputStream os (f);
                juce::PNGImageFormat().writeImageToStream (ed.createComponentSnapshot (ed.getLocalBounds()), os);
            }
            a.getReplay().setMode (mcd::PlayMode::resume); ed.setSize (1200, 720); ed.refreshNow();
            { juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-reprise.png")); f.deleteFile(); juce::FileOutputStream os (f);
              juce::PNGImageFormat().writeImageToStream (ed.createComponentSnapshot (ed.getLocalBounds()), os); }
            a.getReplay().setMode (mcd::PlayMode::origin);
            ed.setChosen (false); a.setEnvelopes (e, true);
        }
        {   // « Appliquer » : transport arrêté, le son du DAW est traité depuis le début
            a.prepareToPlay (host.rate, 512); host.playing = false; host.sec = 10.0;
            juce::AudioBuffer<float> b (8, 512); bool ok = true;
            for (int k = 0; k < 200; ++k)
            {
                for (int c = 0; c < 8; ++c) for (int s = 0; s < 512; ++s) b.setSample (c, s, 0.1f + 0.1f * (float) ((k * 512 + s) / host.rate));
                a.processBlock (b, m);
                ok = ok && close (b.getSample (5, 100), expected ((k * 512 + 100) / 132300.0), 1e-3);
            }
            check (ok, "Appliquer, bouton reste enfonce : aucun effet sur le rendu");
        }
        ed.setMode (false, false);
        check (! ed.lane.startMark().isVisible(), "onglet Statique : lecture normale");
        base.reset(); a.setPlayHead (nullptr);
    }

    // --- Journal de diagnostic ---------------------------------------------
    {
        MultiEnvelopeProcessor a;
        const auto f = a.getDiagnosticFile();
        const bool existed = f.existsAsFile();
        const auto before = existed ? f.getSize() : 0;
        a.setDiagnostics (true);
        a.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m;
        for (int k = 0; k < 5; ++k) { b.clear(); a.processBlock (b, m); }
        a.setDiagnostics (false);
        const auto txt = f.loadFileAsString().substring ((int) before);
        check (txt.contains ("START") && txt.contains ("reason=restart") && txt.contains ("block"), "journal de diagnostic ecrit");
        std::printf ("%s", txt.getLastCharacters (600).toRawUTF8());
        if (! existed) f.deleteFile();
    }

    // --- Plage -36/+36 et transfert d'état vers une instance de rendu -------
    {
        auto run = [] (MultiEnvelopeProcessor& x, std::vector<float>& out)
        {
            x.prepareToPlay (48000.0, 512);
            x.reset();
            juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
            out.clear();
            for (int k = 0; k < 94; ++k)
            {
                for (int c = 0; c < 2; ++c) for (int s2 = 0; s2 < 512; ++s2) b.setSample (c, s2, 0.25f);
                x.processBlock (b, m);
                out.push_back (b.getMagnitude (0, 0, 512));
            }
        };
        MultiEnvelopeProcessor a;
        a.cancelAutoArm();
        a.setDurationSeconds (1.0);
        EnvSet e;
        e.global().insert (0.5f, -12.0f);
        e.global().pts[1 + 1].db = 6.0f;
        a.setEnvelopes (e, false);
        setParam (a, ParamID::rangeMax, 36.0f);
        std::vector<float> oa, ob, oc;
        run (a, oa);
        setParam (a, ParamID::rangeMax, 24.0f);
        run (a, oc);
        setParam (a, ParamID::rangeMax, 36.0f);
        juce::MemoryBlock st; a.getStateInformation (st);
        MultiEnvelopeProcessor b; b.setStateInformation (st.getData(), (int) st.getSize());
        run (b, ob);
        float da = 0, db2 = 0, pa = 0, pb = 0;
        for (size_t i = 0; i < oa.size(); ++i) { da = juce::jmax (da, std::abs (oa[i] - oc[i])); db2 = juce::jmax (db2, std::abs (oa[i] - ob[i])); pa = juce::jmax (pa, oa[i]); pb = juce::jmax (pb, ob[i]); }
        std::printf ("   plage 36 vs 24 : ecart max %.6f ; instance copiee : ecart max %.6f ; crete A %.4f B %.4f ; B arme=%d\n", da, db2, pa, pb, (int) b.getCaptureState());
        check (da < 1e-6f, "changer la plage ne change pas le gain");
        check (db2 < 1e-6f, "instance de rendu (etat copie) = meme resultat");
    }

    // --- Etat avec enveloppes dessinees, sans capture : pas de rearmement ---
    {
        MultiEnvelopeProcessor a; a.cancelAutoArm();
        EnvSet e; e.global().reset (-6.0f); a.setEnvelopes (e, false);
        juce::MemoryBlock st; a.getStateInformation (st);
        MultiEnvelopeProcessor b; b.setStateInformation (st.getData(), (int) st.getSize());
        check (b.getCaptureState() == CaptureState::idle, "etat copie avec enveloppes : instance de rendu non armee");
        MultiEnvelopeProcessor c; c.armCapture(); c.setEnvelopes (e, false);
        c.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buf2 (2, 256); juce::MidiBuffer m;
        for (int k = 0; k < 2; ++k) { for (int s2 = 0; s2 < 256; ++s2) { buf2.setSample (0, s2, 0.5f); buf2.setSample (1, s2, 0.5f); } c.processBlock (buf2, m); }
        check (c.getCaptureState() == CaptureState::recording && near (buf2.getSample (0, 10), 0.5f * db (-6.0f), 1e-4f), "pendant une capture, l'enveloppe est quand meme appliquee");
    }

    // --- Traitement 8 canaux ------------------------------------------------
    MultiEnvelopeProcessor p;
    p.cancelAutoArm();
    setParam (p, ParamID::curve, 0.0f);     // courbe de la 1.1 : ces valeurs doivent rester les memes
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add (juce::AudioChannelSet::discreteChannels (8));
    l.outputBuses.add (juce::AudioChannelSet::discreteChannels (8));
    check (p.setBusesLayout (l), "layout 8 canaux");
    check (! p.checkBusesLayoutSupported ([] { juce::AudioProcessor::BusesLayout x; x.inputBuses.add (juce::AudioChannelSet::stereo()); x.outputBuses.add (juce::AudioChannelSet::mono()); return x; }()),
           "refuse entree != sortie");

    const double sr = 48000.0;
    const int bs = 512;
    p.prepareToPlay (sr, bs);
    p.setDurationSeconds (1.0);

    EnvSet e;
    e.global().pts[1].db = -6.0f;          // globale 0 -> -6 dB
    e.channel (2).reset (6.0f);            // canal 3 : +6 dB constant
    e.channel (7).pts[0].db = silentDb;    // canal 8 : fondu d'entrée depuis le silence
    p.setEnvelopes (e, true);

    juce::AudioBuffer<float> buf (8, bs);
    juce::MidiBuffer midi;
    auto fillDc = [&] (float v) { for (int c = 0; c < 8; ++c) for (int s = 0; s < bs; ++s) buf.setSample (c, s, v); };

    p.reset();
    int done = 0;
    float atHalf[8] {};
    const int halfSample = 24000;
    while (done < (int) sr)
    {
        fillDc (0.1f);
        p.processBlock (buf, midi);
        if (done <= halfSample && halfSample < done + bs)
            for (int c = 0; c < 8; ++c) atHalf[c] = buf.getSample (c, halfSample - done);
        done += bs;
    }
    check (near (atHalf[0], 0.1f * db (-3.0f), 1e-4f), "canal 1 : globale seule, -3 dB a mi-parcours");
    check (near (atHalf[2], 0.1f * db (-3.0f + 6.0f), 1e-4f), "canal 3 : globale + canal (+6 dB) s'additionnent en dB");
    check (near (atHalf[7], 0.1f * db (-3.0f) * 0.5f, 1e-4f), "canal 8 : fondu depuis le silence (amplitude)");
    check (p.getPlayPosition() > 0.98f, "position suivie jusqu'a la fin");

    // Redémarrage : retour au début de l'enveloppe
    p.reset();
    fillDc (0.1f);
    p.processBlock (buf, midi);
    check (near (buf.getSample (0, 0), 0.1f, 1e-4f) && near (buf.getSample (7, 0), 0.0f, 1e-5f), "nouveau rendu : enveloppe reprise au debut");

    // Enveloppe désactivée
    setParam (p, ParamID::envOn, 0.0f);
    p.reset();
    fillDc (0.1f);
    p.processBlock (buf, midi);
    check (near (buf.getSample (7, 100), 0.1f, 1e-4f), "enveloppe desactivee = transparent");
    setParam (p, ParamID::envOn, 1.0f);

    // --- Volumes et clip ----------------------------------------------------
    p.resetAllClips();
    setParam (p, ParamID::outGain, 12.0f);
    p.prepareToPlay (sr, bs);   // pas de rampe : gain appliqué directement
    p.reset();
    for (int k = 0; k < 4; ++k) { fillDc (0.5f); p.processBlock (buf, midi); }
    check (p.hasClipped (2) && p.hasClipped (0), "voyant de clip allume (sortie > 0 dBFS)");
    p.resetClip (2);
    check (! p.hasClipped (2) && p.hasClipped (0), "remise a zero d'un voyant");
    setParam (p, ParamID::outGain, 0.0f);
    setParam (p, ParamID::inGain, -6.0f);
    p.prepareToPlay (sr, bs);
    p.reset();
    fillDc (0.1f);
    p.processBlock (buf, midi);
    check (near (buf.getSample (0, 0), 0.1f * db (-6.0f), 1e-4f), "volume d'entree -6 dB");
    setParam (p, ParamID::inGain, 0.0f);
    p.prepareToPlay (sr, bs);

    // --- Capture de la sélection -------------------------------------------
    p.armCapture();
    p.reset();
    const int capLen = (int) (sr * 2.5);
    done = 0;
    while (done < capLen)
    {
        const int n = juce::jmin (bs, capLen - done);
        juce::AudioBuffer<float> b2 (8, n);
        for (int c = 0; c < 8; ++c)
            for (int s = 0; s < n; ++s)
            {
                const double t = (double) (done + s) / sr;
                const float env = (float) (t / 2.5);   // rampe d'amplitude : 0 -> 1 (canal 1) ; 0.5 constant ailleurs
                b2.setSample (c, s, (c == 0 ? env * 0.9f : 0.5f) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * t));
            }
        p.processBlock (b2, midi);
        if (done == 0)
            check (p.getCaptureState() == CaptureState::recording, "capture demarree au debut du rendu");
        done += n;
    }
    p.reset();
    fillDc (0.0f);
    p.processBlock (buf, midi);    // le départ suivant clôt la capture
    const auto w = p.getWaveView();
    check (p.getCaptureState() == CaptureState::idle, "capture terminee au rendu suivant");
    check (std::abs (p.getDurationSeconds() - 2.5) < 1e-6, "duree = longueur de la selection capturee");
    check (w.channels == 8 && w.bins > 100, "forme d'onde enregistree (8 canaux)");
    float pk7 = 0.0f;
    for (int b = 0; b < w.bins; ++b) pk7 = juce::jmax (pk7, p.binMax (7, b));
    check (near (pk7, 0.5f, 0.01f), "crete capturee correcte");

    // --- Etat --------------------------------------------------------------
    {
        EnvSet e2 = p.getEnvelopes();
        e2.global().reset();
        e2.global().insert (0.2f, silentDb);
        e2.global().insert (0.5f, 3.0f);
        e2.global().pts[0].db = silentDb;
        e2.channel (0).reset (-4.0f);
        e2.channel (0).insert (0.8f, 12.0f);
        e2.channel (2).reset();
        e2.channel (7).reset();
        p.setEnvelopes (e2, true);
    }
    setParam (p, ParamID::rangeMin, -48.0f);
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    MultiEnvelopeProcessor q;
    q.setBusesLayout (l);
    check (q.isAutoArmed(), "nouvelle instance armee avant restauration");
    q.setStateInformation (mb.getData(), (int) mb.getSize());
    const auto wq = q.getWaveView();
    check (q.getCaptureState() == CaptureState::idle, "capture restauree : pas de nouvel armement");
    check (q.getEnvelopes().global().n == 4 && near (q.getEnvelopes().channel (0).pts[1].db, 12.0f), "enveloppes sauvees / restaurees");
    check (std::abs (q.getDurationSeconds() - 2.5) < 1e-3 && near (q.rangeMin(), -48.0f), "duree et plage restaurees");
    check (wq.bins == w.bins && wq.channels == 8 && near (q.binMax (7, w.bins / 2), p.binMax (7, w.bins / 2), 0.001f), "forme d'onde restauree");

    // Annuler / rétablir
    check (p.undo() && p.getEnvelopes().channel (2).pts[0].db == 6.0f, "annuler");
    check (p.redo() && p.getEnvelopes().channel (2).isFlatZero(), "retablir");

    // === Collection MCD (1.1) ===================================================

    // --- Lecture depuis n'importe quel endroit de la timeline ------------------
    {
        FakeHost host; host.sec = 100.0;
        MultiEnvelopeProcessor a;
        a.setPlayHead (&host);
        a.prepareToPlay (48000.0, 480);
        juce::AudioBuffer<float> b (2, 480); juce::MidiBuffer m;
        const auto play = [&] (int blocks) { for (int k = 0; k < blocks; ++k) { fillAll (b, 0.5f); a.processBlock (b, m); host.sec += 0.01; } };
        play (200);                                           // capture : 100 s -> 102 s
        host.playing = false; play (1);
        check (std::abs (a.getDurationSeconds() - 2.0) < 1e-6, "Auto : selection de 2 s capturee a 100 s");
        EnvSet e; e.global().pts[1].db = -20.0f;              // 0 -> -20 dB
        a.setEnvelopes (e, true);
        host.sec = 101.0; host.playing = true; play (1);      // lecture lancee au milieu
        check (near (b.getSample (0, 0), 0.5f * db (-10.0f), 1e-3f), "Auto : lecture lancee au milieu, enveloppe au milieu");
        host.playing = false; play (1);
        host.sec = 99.0; host.playing = true; play (150);     // depart avant la selection
        check (near (b.getSample (0, 0), 0.5f * db (-20.0f * 0.245f), 2e-3f), "Auto : depart avant la selection, enveloppe calee sur elle");
        host.playing = false; a.prepareToPlay (48000.0, 480); // rendu destructif, transport arrete
        fillAll (b, 0.5f); a.processBlock (b, m);
        check (near (b.getSample (0, 0), 0.5f, 1e-3f), "Auto : rendu transport arrete, enveloppe depuis le debut");
        a.setPlayHead (nullptr);
    }

    // --- 64 canaux ---------------------------------------------------------------
    {
        MultiEnvelopeProcessor a;
        check (a.setBusesLayout (discrete (64)), "layout 64 canaux");
        check (! a.checkBusesLayoutSupported (discrete (65)), "refuse 65 canaux");
        a.setDurationSeconds (1.0);
        a.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> b (64, 512); juce::MidiBuffer m;
        for (int k = 0; k < 94; ++k)
        {
            for (int c = 0; c < 64; ++c)
                for (int s2 = 0; s2 < 512; ++s2)
                    b.setSample (c, s2, (0.1f + 0.012f * (float) c) * (float) std::sin (0.02 * (c + 1) * 0.3 * (k * 512 + s2)));
            a.processBlock (b, m);
        }
        a.reset(); fillAll (b, 0.0f); a.processBlock (b, m);
        check (a.getWaveView().channels == 64, "capture sur 64 canaux");
        EnvSet e;
        for (int c = 0; c < 64; ++c) e.channel (c).reset (-0.25f * (float) c);
        a.setEnvelopes (e, false);
        juce::MemoryBlock st; a.getStateInformation (st);
        MultiEnvelopeProcessor r; r.setBusesLayout (discrete (64)); r.setStateInformation (st.getData(), (int) st.getSize());
        r.prepareToPlay (48000.0, 512);
        fillAll (b, 0.5f); r.processBlock (b, m);
        bool ok = true;
        for (int c = 0; c < 64; ++c) ok = ok && near (b.getSample (c, 100), 0.5f * db (-0.25f * (float) c), 1e-4f);
        check (ok, "64 enveloppes distinctes, apres sauvegarde / restauration");

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < 940; ++k) { fillAll (b, 0.5f); r.processBlock (b, m); }
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("   64 canaux : 10 s d'audio traitees en %.0f ms\n", ms);
        for (int c = 0; c < 64; c += 3) if (auto* prm = r.apvts.getParameter (ParamID::channelGain (c))) prm->setValueNotifyingHost (prm->convertTo0to1 (-0.4f * (float) c));
        snapshot (r, true, false, "editor-64-global.png");
        snapshot (r, true, true, "editor-64-canaux.png");
        snapshot (r, false, false, "editor-64-statique.png");
    }

    // --- Onglets : clics répétés dans les deux sens ------------------------------------
    {
        MultiEnvelopeProcessor a;
        std::unique_ptr<juce::AudioProcessorEditor> ed (a.createEditor());
        const auto on = [&] (const char* t) { return findButton (*ed, t)->getToggleState(); };
        bool ok = true;
        for (int k = 0; k < 3; ++k)
        {
            click (*ed, "Canaux");    ok = ok && a.showChannels && on ("Canaux") && ! on ("Global");
            click (*ed, "Canaux");    ok = ok && a.showChannels && on ("Canaux") && ! on ("Global");
            click (*ed, "Global");    ok = ok && ! a.showChannels && on ("Global") && ! on ("Canaux");
            click (*ed, "Statique");  ok = ok && ! a.showDynamic && on ("Statique") && ! on ("Dynamique");
            click (*ed, "Dynamique"); ok = ok && a.showDynamic && on ("Dynamique") && ! on ("Statique");
        }
        check (ok, "onglets : allers-retours a la souris, un seul bouton allume");
    }

    // --- Types de courbe ------------------------------------------------------------------
    {
        const Curve all[] = { Curve::straight, Curve::linear, Curve::exponential, Curve::spline };
        juce::Random rnd (7);
        bool straightOk = true, continuous = true, bounded = true, hits = true, finite = true;
        for (int trial = 0; trial < 400; ++trial)
        {
            const bool silence = rnd.nextInt (3) != 0;
            const auto value = [&] { return rnd.nextInt (4) == 0 ? silentDb : -40.0f + 70.0f * rnd.nextFloat(); };
            Bpf b; b.pts[0].db = value(); b.pts[1].db = value();
            for (int i = rnd.nextInt (8); --i >= 0;) b.insert (rnd.nextInt (6) == 0 ? 0.5f : rnd.nextFloat(), value());
            for (auto cv : all)
                for (int k = 0; k < b.n - 1; ++k)
                {
                    const float a = juce::jlimit (-36.0f, 24.0f, b.pts[(size_t) k].db), c = juce::jlimit (-36.0f, 24.0f, b.pts[(size_t) k + 1].db);
                    const float ga = Bpf::valueToGain (Bpf::pointValue (b.pts[(size_t) k].db, -36, 24, silence));
                    const float gc = Bpf::valueToGain (Bpf::pointValue (b.pts[(size_t) k + 1].db, -36, 24, silence));
                    if (b.pts[(size_t) k + 1].t - b.pts[(size_t) k].t <= 0.0f) continue;
                    hits = hits && near (b.segmentGain (k, 0.0f, -36, 24, silence, cv), ga, 1e-3f * (1 + ga)) && near (b.segmentGain (k, 1.0f, -36, 24, silence, cv), gc, 1e-3f * (1 + gc));
                    float prev = b.segmentGain (k, 0.0f, -36, 24, silence, cv);
                    for (int i = 1; i <= 500; ++i)
                    {
                        const float u = (float) i / 500.0f, d = b.segmentDb (k, u, -36, 24, silence, cv), g = b.segmentGain (k, u, -36, 24, silence, cv);
                        finite = finite && std::isfinite (g) && std::isfinite (d);
                        if (cv == Curve::straight) straightOk = straightOk && near (d, a + (c - a) * u, 1e-3f);
                        if (cv != Curve::linear)   bounded = bounded && d >= juce::jmin (a, c) - 1e-2f && d <= juce::jmax (a, c) + 1e-2f;
                        continuous = continuous && std::abs (g - prev) < 0.06f * juce::jmax (0.05f, ga, gc);
                        prev = g;
                    }
                }
        }
        check (straightOk, "droites : toujours droites a l'ecran, silence compris");
        check (hits, "les quatre courbes passent par les points");
        check (bounded, "exponentielle et spline : aucun depassement");
        check (continuous && finite, "les quatre courbes : aucun saut de gain, silence compris");

        Bpf b; b.pts[0].db = -30.0f; b.pts[1].db = 0.0f;
        check (near (b.segmentGain (0, 0.5f, -36, 24, true, Curve::linear), 0.5f * (1.0f + db (-30.0f))), "lineaire : amplitude moyenne a mi-parcours");
        check (b.segmentDb (0, 0.5f, -36, 24, true, Curve::exponential) < -20.0f, "exponentielle montante : progressive au depart");
        Bpf c; c.pts[1].db = -30.0f;
        check (c.segmentDb (0, 0.5f, -36, 24, true, Curve::exponential) < -20.0f, "exponentielle descendante : symetrique");
        Bpf m; m.pts[0].db = -20.0f; m.insert (0.5f, -10.0f); m.pts[2].db = 0.0f;
        check (near (m.segmentDb (0, 0.5f, -36, 24, true, Curve::spline), -15.0f, 1e-3f), "spline : points alignes = droite");

        {   // Pas de cassure aux points : meme pente juste avant et juste apres
            Bpf q; q.pts[0].db = -30.0f; q.insert (0.1f, -20.0f); q.insert (0.5f, 5.0f); q.insert (0.6f, 15.0f); q.pts[4].db = 20.0f;
            bool smooth = true;
            for (int k = 0; k < 3; ++k)
            {
                const float hl = q.pts[(size_t) k + 1].t - q.pts[(size_t) k].t, hr = q.pts[(size_t) k + 2].t - q.pts[(size_t) k + 1].t, e2 = 0.001f;
                const float l = (q.segmentDb (k, 1, -36, 24, true, Curve::spline) - q.segmentDb (k, 1 - e2, -36, 24, true, Curve::spline)) / (hl * e2);
                const float r2 = (q.segmentDb (k + 1, e2, -36, 24, true, Curve::spline) - q.segmentDb (k + 1, 0, -36, 24, true, Curve::spline)) / (hr * e2);
                smooth = smooth && std::abs (l - r2) < 0.02f * juce::jmax (std::abs (l), std::abs (r2));
            }
            check (smooth, "spline : pente continue aux points");
        }

        // Session 1.1 : meme courbe et meme son ; nouvelle instance : droites
        MultiEnvelopeProcessor fresh; check (fresh.curve() == Curve::straight, "nouvelle instance : droites");
        setParam (fresh, ParamID::curve, 1.0f);
        juce::MemoryBlock st; fresh.getStateInformation (st);
        MultiEnvelopeProcessor old; old.setStateInformation (st.getData(), (int) st.getSize());
        check (old.curve() == Curve::smooth, "ancienne courbe conservee dans une session existante");

        // Choix dans le menu, puis images
        MultiEnvelopeProcessor v; v.cancelAutoArm(); v.setBusesLayout (discrete (3));
        EnvSet e; auto& g = e.global(); g.pts[0].db = silentDb; g.insert (0.2f, 6.0f); g.insert (0.4f, -18.0f); g.insert (0.6f, -6.0f); g.insert (0.8f, 12.0f); g.pts[(size_t) g.n - 1].db = silentDb;
        v.setEnvelopes (e, false);
        const char* names[] = { "courbe-droites.png", "courbe-lineaire.png", "courbe-exponentielle.png", "courbe-spline.png" };
        for (int i = 0; i < 4; ++i)
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (v.createEditor());
            for (auto* ch : ed->getChildren())
                if (auto* box = dynamic_cast<juce::ComboBox*> (ch))
                    if (box->indexOfItemId ((int) Curve::spline + 1) >= 0) box->setSelectedId ((int) all[i] + 1, juce::sendNotificationSync);
            check (v.curve() == all[i], juce::String ("menu courbe : choix ").toStdString().append (names[i]).c_str());
            ed = nullptr;
            snapshot (v, true, false, names[i], 1000, 540);
        }
    }

    // --- Volumes statiques par canal ------------------------------------------------
    {
        MultiEnvelopeProcessor a; a.cancelAutoArm();
        a.setBusesLayout (discrete (4));
        const auto g2 = ParamID::channelGain (1), g3 = ParamID::channelGain (2);
        setParam (a, g2.toRawUTF8(), -6.0f);
        setParam (a, g3.toRawUTF8(), channelGainMin);
        a.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> b (4, 256); juce::MidiBuffer m;
        fillAll (b, 0.123456789f); a.processBlock (b, m);
        check (b.getSample (0, 5) == 0.123456789f, "canal a 0 dB : signal inchange au bit pres");
        check (near (b.getSample (1, 5), 0.123456789f * db (-6.0f), 1e-5f), "canal 2 : -6 dB");
        check (b.getSample (2, 5) == 0.0f, "canal 3 : muet en bas de course");
        check (a.undo() == false, "historique vide au depart");
    }

    // --- Images de la notice (docs/) ------------------------------------------------
    {
        MultiEnvelopeProcessor a; a.setBusesLayout (discrete (8)); a.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> b (8, 512); juce::MidiBuffer m;
        juce::Random noise (3);
        for (int k = 0; k < 562; ++k)                          // 6 s de notes qui s'éteignent, décalées d'un canal à l'autre
        {
            for (int c = 0; c < 8; ++c)
                for (int s = 0; s < 512; ++s)
                {
                    const double t = (k * 512 + s) / 48000.0, note = std::fmod (t + 0.23 * c, 0.75 + 0.11 * c);
                    b.setSample (c, s, (float) (0.6 * std::exp (-3.5 * note) * std::sin (6.2832 * (110.0 + 35.0 * c) * t)) + 0.02f * (noise.nextFloat() - 0.5f));
                }
            a.processBlock (b, m);
        }
        a.reset(); b.clear(); a.processBlock (b, m); a.resetAllClips();
        EnvSet e;
        auto& g = e.global(); g.pts[0].db = silentDb; g.insert (0.08f, 0.0f); g.insert (0.45f, 3.0f); g.insert (0.7f, -9.0f); g.insert (0.85f, 0.0f); g.pts[(size_t) g.n - 1].db = silentDb;
        for (int c : { 1, 4 }) { auto& x = e.channel (c); x.reset (c == 1 ? -3.0f : 3.0f); x.insert (0.3f, c == 1 ? 6.0f : 12.0f); x.insert (0.6f, c == 1 ? -15.0f : -9.0f); }
        e.channel (6).insert (0.5f, -18.0f);
        a.setEnvelopes (e, false);
        setParam (a, ParamID::curve, (float) Curve::spline);
        snapshot (a, true, false, "dynamique-global.png", 1200, 660);
        snapshot (a, true, true, "dynamique-canaux.png", 1200, 720);
        a.chosen = 0b10010; a.showChosen = true;
        snapshot (a, true, true, "canaux-choisis.png", 1200, 560);
        for (int c = 0; c < 8; ++c) setParam (a, ParamID::channelGain (c).toRawUTF8(), (float) ((c * 5) % 9) - 6.0f);
        snapshot (a, false, true, "statique.png", 1000, 520);
    }

    // Images de l'éditeur
    setParam (p, ParamID::outGain, 6.0f);   // pour voir des zones d'écrêtage prévues
    snapshot (p, true, false, "editor-global.png");
    snapshot (p, true, true, "editor-canaux.png");
    snapshot (p, false, false, "editor-statique.png");
    snapshot (p, true, false, "editor-petit.png", 900, 520);

    std::printf (fails ? "\n%d ECHEC(S)\n" : "\nTOUS LES TESTS PASSENT\n", fails);
    return fails;
}
