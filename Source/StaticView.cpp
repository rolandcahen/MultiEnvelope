#include "StaticView.h"

using namespace me;
using namespace mcd::style;

juce::RangedAudioParameter& StaticView::param (int c) const
{
    return *proc.apvts.getParameter (c == 0 ? juce::String (ParamID::outGain) : ParamID::channelGain (c - 1));
}

float StaticView::valueDb (int c) const
{
    auto& p = param (c);
    return p.convertFrom0to1 (p.getValue());
}

void StaticView::setDb (int c, float db)
{
    auto& p = param (c);
    p.setValueNotifyingHost (p.convertTo0to1 (p.getNormalisableRange().snapToLegalValue (db)));
}

juce::Rectangle<float> StaticView::column (int c) const
{
    auto r = getLocalBounds().toFloat().withTrimmedBottom (infoH);
    auto global = r.removeFromLeft (globalW);
    if (c == 0)
        return global.reduced (2.0f, 0.0f);
    r.removeFromLeft (8.0f);
    const float w = juce::jmin (70.0f, r.getWidth() / (float) (numColumns() - 1));
    return { r.getX() + w * (float) (c - 1), r.getY(), w, r.getHeight() };
}

juce::Rectangle<float> StaticView::track (int c) const
{
    const auto r = column (c).withTrimmedTop (nameH + valueH).withTrimmedBottom (8.0f);
    return r.withSizeKeepingCentre (juce::jmin (30.0f, r.getWidth() * 0.72f), r.getHeight());
}

int StaticView::columnAt (juce::Point<float> p) const
{
    for (int c = 0; c < numColumns(); ++c)
        if (column (c).contains (p))
            return c;
    return -1;
}

std::vector<int> StaticView::group (int c) const
{
    std::vector<int> out { c };
    if (c > 0 && ! alone)
        for (int ch : proc.groupOf (c - 1))
            if (ch + 1 != c) out.push_back (ch + 1);
    return out;
}

bool StaticView::onName (juce::Point<float> p, int c) const
{
    return c > 0 && p.y < column (c).getY() + nameH;
}

void StaticView::paint (juce::Graphics& g)
{
    g.fillAll (background);
    const int n = numColumns();
    const float w = column (juce::jmin (1, n - 1)).getWidth();
    const int every = juce::jmax (1, (int) std::ceil (30.0f / w));

    const auto together = dragging >= 0 || hover >= 0 ? group (dragging >= 0 ? dragging : hover) : std::vector<int>();
    for (int c = 0; c < n; ++c)
    {
        const auto col = c == 0 ? style::global : style::channel;
        const auto t = track (c);
        const auto& range = param (c).getNormalisableRange();
        const auto toY = [&] (float db) { return t.getBottom() - t.getHeight() * (db - range.start) / (range.end - range.start); };
        const float db = valueDb (c);
        const bool active = std::find (together.begin(), together.end(), c) != together.end();

        g.setColour (style::panel.brighter (active ? 0.1f : 0.0f));
        g.fillRect (column (c).reduced (1.0f, 0.0f));
        if (c > 0 && proc.isChosen (c - 1))
        {
            g.setColour (style::channel.withAlpha (0.35f));
            g.fillRect (column (c).reduced (1.0f, 0.0f).withHeight (nameH));
        }
        g.setColour (background);
        g.fillRect (t);

        // Niveau de sortie du canal, sur la même échelle que le fader
        if (c > 0 && outLevels != nullptr)
        {
            const float level = (*outLevels)[(size_t) c - 1];
            const float ldb = juce::jlimit (range.start, range.end, toDb (level));
            g.setColour ((level > 1.0f ? alert : wave).withAlpha (0.45f));
            g.fillRect (t.withTop (toY (ldb)));
        }

        g.setColour (style::text.withAlpha (0.35f));
        g.fillRect (t.getX(), toY (0.0f), t.getWidth(), 1.0f);

        // Écart à 0 dB, puis curseur
        const float y = toY (db), y0 = toY (0.0f);
        g.setColour (col.withAlpha (0.3f));
        g.fillRect (t.withTop (juce::jmin (y, y0)).withBottom (juce::jmax (y, y0)));
        g.setColour (active ? juce::Colours::white : col);
        g.fillRoundedRectangle (juce::Rectangle<float> (t.getWidth() + 4.0f, 5.0f).withCentre ({ t.getCentreX(), y }), 2.0f);
    }

    // Textes en second : avec beaucoup de canaux ils débordent sur les colonnes voisines
    for (int c = 0; c < n; ++c)
    {
        if (c > 0 && (c - 1) % every != 0)
            continue;
        const float db = valueDb (c);
        auto head = column (c);
        head = head.withSizeKeepingCentre (juce::jmax (30.0f, head.getWidth()), head.getHeight());
        g.setColour (style::text);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (c == 0 ? T ("Global") : channelName (proc, c - 1), head.removeFromTop (nameH), juce::Justification::centred);
        g.setColour (style::text.withAlpha (0.7f));
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (c > 0 && db <= channelGainMin ? T ("muet") : dbText (db, false), head.removeFromTop (valueH), juce::Justification::centred);
    }

    juce::String info;
    if (hover >= 0)
        info << (hover == 0 ? T ("Global (volume de sortie)") : T ("Canal ") + channelName (proc, hover - 1)) << "   "
             << (hover > 0 && onName (hoverPos, hover) ? T ("Clic : choisir ce canal (Cmd : plusieurs, Maj : une suite)   ") : juce::String())
             << (together.size() > 1 ? "+ " + juce::String (together.size() - 1) + (together.size() > 2 ? T (" canaux choisis   ") : T (" canal choisi   ")) : juce::String())
             << (hover > 0 && valueDb (hover) <= channelGainMin ? T ("muet") : dbText (valueDb (hover)));
    else
        info = T ("Glisser : régler (Maj = fin) · Double-clic : 0 dB · Clic sur un nom : choisir (Cmd : plusieurs, Maj : une suite), Option : un seul du groupe. Ces volumes restent actifs en mode dynamique.");
    g.setColour (style::text.withAlpha (0.7f));
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (info, getLocalBounds().toFloat().removeFromBottom (infoH), juce::Justification::centredLeft);
}

void StaticView::mouseDown (const juce::MouseEvent& e)
{
    held.clear();
    alone = e.mods.isAltDown();
    dragging = columnAt (e.position);
    if (dragging < 0)
        return;
    if (onName (e.position, dragging))
    {
        proc.chooseByClick (dragging - 1, e.mods, false);
        dragging = -1;
        repaint();
        return;
    }
    for (int c : group (dragging))
    {
        held.push_back ({ c, valueDb (c) });
        param (c).beginChangeGesture();
    }
}

void StaticView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const auto& range = param (dragging).getNormalisableRange();
    const float start = held.front().startDb;
    const float perPixel = (range.end - range.start) / juce::jmax (1.0f, track (dragging).getHeight());
    float db = start - (float) e.getDistanceFromDragStartY() * perPixel * (e.mods.isShiftDown() ? 0.15f : 1.0f);
    db = juce::jlimit (range.start, range.end, std::abs (db) < 0.4f && ! e.mods.isShiftDown() ? 0.0f : db);
    setDb (dragging, db);
    for (size_t i = 1; i < held.size(); ++i)      // les autres canaux choisis gardent leur écart
        setDb (held[i].column, juce::jmax (range.start, followDb (start, db, held[i].startDb, range.start, range.end, true)));
    repaint();
}

void StaticView::mouseUp (const juce::MouseEvent&)
{
    for (const auto& h : held)
        param (h.column).endChangeGesture();
    held.clear();
    dragging = -1;
    repaint();
}

void StaticView::mouseMove (const juce::MouseEvent& e) { alone = e.mods.isAltDown(); hoverPos = e.position; hover = columnAt (e.position); repaint(); }
void StaticView::mouseExit (const juce::MouseEvent&)   { hover = -1; repaint(); }

// Arrive après mouseUp : le geste du clic est déjà refermé
void StaticView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int clicked = columnAt (e.position);
    if (clicked < 0 || onName (e.position, clicked))
        return;
    alone = e.mods.isAltDown();
    for (int c : group (clicked))
    {
        param (c).beginChangeGesture();
        setDb (c, 0.0f);
        param (c).endChangeGesture();
    }
}

void StaticView::resetAll()
{
    for (int c = 1; c <= maxChannels; ++c)
    {
        if (valueDb (c) == 0.0f)
            continue;
        param (c).beginChangeGesture();
        setDb (c, 0.0f);
        param (c).endChangeGesture();
    }
}
