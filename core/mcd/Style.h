#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Bpf.h"

// Constantes d'affichage communes a toute la collection : c'est ici qu'on change l'allure de la suite.
namespace mcd::style
{
    const juce::Colour background { 0xff15181d };
    const juce::Colour panel      { 0xff1d2128 };
    const juce::Colour grid       { 0xff2c323b };
    const juce::Colour channel    { 0xff3fd0a0 };   // vert : ce qui concerne un canal
    const juce::Colour global     { 0xffffa63f };   // orange : ce qui concerne tous les canaux
    const juce::Colour wave       { 0xff6fa8dc };   // bleu : signal traite
    const juce::Colour alert      { 0xffff4a4a };   // rouge : ecretage, enregistrement
    const juce::Colour text       { 0xffd8dde4 };

    constexpr int margin = 10, gap = 6, rowHeight = 30, headerHeight = 46, meterWidth = 290;

    inline float toDb (float gain) { return gain > 0.0f ? juce::Decibels::gainToDecibels (gain, -150.0f) : silentDb; }

    inline juce::String dbText (float db, bool withUnit = true)
    {
        if (db <= silentDb + 1.0f)
            return T ("-∞") + (withUnit ? " dB" : "");
        if (std::abs (db) < 0.05f)
            db = 0.0f;                  // jamais "-0.0"
        return (db > 0.0f ? "+" : "") + juce::String (db, 1) + (withUnit ? " dB" : "");
    }

    inline juce::String timeText (double s)
    {
        if (s >= 60.0)
            return juce::String ((int) (s / 60.0)) + ":" + juce::String (std::fmod (s, 60.0), 2).paddedLeft ('0', 5);
        return juce::String (s, s < 10.0 ? 3 : 2) + " s";
    }

    struct LookAndFeel : juce::LookAndFeel_V4
    {
        LookAndFeel() : juce::LookAndFeel_V4 (getMidnightColourScheme())
        {
            setColour (juce::ResizableWindow::backgroundColourId, background);
            setColour (juce::TextButton::buttonColourId, panel.brighter (0.12f));
            setColour (juce::TextButton::buttonOnColourId, channel.withAlpha (0.55f));
            setColour (juce::Slider::trackColourId, channel.withAlpha (0.7f));
        }
    };

    // Deux boutons exclusifs : Statique | Dynamique, Global | Canaux. L'editeur allume lui-meme le bon
    // (setSwitch) : un groupe radio JUCE previendrait aussi du bouton qui s'eteint, avant celui qui s'allume.
    inline void setSwitch (juce::TextButton& a, juce::TextButton& b, bool second)
    {
        a.setToggleState (! second, juce::dontSendNotification);
        b.setToggleState (second, juce::dontSendNotification);
    }

    inline void makeSwitch (juce::TextButton& a, juce::TextButton& b, juce::Colour on)
    {
        for (auto* x : { &a, &b })
        {
            x->setColour (juce::TextButton::buttonOnColourId, on.withAlpha (0.55f));
        }
        a.setConnectedEdges (juce::Button::ConnectedOnRight);
        b.setConnectedEdges (juce::Button::ConnectedOnLeft);
    }
}
