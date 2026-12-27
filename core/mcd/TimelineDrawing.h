#pragma once

#include "SelectionCapture.h"
#include "Style.h"

namespace mcd
{
    // Regle graduee en temps
    inline void drawRuler (juce::Graphics& g, juce::Rectangle<float> r, double duration)
    {
        g.setColour (style::panel);
        g.fillRect (r);
        if (duration <= 0.0 || r.getWidth() < 10.0f)
            return;

        double step = 3600.0;
        for (double s : { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0 })
            if (s / duration * r.getWidth() >= 70.0) { step = s; break; }

        g.setFont (juce::FontOptions (10.5f));
        for (double s = 0.0; s <= duration + 1.0e-9; s += step)
        {
            const float x = r.getX() + (float) (s / duration) * r.getWidth();
            g.setColour (style::text.withAlpha (0.35f));
            g.drawVerticalLine (juce::roundToInt (x), r.getBottom() - 6.0f, r.getBottom());
            g.setColour (style::text.withAlpha (0.6f));
            g.drawText (style::timeText (s), juce::Rectangle<float> (x + 3.0f, r.getY(), 70.0f, r.getHeight() - 4.0f), juce::Justification::centredLeft);
        }
    }

    // Forme d'onde d'un canal, ou de tous (ch < 0), sur la duree affichee
    inline void drawWaveform (juce::Graphics& g, juce::Rectangle<float> r, const SelectionCapture& capture, double duration, int ch, juce::Colour colour, float gain = 1.0f)
    {
        const auto v = capture.getView();
        const double frames = duration * v.sampleRate;
        if (v.bins <= 0 || v.channels <= ch || frames <= 0.0)
            return;
        const int c0 = juce::jmax (0, ch), c1 = ch < 0 ? v.channels : ch + 1, width = (int) r.getWidth();
        const float mid = r.getCentreY(), half = r.getHeight() * 0.5f;
        g.setColour (colour);
        for (int px = 0; px < width; ++px)
        {
            const int b0 = (int) ((double) px / width * frames / (double) v.binSize);
            if (b0 >= v.bins)
                break;
            const int b1 = juce::jlimit (b0 + 1, v.bins, (int) std::ceil ((double) (px + 1) / width * frames / (double) v.binSize));
            float lo = 0.0f, hi = 0.0f;
            for (int c = c0; c < c1; ++c)
                for (int b = b0; b < b1; ++b)
                {
                    lo = juce::jmin (lo, capture.binMin (c, b));
                    hi = juce::jmax (hi, capture.binMax (c, b));
                }
            hi = juce::jmin (1.0f, hi * gain);
            lo = juce::jmax (-1.0f, lo * gain);
            g.fillRect (r.getX() + (float) px, mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half));
        }
    }
}
