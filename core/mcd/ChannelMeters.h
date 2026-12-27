#pragma once

#include "Style.h"
#include <array>

namespace mcd
{
    // Mesures partagees entre le thread audio et l'editeur
    struct LevelStore
    {
        std::array<std::atomic<float>, maxChannels> in {}, out {}, hold {};

        static void raise (std::atomic<float>& a, float v) noexcept
        {
            if (v > a.load (std::memory_order_relaxed)) a.store (v, std::memory_order_relaxed);
        }
        void input (int ch, float peak) noexcept  { raise (in[(size_t) ch], peak); }
        void output (int ch, float peak) noexcept { raise (out[(size_t) ch], peak); raise (hold[(size_t) ch], peak); }
        bool clipped (int ch) const noexcept      { return hold[(size_t) ch].load() > 1.0f; }
        void resetHold (int ch) noexcept          { if (juce::isPositiveAndBelow (ch, maxChannels)) hold[(size_t) ch] = 0.0f; }
        void resetAllHolds() noexcept             { for (auto& h : hold) h = 0.0f; }
    };

    // Vumetres entree / sortie par canal, voyant de clip, crete maintenue et crete prevue
    class ChannelMeters : public juce::Component
    {
    public:
        ChannelMeters (juce::AudioProcessor& p, LevelStore& l) : proc (p), store (l) {}

        void refresh();                                  // a appeler regulierement par l'editeur
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;

        std::array<float, maxChannels> inLevels {}, outLevels {};
        const std::array<float, maxChannels>* predicted = nullptr;   // gain lineaire, -1 si inconnue

    private:
        int numChannels() const { return juce::jlimit (1, maxChannels, proc.getTotalNumInputChannels()); }
        float rowHeight() const;

        juce::AudioProcessor& proc;
        LevelStore& store;
        static constexpr float titleHeight = 34.0f;
    };
}
