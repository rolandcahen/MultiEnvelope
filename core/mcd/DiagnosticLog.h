#pragma once

#include "SelectionTimeline.h"
#include <vector>

namespace mcd
{
    // Journal de ce que l'hote transmet (position, transport, boucle...) et des departs detectes.
    // Le thread audio ecrit dans un anneau sans verrou ; le thread message le vide dans un fichier.
    class DiagnosticLog : private juce::Timer
    {
    public:
        enum Kind { block = 0, prepare, reset, start, captureEnd, create, state };

        struct Event
        {
            Kind kind = block;
            HostClock::Block host;
            juce::int64 position = 0;
            int numSamples = 0;
            CaptureState capture = CaptureState::idle;
            float phase = 0.0f, outPeak = 0.0f;
            char reason[12] {};
            char info[220] {};
        };

        explicit DiagnosticLog (const juce::String& pluginName);
        ~DiagnosticLog() override;

        // Le reglage est partage par toutes les instances et survit a la fermeture de l'hote
        bool wasLeftEnabled() const { return marker().existsAsFile(); }
        void setEnabled (bool, const juce::String& header);
        bool isEnabled() const noexcept { return on.load (std::memory_order_relaxed); }
        juce::File getFile() const;
        void flush();

        void push (const Event&) noexcept;                       // thread audio
        void push (Kind, const char* reason, const SelectionTimeline&, const char* info = nullptr) noexcept;

    private:
        juce::File marker() const { return getFile().getSiblingFile ("diagnostic-on"); }
        void timerCallback() override { flush(); }

        static constexpr juce::uint32 capacity = 4096;
        juce::String name;
        int instance = 0;
        std::vector<Event> ring;                                 // alloue seulement si le journal est actif
        std::atomic<juce::uint32> written { 0 }, read { 0 };
        std::atomic<bool> on { false };
    };
}
