#pragma once

#include "Config.h"
#include <array>
#include <atomic>
#include <vector>

namespace mcd
{
    enum class CaptureState { idle = 0, armed = 1, recording = 2 };

    // Apercu de la selection (forme d'onde min/max de chaque canal), duree exacte et position dans la session.
    // Un plug-in ne voit pas la selection de l'hote : on l'obtient en l'ecoutant une fois.
    class SelectionCapture
    {
    public:
        static constexpr int maxBins = 4096;       // resolution de l'apercu, par canal
        static constexpr double minSeconds = 0.02;  // en deca, ce n'est pas une selection

        SelectionCapture();

        struct View
        {
            int channels = 0, bins = 0;
            juce::int64 binSize = 1, totalSamples = 0;
            double sampleRate = 0.0;
            double seconds() const noexcept { return sampleRate > 0.0 ? (double) totalSamples / sampleRate : 0.0; }
        };

        // --- Thread message -------------------------------------------------
        CaptureState getState() const noexcept { return (CaptureState) state.load(); }
        bool isAutoArmed() const noexcept      { return autoArmed.load() && getState() == CaptureState::armed; }
        void arm();
        void autoArm();                        // comme a l'ouverture, si rien n'est deja capture ou en cours
        void cancelAutoArm();                  // le premier trace annule l'armement automatique
        void disarm();
        void clear();

        View  getView() const noexcept;
        float binMin (int ch, int bin) const noexcept { return mins[index (ch, bin)].load (std::memory_order_relaxed); }
        float binMax (int ch, int bin) const noexcept { return maxs[index (ch, bin)].load (std::memory_order_relaxed); }

        // Position de la selection dans la session (secondes), si l'hote l'a donnee
        bool   hasHostStart() const noexcept { return hostStartKnown.load(); }
        double getHostStart() const noexcept { return hostStart.load(); }

        // Distingue chaque capture ; relie l'apercu enregistre dans la session au son garde sur le disque. 0 = aucune
        juce::int64 getId() const noexcept { return id.load(); }

        juce::ValueTree toTree() const;
        void fromTree (const juce::ValueTree&);

        // --- Thread audio ------------------------------------------------------
        void begin (int numChannels, double sampleRate, bool hostTimeKnown, double hostSeconds) noexcept;
        void write (const juce::AudioBuffer<float>&, int numChannels, int numSamples) noexcept;
        void correctHostStart (double hostSeconds) noexcept { hostStart = hostSeconds; hostStartKnown = true; }
        bool finish() noexcept;                // true si quelque chose a ete capture
        bool wasAutoStarted() const noexcept { return autoStarted; }
        void discardAndRearm (bool automatic) noexcept;       // extrait sans valeur : attend la prochaine ecoute

    private:
        static size_t index (int ch, int bin) noexcept { return (size_t) (ch * maxBins + bin); }
        void halveResolution (int numChannels) noexcept;

        std::atomic<int> state { (int) CaptureState::armed };      // armee d'office : la premiere ecoute suffit
        std::atomic<bool> autoArmed { true };

        std::vector<std::atomic<float>> mins, maxs;
        std::atomic<int> channels { 0 }, bins { 0 };
        std::atomic<juce::int64> binSize { 64 }, total { 0 };
        std::atomic<double> rate { 0.0 }, hostStart { 0.0 };
        std::atomic<bool> hostStartKnown { false };
        std::atomic<juce::int64> id { 0 };

        std::array<float, maxChannels> accMin {}, accMax {};
        juce::int64 accCount = 0;
        bool autoStarted = false;
    };
}
