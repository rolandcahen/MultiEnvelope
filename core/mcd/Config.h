#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace mcd
{
    // Limite commune a toute la collection. Chaque hote peut en accepter moins.
    constexpr int maxChannels = 64;

    inline juce::String T (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    // Gain lineaire d'un parametre en dB. L'arrondi des parametres donne parfois 0.0000009 dB au lieu
    // de 0 : on renvoie alors exactement 1 pour que le signal reste intact au bit pres.
    inline float gainFromDb (float db, float mutedAt = -100.0f) noexcept
    {
        return std::abs (db) < 1.0e-3f ? 1.0f : juce::Decibels::decibelsToGain (db, mutedAt);
    }

    // "3 C" pour un format nomme, "3" pour un format discret
    inline juce::String channelName (const juce::AudioProcessor& p, int ch)
    {
        juce::String s (ch + 1);
        if (auto* bus = p.getBus (true, 0))
        {
            const auto layout = bus->getCurrentLayout();
            if (! layout.isDiscreteLayout() && ch < layout.size())
            {
                const auto abbr = juce::AudioChannelSet::getAbbreviatedChannelTypeName (layout.getTypeOfChannel (ch));
                if (abbr.isNotEmpty())
                    s << " " << abbr;
            }
        }
        return s;
    }

    // Dossier de presets d'un plug-in : ~/Documents/<nom> Presets
    inline juce::File presetFolder (const juce::String& pluginName)
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (pluginName + " Presets");
    }
}
