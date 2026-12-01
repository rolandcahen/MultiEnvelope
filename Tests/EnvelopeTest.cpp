#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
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

static void snapshot (MultiEnvelopeProcessor& p, bool perChannel, const char* name)
{
    if (auto* ed = dynamic_cast<MultiEnvelopeEditor*> (p.createEditor()))
    {
        ed->setSize (1200, 720);
        for (auto* child : ed->getChildren())
            if (auto* v = dynamic_cast<EnvelopeView*> (child))
            {
                v->setPerChannel (perChannel);
                v->updatePrediction();
            }
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (name));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
        delete ed;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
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

    // Images de l'éditeur
    setParam (p, ParamID::outGain, 6.0f);   // pour voir des zones d'écrêtage prévues
    snapshot (p, false, "editor-global.png");
    snapshot (p, true, "editor-canaux.png");

    std::printf (fails ? "\n%d ECHEC(S)\n" : "\nTOUS LES TESTS PASSENT\n", fails);
    return fails;
}
