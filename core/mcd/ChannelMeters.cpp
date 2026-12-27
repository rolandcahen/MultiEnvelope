#include "ChannelMeters.h"

namespace mcd
{
float ChannelMeters::rowHeight() const
{
    return juce::jlimit (3.0f, 26.0f, ((float) getHeight() - titleHeight) / (float) numChannels());
}

void ChannelMeters::refresh()
{
    for (size_t c = 0; c < (size_t) maxChannels; ++c)
    {
        inLevels[c]  = juce::jmax (store.in[c].exchange (0.0f),  inLevels[c]  * 0.85f);
        outLevels[c] = juce::jmax (store.out[c].exchange (0.0f), outLevels[c] * 0.85f);
    }
    repaint();
}

void ChannelMeters::paint (juce::Graphics& g)
{
    using namespace style;
    g.fillAll (panel);
    const int n = numChannels();
    const float h = rowHeight(), w = (float) getWidth();

    const float xName = 6.0f, xIn = 40.0f, wIn = 44.0f, xOut = 90.0f, wOut = juce::jmax (40.0f, w - 90.0f - 118.0f);
    const float xLed = xOut + wOut + 6.0f, xHold = xLed + 18.0f, xPred = xHold + 46.0f;

    const auto title = [&] (const juce::String& s, float x, float width)
    { g.drawText (s, juce::Rectangle<float> (x, 4.0f, width, 14.0f), juce::Justification::centredLeft); };
    g.setColour (text.withAlpha (0.55f));
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    title (T ("ENTRÉE"), xIn, wIn);
    title ("SORTIE", xOut, wOut);
    title ("CLIP", xLed - 6.0f, 30.0f);
    title (T ("CRÊTE"), xHold, 44.0f);
    if (predicted != nullptr)
        title (T ("PRÉVU"), xPred, 44.0f);
    g.setFont (juce::FontOptions (9.0f));
    g.setColour (text.withAlpha (0.35f));
    g.drawText (T ("clic : effacer les voyants"), juce::Rectangle<float> (6.0f, 18.0f, w - 12.0f, 12.0f), juce::Justification::centredLeft);

    const auto bar = [&] (juce::Rectangle<float> r, float level)
    {
        g.setColour (background);
        g.fillRect (r);
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        g.setColour (level > 1.0f ? alert : (db > -6.0f ? global : channel));
        g.fillRect (r.withWidth (r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)));
    };

    // Beaucoup de canaux : les lignes deviennent trop fines pour du texte, on n'ecrit qu'une ligne sur k
    const int every = juce::jmax (1, (int) std::ceil (11.0f / h));
    const float fontH = juce::jlimit (9.0f, 11.0f, h * 0.6f), textH = juce::jmax (h, 11.0f);

    for (int c = 0; c < n; ++c)
    {
        const float y = titleHeight + h * (float) c;
        const float pad = h > 8.0f ? h * 0.25f : 0.5f;
        bar ({ xIn, y + pad, wIn, h - 2.0f * pad }, inLevels[(size_t) c]);
        bar ({ xOut, y + pad, wOut, h - 2.0f * pad }, outLevels[(size_t) c]);

        const float hold = store.hold[(size_t) c].load();
        const bool clip = hold > 1.0f;
        const float d = juce::jmin (10.0f, h * 0.8f);
        g.setColour (clip ? alert : alert.withAlpha (0.15f));
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ xLed + 4.0f, y + h * 0.5f }));

        if (c % every != 0)
            continue;
        const auto label = [&] (const juce::String& s, float x, float width)
        { g.drawText (s, juce::Rectangle<float> (x, y + (h - textH) * 0.5f, width, textH), juce::Justification::centredLeft); };

        g.setFont (juce::FontOptions (fontH));
        g.setColour (text);
        label (channelName (proc, c), xName, xIn - xName - 2.0f);
        g.setColour (clip ? alert : text.withAlpha (0.7f));
        label (hold > 0.0f ? dbText (toDb (hold), false) : juce::String ("-"), xHold, 44.0f);
        if (predicted != nullptr)
        {
            const float pk = (*predicted)[(size_t) c];
            g.setColour (pk > 1.0f ? alert : text.withAlpha (0.7f));
            label (pk < 0.0f ? juce::String ("-") : dbText (toDb (pk), false), xPred, 50.0f);
        }
    }
}

void ChannelMeters::mouseDown (const juce::MouseEvent& e)
{
    const int c = (int) ((e.position.y - titleHeight) / rowHeight());
    if (e.position.y < titleHeight || c >= numChannels())
        store.resetAllHolds();
    else
        store.resetHold (c);
    repaint();
}
}
