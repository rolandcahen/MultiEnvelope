#include "AuditionPreview.h"
#include <mcd/SelectionTimeline.h>
#include <mcd/UndoHistory.h>
#include <cstdio>

using namespace mcd;

static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "OK  " : "FAIL", what); if (! ok) ++fails; }

int main()
{
    const TestCache cache;
    // Historique
    {
        UndoHistory<int> h (3);
        int v = 0;
        for (int i = 1; i <= 5; ++i) { h.push (v); v = i; }
        check (h.undo (v) && v == 4 && h.undo (v) && v == 3 && h.undo (v) && v == 2 && ! h.undo (v), "historique borne a 3 niveaux");
        check (h.redo (v) && v == 3, "retablir");
        h.push (v); v = 9;
        check (! h.canRedo(), "une nouvelle action efface le retablissement");
    }

    // Capture longue : fusion des cases, crete et duree exactes, quelle que soit la taille des blocs
    for (int block : { 1, 37, 64, 512, 4096 })
    {
        SelectionCapture c;
        c.begin (2, 48000.0, true, 12.5);
        const int total = block == 1 ? 20011 : 700011, spike = total / 3;
        juce::AudioBuffer<float> b (2, block);
        for (int done = 0; done < total;)
        {
            const int n = juce::jmin (block, total - done);
            b.clear();
            if (spike >= done && spike < done + n) { b.setSample (0, spike - done, 0.9f); b.setSample (1, spike - done, -0.7f); }
            c.write (b, 2, n);
            done += n;
        }
        check (c.finish(), "capture non vide");
        const auto v = c.getView();
        const int bin = (int) (spike / v.binSize);
        check (v.totalSamples == total && v.bins <= SelectionCapture::maxBins && v.bins == (total + v.binSize - 1) / v.binSize, "duree et nombre de cases");
        check (c.binMax (0, bin) == 0.9f && c.binMin (1, bin) == -0.7f && c.binMax (0, bin == 0 ? 1 : bin - 1) == 0.0f, "crete dans la bonne case");

        SelectionCapture r;
        r.fromTree (c.toTree());
        check (r.getView().totalSamples == total && r.hasHostStart() && r.getHostStart() == 12.5
                   && std::abs (r.binMax (0, bin) - 0.9f) < 1e-3f, "capture restauree");
    }

    // 64 canaux : etat enregistre borne
    {
        SelectionCapture c;
        c.begin (64, 48000.0, false, 0.0);
        juce::AudioBuffer<float> b (64, 4096);
        for (int k = 0; k < 64; ++k) { b.clear(); if (k == 50) b.setSample (63, 7, 0.8f); c.write (b, 64, 4096); }
        c.finish();
        SelectionCapture r;
        const auto tree = c.toTree();
        r.fromTree (tree);
        const auto v = r.getView();
        check (tree["data"].toString().length() < 400000, "64 canaux : apercu enregistre allege");
        check (std::abs (r.binMax (63, (int) ((50 * 4096 + 7) / v.binSize)) - 0.8f) < 1e-3f && ! r.hasHostStart(), "64 canaux : crete conservee");
    }

    // Audition 2027 : faux depart de 7 echantillons, fin de lecture sans annonce
    for (const bool manual : { true, false })
        for (const double from : { 0.0, 28.573673 })
        {
            SelectionTimeline t;
            if (manual) t.capture.arm();
            AuditionPreview host;
            const auto listen = [&] (juce::int64 length)
            {
                host.listen (2, from, length, [&] { t.prepare(); },
                             [&] (juce::AudioBuffer<float>& b) { t.advance (b, 2, &host, host.rate, false, TimeBase::automatic, [] (const char*) {}, [] {}); });
            };
            const juce::int64 length = 642427;                 // 14,567 s, comme dans le journal
            listen (length);
            check (t.capture.getState() == CaptureState::recording && t.capture.getView().totalSamples == length, "Audition : toute la selection est capturee");
            host.silence();
            t.closeCaptureIfSilentHost();
            check (t.capture.getState() == CaptureState::idle && std::abs (t.getDuration() - (double) length / host.rate) < 1e-9
                       && std::abs (t.capture.getHostStart() - from) < 1e-6, "  terminee d'elle-meme a la fin de la lecture, duree et position exactes");
            listen (length / 2);
            check (std::abs (t.getPlayPhase() - 0.5f) < 0.01f && t.capture.getView().totalSamples == length, "  lecture suivante : la position avance, capture conservee");
        }
    {   // fenetre fermee : c'est la lecture suivante qui termine la capture
        SelectionTimeline t; t.capture.arm(); AuditionPreview host;
        for (int k = 0; k < 2; ++k)
        {
            host.listen (2, 0.0, 88200, [&] { t.prepare(); },
                         [&] (juce::AudioBuffer<float>& b) { t.advance (b, 2, &host, host.rate, false, TimeBase::automatic, [] (const char*) {}, [] {}); });
            host.silence();
        }
        check (t.capture.getState() == CaptureState::idle && std::abs (t.getDuration() - 2.0) < 1e-9, "fenetre fermee : capture terminee a la lecture suivante");
    }
    {   // une session enregistree avec une capture vide repart armee
        juce::ValueTree bad ("CAPTURE");
        juce::MemoryBlock mb (8, true);
        for (auto [k, v] : std::initializer_list<std::pair<const char*, juce::var>> { { "channels", 2 }, { "bins", 1 }, { "binSize", 64 }, { "total", 7 }, { "sampleRate", 44100.0 }, { "data", mb.toBase64Encoding() } })
            bad.setProperty (k, v, nullptr);
        SelectionCapture c; c.fromTree (bad);
        check (c.getView().bins == 0 && c.isAutoArmed(), "capture vide d'une ancienne session ignoree, capture armee");
    }

    // Son garde sur le disque
    {
        const auto fill = [] (AudioStore& s, juce::int64 id, float v)
        {
            s.service (3, 48000.0, true);
            s.begin (48000.0, id);
            juce::AudioBuffer<float> b (3, 1000);
            for (int k = 0; k < 40; ++k)
            {
                for (int c = 0; c < 3; ++c) for (int i = 0; i < 1000; ++i) b.setSample (c, i, v + (float) c + 1.0e-5f * (float) (k * 1000 + i));
                s.write (b, 3);
            }
        };
        AudioStore a, b; fill (a, 77, 0.25f);
        const auto snap = a.snapshot();
        AudioStore::Snapshot back;
        const bool ok = AudioCache::save (snap, [&] { return a.isStill (snap); }) && AudioCache::load (77, back);
        b.install (std::move (back));
        juce::AudioBuffer<float> x (3, 5000), y (3, 5000);
        a.read (x, 3, 30000); b.read (y, 3, 30000);
        bool same = ok && b.matches (77, 40000, 3, 48000.0) && ! b.matches (78, 40000, 3, 48000.0);
        for (int c = 0; c < 3; ++c) for (int i = 0; i < 5000; ++i) same = same && x.getSample (c, i) == y.getSample (c, i);
        check (same && x.getSample (2, 0) > 2.0f, "son de la capture garde sur le disque et relu a l'identique");

        fill (a, 79, 0.5f);
        AudioStore::Snapshot none;
        check (! AudioCache::save (snap, [&] { return a.isStill (snap); }) && ! AudioCache::load (79, none), "nouvelle capture pendant l'ecriture : ancien son abandonne");
        AudioCache::fileFor (80).replaceWithText ("abime");
        check (! AudioCache::load (80, none) && ! AudioCache::load (81, none), "fichier abime ou absent : ignore");

        const auto other = AudioCache::folder().getChildFile ("a-garder.txt"); other.replaceWithText ("x");
        other.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (90));
        AudioCache::fileFor (77).setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (31));
        const auto s79 = a.snapshot(); AudioCache::save (s79, [] { return true; });
        check (! AudioCache::fileFor (77).exists() && AudioCache::fileFor (79).existsAsFile() && other.existsAsFile(), "fichiers de plus de 30 jours effaces, et eux seuls");
    }

    std::printf (fails ? "\n%d ECHEC(S)\n" : "\nTOUS LES TESTS PASSENT\n", fails);
    return fails;
}
