#include "PluginEditor.h"

using namespace me;

namespace
{
    juce::String T (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    const juce::Colour bg       { 0xff15181d };
    const juce::Colour panel    { 0xff1d2128 };
    const juce::Colour gridLine { 0xff2c323b };
    const juce::Colour accent   { 0xff3fd0a0 };   // enveloppes de canal
    const juce::Colour hot      { 0xffffa63f };   // enveloppe globale
    const juce::Colour waveCol  { 0xff6fa8dc };
    const juce::Colour clipCol  { 0xffff4a4a };
    const juce::Colour textCol  { 0xffd8dde4 };

    float toDb (float g) { return g > 0.0f ? juce::Decibels::gainToDecibels (g, -150.0f) : silentDb; }

    juce::String dbString (float db, bool withUnit = true)
    {
        if (db <= silentDb + 1.0f) return T ("-\xe2\x88\x9e") + (withUnit ? " dB" : "");
        return (db > 0.05f ? "+" : "") + juce::String (db, 1) + (withUnit ? " dB" : "");
    }

    juce::String timeString (double s)
    {
        if (s >= 60.0)
            return juce::String ((int) (s / 60.0)) + ":" + juce::String (std::fmod (s, 60.0), 2).paddedLeft ('0', 5);
        return juce::String (s, s < 10.0 ? 3 : 2) + " s";
    }

    me::Bpf clipboardEnv;
    bool clipboardValid = false;
}

//==============================================================================
EnvelopeView::EnvelopeView (MultiEnvelopeProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    predictedPeak.fill (-1.0f);
}

int EnvelopeView::numChannels() const
{
    return juce::jlimit (1, maxChannels, proc.getTotalNumInputChannels());
}

void EnvelopeView::setPerChannel (bool b)
{
    perChannel = b;
    hoverEnv = hoverPoint = -1;
    repaint();
}

juce::String EnvelopeView::envName (int env) const
{
    return env == 0 ? T ("Globale") : T ("Canal ") + proc.getChannelName (env - 1);
}

std::vector<EnvelopeView::Lane> EnvelopeView::lanes() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (rulerH);
    r.removeFromBottom (infoH);

    std::vector<Lane> out;
    if (! perChannel)
    {
        out.push_back ({ 0, r.withWidth (headerW), r.withTrimmedLeft (headerW) });
        return out;
    }

    const int count = numChannels() + 1;
    const float h = r.getHeight() / (float) count;
    for (int i = 0; i < count; ++i)
    {
        auto row = juce::Rectangle<float> (r.getX(), r.getY() + h * (float) i, r.getWidth(), h).reduced (0.0f, 1.0f);
        out.push_back ({ i, row.withWidth (headerW), row.withTrimmedLeft (headerW) });
    }
    return out;
}

int EnvelopeView::laneAt (juce::Point<float> p) const
{
    const auto ls = lanes();
    for (size_t i = 0; i < ls.size(); ++i)
        if (ls[i].header.getUnion (ls[i].area).contains (p))
            return (int) i;
    return -1;
}

float EnvelopeView::dbToY (float db, const juce::Rectangle<float>& r) const noexcept
{
    const float lo = proc.rangeMin(), hi = proc.rangeMax();
    const auto inner = r.reduced (0.0f, 5.0f);
    const float v = db <= lo ? 0.0f : juce::jlimit (0.0f, 1.0f, (db - lo) / (hi - lo));
    return inner.getBottom() - v * inner.getHeight();
}

float EnvelopeView::yToDb (float y, const juce::Rectangle<float>& r) const noexcept
{
    const float lo = proc.rangeMin(), hi = proc.rangeMax();
    const auto inner = r.reduced (0.0f, 5.0f);
    const float v = (inner.getBottom() - y) / juce::jmax (1.0f, inner.getHeight());
    if (v <= 0.004f)
        return silentDb;
    return juce::jlimit (lo + 0.1f, hi, std::round ((lo + v * (hi - lo)) * 10.0f) / 10.0f);
}

float EnvelopeView::xToT (float x, const juce::Rectangle<float>& r) const noexcept
{
    return juce::jlimit (0.0f, 1.0f, (x - r.getX()) / juce::jmax (1.0f, r.getWidth()));
}

float EnvelopeView::tToX (float t, const juce::Rectangle<float>& r) const noexcept
{
    return r.getX() + t * r.getWidth();
}

float EnvelopeView::envGain (int env, float t, int& cursor) const noexcept
{
    return proc.getEnvelopes().env[(size_t) env].gainAt (t, cursor, proc.rangeMin(), proc.rangeMax(),
                                                         proc.floorIsSilence(), proc.curve());
}

float EnvelopeView::processedGain (int ch, float t) const noexcept
{
    float g = proc.inGainLinear() * proc.outGainLinear();
    if (proc.apvts.getRawParameterValue (ParamID::envOn)->load() > 0.5f)
    {
        int c0 = -1, c1 = -1;
        g *= envGain (0, t, c0);
        if (ch >= 0)
            g *= envGain (ch + 1, t, c1);
    }
    return g;
}

int EnvelopeView::hitPoint (const Lane& lane, juce::Point<float> p) const
{
    const auto& b = proc.getEnvelopes().env[(size_t) lane.env];
    int best = -1;
    float bestD = 8.0f;
    for (int i = 0; i < b.n; ++i)
    {
        const auto& pt = b.pts[(size_t) i];
        const float d = p.getDistanceFrom ({ tToX (pt.t, lane.area), dbToY (pt.db, lane.area) });
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

//==============================================================================
void EnvelopeView::updatePrediction()
{
    predictedPeak.fill (-1.0f);
    const auto w = proc.getWaveView();
    const double frames = proc.getDurationSeconds() * w.sampleRate;
    if (w.bins <= 0 || w.channels <= 0 || frames <= 0.0)
        return;

    const int nCh = juce::jmin (w.channels, numChannels());
    for (int c = 0; c < nCh; ++c)
    {
        float peak = 0.0f;
        for (int b = 0; b < w.bins; ++b)
        {
            const float amp = juce::jmax (std::abs (proc.binMin (c, b)), std::abs (proc.binMax (c, b)));
            if (amp <= 0.0f)
                continue;
            const float tA = (float) ((double) b * (double) w.binSize / frames);
            const float tB = (float) ((double) (b + 1) * (double) w.binSize / frames);
            peak = juce::jmax (peak, amp * juce::jmax (processedGain (c, tA), processedGain (c, tB)));
        }
        predictedPeak[(size_t) c] = peak;
    }
}

//==============================================================================
void EnvelopeView::drawRuler (juce::Graphics& g, juce::Rectangle<float> r)
{
    const double dur = proc.getDurationSeconds();
    g.setColour (panel);
    g.fillRect (r);
    if (dur <= 0.0 || r.getWidth() < 10.0f)
        return;

    const double steps[] = { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600 };
    double step = steps[std::size (steps) - 1];
    for (auto s : steps)
        if (s / dur * r.getWidth() >= 70.0) { step = s; break; }

    g.setFont (juce::FontOptions (10.5f));
    for (double s = 0.0; s <= dur + 1.0e-9; s += step)
    {
        const float x = r.getX() + (float) (s / dur) * r.getWidth();
        g.setColour (textCol.withAlpha (0.35f));
        g.drawVerticalLine (juce::roundToInt (x), r.getBottom() - 6.0f, r.getBottom());
        g.setColour (textCol.withAlpha (0.6f));
        g.drawText (timeString (s), juce::Rectangle<float> (x + 3.0f, r.getY(), 70.0f, r.getHeight() - 4.0f), juce::Justification::centredLeft);
    }
}

void EnvelopeView::drawWave (juce::Graphics& g, juce::Rectangle<float> r, int ch, bool maxOfAll)
{
    const auto w = proc.getWaveView();
    const double frames = proc.getDurationSeconds() * w.sampleRate;
    if (w.bins <= 0 || w.channels <= 0 || frames <= 0.0 || r.getHeight() < 3.0f)
        return;
    if (! maxOfAll && ch >= w.channels)
        return;

    const float mid = r.getCentreY();
    const float half = r.getHeight() * 0.5f;
    const int width = (int) r.getWidth();
    const int c0 = maxOfAll ? 0 : ch;
    const int c1 = maxOfAll ? juce::jmin (w.channels, numChannels()) : ch + 1;

    g.setColour (gridLine.withAlpha (0.6f));
    g.drawHorizontalLine (juce::roundToInt (mid), r.getX(), r.getRight());

    for (int px = 0; px < width; ++px)
    {
        const double s0 = (double) px / width * frames, s1 = (double) (px + 1) / width * frames;
        const int b0 = (int) (s0 / (double) w.binSize);
        if (b0 >= w.bins)
            break;
        const int b1 = juce::jlimit (b0 + 1, w.bins, (int) std::ceil (s1 / (double) w.binSize));

        float mn = 0.0f, mx = 0.0f, gmax = 0.0f;
        const float t = ((float) px + 0.5f) / (float) width;
        for (int c = c0; c < c1; ++c)
        {
            for (int b = b0; b < b1; ++b)
            {
                mn = juce::jmin (mn, proc.binMin (c, b));
                mx = juce::jmax (mx, proc.binMax (c, b));
            }
            gmax = juce::jmax (gmax, processedGain (maxOfAll ? -1 : c, t));
        }

        const float x = r.getX() + (float) px;
        // Signal d'origine (pâle)
        g.setColour (textCol.withAlpha (0.16f));
        g.fillRect (x, mid - juce::jmin (1.0f, mx) * half, 1.0f, juce::jmax (1.0f, (juce::jmin (1.0f, mx) - juce::jmax (-1.0f, mn)) * half));

        // Signal traité (enveloppe + volumes)
        const float pmx = mx * gmax, pmn = mn * gmax;
        g.setColour (waveCol.withAlpha (0.75f));
        g.fillRect (x, mid - juce::jmin (1.0f, pmx) * half, 1.0f, juce::jmax (1.0f, (juce::jmin (1.0f, pmx) - juce::jmax (-1.0f, pmn)) * half));

        if (pmx > 1.0f || pmn < -1.0f)
        {
            g.setColour (clipCol);
            if (pmx > 1.0f) g.fillRect (x, r.getY(), 1.0f, 3.0f);
            if (pmn < -1.0f) g.fillRect (x, r.getBottom() - 3.0f, 1.0f, 3.0f);
            g.setColour (clipCol.withAlpha (0.06f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
        }
    }
}

void EnvelopeView::drawEnvelope (juce::Graphics& g, const juce::Rectangle<float>& r, int env, juce::Colour col,
                                 float thickness, bool dashed, bool showPoints)
{
    const auto& b = proc.getEnvelopes().env[(size_t) env];
    const float lo = proc.rangeMin(), hi = proc.rangeMax();
    const bool silence = proc.floorIsSilence();
    const auto cv = proc.curve();

    juce::Path path;
    for (int i = 0; i < b.n - 1; ++i)
    {
        const auto& a = b.pts[(size_t) i];
        const auto& c = b.pts[(size_t) i + 1];
        const float xa = tToX (a.t, r), xc = tToX (c.t, r);
        const int steps = juce::jlimit (1, 400, (int) ((xc - xa) / 2.0f));
        for (int s = 0; s <= steps; ++s)
        {
            const float u = (float) s / (float) steps;
            const float y = dbToY (toDb (Bpf::segmentGain (a, c, u, lo, hi, silence, cv)), r);
            const float x = xa + (xc - xa) * u;
            if (i == 0 && s == 0) path.startNewSubPath (x, y);
            else                  path.lineTo (x, y);
        }
    }

    g.setColour (col);
    if (dashed)
    {
        juce::Path d;
        const float lens[] = { 4.0f, 4.0f };
        juce::PathStrokeType (thickness).createDashedStroke (d, path, lens, 2);
        g.fillPath (d);
    }
    else
    {
        g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (! showPoints)
        return;

    for (int i = 0; i < b.n; ++i)
    {
        const auto& p = b.pts[(size_t) i];
        const juce::Point<float> c (tToX (p.t, r), dbToY (p.db, r));
        const bool hov = (env == hoverEnv && i == hoverPoint) || (env == dragEnv && i == dragPoint);
        const float rad = hov ? 5.5f : 3.8f;
        g.setColour (bg);
        g.fillEllipse (juce::Rectangle<float> (rad * 2.0f + 2.0f, rad * 2.0f + 2.0f).withCentre (c));
        g.setColour (hov ? juce::Colours::white : col);
        if (i == 0 || i == b.n - 1)
            g.fillRect (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c));
        else
            g.fillEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c));
    }
}

void EnvelopeView::drawLane (juce::Graphics& g, const Lane& lane, bool)
{
    const auto& r = lane.area;
    const bool isGlobal = lane.env == 0;
    const auto col = isGlobal ? hot : accent;

    g.setColour (panel);
    g.fillRect (r);

    // En-tête
    g.setColour (panel.brighter (lane.env == hoverEnv ? 0.12f : 0.05f));
    g.fillRect (lane.header.reduced (0.0f, 0.0f).withTrimmedRight (3.0f));
    g.setColour (col);
    g.fillRect (lane.header.withWidth (3.0f));

    // Grille en dB
    const float lo = proc.rangeMin(), hi = proc.rangeMax();
    const float span = hi - lo;
    const float pxPerDb = (r.getHeight() - 10.0f) / juce::jmax (1.0f, span);
    float step = 3.0f;
    for (float s : { 3.0f, 6.0f, 12.0f, 24.0f, 48.0f })
        if (s * pxPerDb >= 18.0f) { step = s; break; }

    g.setFont (juce::FontOptions (9.5f));
    for (float d = std::ceil (lo / step) * step; d <= hi + 0.01f; d += step)
    {
        const float y = dbToY (d, r);
        const bool zero = std::abs (d) < 0.01f;
        g.setColour (zero ? textCol.withAlpha (0.35f) : gridLine);
        g.drawHorizontalLine (juce::roundToInt (y), r.getX(), r.getRight());
        if (r.getHeight() > 60.0f || zero)
        {
            g.setColour (textCol.withAlpha (zero ? 0.6f : 0.35f));
            g.drawText (dbString (d, false), juce::Rectangle<float> (lane.header.getRight() - 40.0f, y - 6.0f, 36.0f, 12.0f), juce::Justification::centredRight);
        }
    }

    // Forme d'onde
    if (isGlobal && ! perChannel)
    {
        const int n = numChannels();
        const float h = r.getHeight() / (float) n;
        g.setFont (juce::FontOptions (10.0f));
        for (int c = 0; c < n; ++c)
        {
            auto sub = juce::Rectangle<float> (r.getX(), r.getY() + h * (float) c, r.getWidth(), h).reduced (0.0f, 2.0f);
            drawWave (g, sub, c, false);
            g.setColour (textCol.withAlpha (0.45f));
            g.drawText (proc.getChannelName (c), juce::Rectangle<float> (lane.header.getX() + 6.0f, sub.getCentreY() - 7.0f, 34.0f, 14.0f), juce::Justification::centredLeft);
            if (c > 0)
            {
                g.setColour (gridLine.withAlpha (0.5f));
                g.drawHorizontalLine (juce::roundToInt (sub.getY() - 2.0f), r.getX(), r.getRight());
            }
        }
    }
    else
    {
        drawWave (g, r.reduced (0.0f, 2.0f), isGlobal ? -1 : lane.env - 1, isGlobal);
    }

    // Enveloppes : la globale en fantôme sur les canaux
    if (! isGlobal)
        drawEnvelope (g, r, 0, hot.withAlpha (0.45f), 1.2f, true, false);
    drawEnvelope (g, r, lane.env, col, 2.0f, false, true);

    // Nom de la piste
    g.setColour (textCol);
    g.setFont (juce::FontOptions (juce::jmin (12.0f, juce::jmax (9.0f, lane.header.getHeight() * 0.35f)), juce::Font::bold));
    auto nameArea = lane.header.reduced (8.0f, 2.0f);
    if (perChannel)
        g.drawText (isGlobal ? T ("Globale") : proc.getChannelName (lane.env - 1), nameArea.removeFromTop (juce::jmin (16.0f, nameArea.getHeight())), juce::Justification::centredLeft);
    else
        g.drawText (T ("Globale"), nameArea.removeFromTop (16.0f), juce::Justification::centredLeft);

    // Gain prévu du canal : petit repère d'écrêtage
    if (! isGlobal && predictedPeak[(size_t) (lane.env - 1)] > 1.0f)
    {
        g.setColour (clipCol);
        g.fillEllipse (lane.header.getRight() - 46.0f, lane.header.getY() + 5.0f, 6.0f, 6.0f);
    }

    g.setColour (gridLine);
    g.drawRect (r);
}

void EnvelopeView::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    const auto ls = lanes();
    if (ls.empty())
        return;

    const auto area0 = ls.front().area;
    drawRuler (g, juce::Rectangle<float> (area0.getX(), 0.0f, area0.getWidth(), rulerH));

    for (auto& l : ls)
        drawLane (g, l, l.env == hoverEnv);

    // Curseur de lecture / rendu
    const float pos = proc.getPlayPosition();
    if (proc.isRendering() && pos >= 0.0f && pos <= 1.0f)
    {
        const float x = tToX (pos, area0);
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.drawVerticalLine (juce::roundToInt (x), rulerH, (float) getHeight() - infoH);
    }

    // Ligne d'info
    auto info = getLocalBounds().toFloat().removeFromBottom (infoH).withTrimmedLeft (headerW);
    g.setFont (juce::FontOptions (12.0f));
    g.setColour (textCol.withAlpha (0.8f));
    juce::String txt;
    if (hoverEnv >= 0 && hoverPos.x >= 0.0f)
    {
        const int li = laneAt (hoverPos);
        if (li >= 0)
        {
            const auto& lane = ls[(size_t) li];
            const auto& b = proc.getEnvelopes().env[(size_t) lane.env];
            const float t = hoverPoint >= 0 ? b.pts[(size_t) hoverPoint].t : xToT (hoverPos.x, lane.area);
            int cur = -1;
            const float db = hoverPoint >= 0 ? juce::jmax (silentDb, b.pts[(size_t) hoverPoint].db)
                                             : toDb (envGain (lane.env, t, cur));
            txt << envName (lane.env) << "   " << timeString (t * proc.getDurationSeconds())
                << "   " << dbString (Bpf::pointValue (db, proc.rangeMin(), proc.rangeMax(), proc.floorIsSilence()))
                << (hoverPoint >= 0 ? T ("   (point ") + juce::String (hoverPoint + 1) + "/" + juce::String (b.n) + ")" : juce::String());
        }
    }
    else if (proc.getWaveView().bins <= 0)
    {
        txt = proc.getCaptureState() == CaptureState::armed
                ? T ("Capture arm\xc3\xa9" "e : lancez la pr\xc3\xa9\xc3\xa9" "coute de la s\xc3\xa9lection pour obtenir sa dur\xc3\xa9" "e et sa forme d'onde.")
                : T ("Pas encore de forme d'onde : cliquez sur Capturer puis lancez la pr\xc3\xa9\xc3\xa9" "coute / lecture de la s\xc3\xa9lection.");
    }
    g.drawText (txt, info, juce::Justification::centredLeft);
}

//==============================================================================
void EnvelopeView::commit()
{
    proc.cancelAutoArm();
    proc.setEnvelopes (working, false);
    if (onEdit) onEdit();
    repaint();
}

void EnvelopeView::mouseMove (const juce::MouseEvent& e)
{
    hoverPos = e.position;
    const int li = laneAt (e.position);
    int env = -1, pt = -1;
    if (li >= 0)
    {
        const auto lane = lanes()[(size_t) li];
        env = lane.env;
        pt = hitPoint (lane, e.position);
    }
    hoverEnv = env;
    hoverPoint = pt;
    setMouseCursor (pt >= 0 ? juce::MouseCursor::DraggingHandCursor
                            : (li >= 0 && lanes()[(size_t) li].area.contains (e.position) ? juce::MouseCursor::CrosshairCursor
                                                                                             : juce::MouseCursor::NormalCursor));
    repaint();
}

void EnvelopeView::mouseExit (const juce::MouseEvent&)
{
    hoverEnv = hoverPoint = -1;
    hoverPos = { -1.0f, -1.0f };
    repaint();
}

void EnvelopeView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    dragLane = dragEnv = dragPoint = -1;
    freehand = false;

    const int li = laneAt (e.position);
    if (li < 0)
        return;
    const auto lane = lanes()[(size_t) li];

    if (! lane.area.contains (e.position))
    {
        showEnvelopeMenu (lane.env);
        return;
    }

    const int pt = hitPoint (lane, e.position);
    if (e.mods.isPopupMenu())
    {
        if (pt >= 0) showPointMenu (lane.env, pt);
        else         showEnvelopeMenu (lane.env);
        return;
    }

    working = proc.getEnvelopes();
    auto& b = working.env[(size_t) lane.env];

    if (pt >= 0 && e.mods.isAltDown())          // Alt-clic : supprimer
    {
        if (pt > 0 && pt < b.n - 1)
        {
            proc.pushUndo();
            b.remove (pt);
            commit();
        }
        return;
    }

    dragLane = li;
    dragEnv = lane.env;
    dragStartY = e.position.y;
    const float t = xToT (e.position.x, lane.area);
    float db = yToDb (e.position.y, lane.area);
    if (! e.mods.isCommandDown() && std::abs (e.position.y - dbToY (0.0f, lane.area)) < 5.0f)
        db = 0.0f;

    if (pt >= 0)
    {
        dragPoint = pt;
        dragStartDb = juce::jmax (proc.rangeMin(), b.pts[(size_t) pt].db);
        proc.pushUndo();
        return;
    }

    proc.pushUndo();
    if (e.mods.isCommandDown())                  // Cmd-glisser : dessin libre
    {
        freehand = true;
        lastFreeT = t;
        dragPoint = b.insert (t, db);
    }
    else
    {
        dragPoint = b.insert (t, db);
    }
    dragStartDb = juce::jmax (proc.rangeMin(), db);
    commit();
}

void EnvelopeView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragEnv < 0 || dragPoint < 0)
        return;
    const auto ls = lanes();
    if (! juce::isPositiveAndBelow (dragLane, (int) ls.size()))
        return;
    const auto& r = ls[(size_t) dragLane].area;
    auto& b = working.env[(size_t) dragEnv];

    float t = xToT (e.position.x, r);
    float db = yToDb (juce::jlimit (r.getY(), r.getBottom(), e.position.y), r);
    if (! e.mods.isCommandDown() && std::abs (e.position.y - dbToY (0.0f, r)) < 5.0f)
        db = 0.0f;

    if (freehand)
    {
        b.removeBetween (lastFreeT, t);
        if (std::abs (tToX (t, r) - tToX (lastFreeT, r)) >= 3.0f)
        {
            dragPoint = b.insert (t, db);
            lastFreeT = t;
        }
        commit();
        return;
    }

    if (e.mods.isShiftDown())                    // Maj : réglage fin vertical, temps figé
    {
        t = b.pts[(size_t) dragPoint].t;
        db = juce::jlimit (proc.rangeMin(), proc.rangeMax(), dragStartDb - (e.position.y - dragStartY) * 0.05f);
    }

    b.move (dragPoint, t, db);
    hoverEnv = dragEnv;
    hoverPoint = dragPoint;
    hoverPos = e.position;
    commit();
}

void EnvelopeView::mouseUp (const juce::MouseEvent&)
{
    dragLane = dragEnv = dragPoint = -1;
    freehand = false;
    repaint();
}

void EnvelopeView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int li = laneAt (e.position);
    if (li < 0 || e.mods.isPopupMenu())
        return;
    const auto lane = lanes()[(size_t) li];
    const int pt = hitPoint (lane, e.position);
    working = proc.getEnvelopes();
    auto& b = working.env[(size_t) lane.env];
    if (pt > 0 && pt < b.n - 1)
    {
        b.remove (pt);                     // l'annulation a déjà été empilée par le clic
        commit();
    }
    else if (pt == 0 || pt == b.n - 1)
    {
        b.move (pt, b.pts[(size_t) pt].t, 0.0f);   // extrémité : retour à 0 dB
        commit();
    }
}

bool EnvelopeView::keyPressed (const juce::KeyPress& k)
{
    if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && hoverEnv >= 0 && hoverPoint >= 0)
    {
        working = proc.getEnvelopes();
        auto& b = working.env[(size_t) hoverEnv];
        if (hoverPoint > 0 && hoverPoint < b.n - 1)
        {
            proc.pushUndo();
            b.remove (hoverPoint);
            hoverPoint = -1;
            commit();
        }
        return true;
    }
    return false;
}

//==============================================================================
void EnvelopeView::showPointMenu (int env, int point)
{
    const auto& b = proc.getEnvelopes().env[(size_t) env];
    const auto p = b.pts[(size_t) point];
    const bool isEnd = point == 0 || point == b.n - 1;

    juce::PopupMenu m;
    m.addSectionHeader (envName (env) + "  -  " + timeString (p.t * proc.getDurationSeconds()) + "  " + dbString (p.db <= proc.rangeMin() ? silentDb : p.db));
    const float values[] = { 12.0f, 6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -12.0f, -24.0f };
    int id = 1;
    for (auto v : values)
        m.addItem (id++, dbString (v));
    m.addItem (50, T ("Silence (-\xe2\x88\x9e)"));
    m.addSeparator();
    m.addItem (100, T ("Supprimer le point"), ! isEnd);

    juce::Component::SafePointer<EnvelopeView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, env, point, values] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         safe->working = safe->proc.getEnvelopes();
                         auto& bb = safe->working.env[(size_t) env];
                         safe->proc.pushUndo();
                         if (r == 100)     bb.remove (point);
                         else if (r == 50) bb.move (point, bb.pts[(size_t) point].t, silentDb);
                         else              bb.move (point, bb.pts[(size_t) point].t, values[r - 1]);
                         safe->commit();
                     });
}

void EnvelopeView::showEnvelopeMenu (int env)
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("Enveloppe ") + envName (env));
    m.addItem (1, T ("Remettre \xc3\xa0 0 dB"));
    m.addItem (2, T ("Copier"));
    m.addItem (3, T ("Coller"), clipboardValid);
    m.addItem (4, T ("Copier vers tous les canaux"));
    m.addSeparator();
    m.addItem (5, T ("Fondu d'entr\xc3\xa9" "e (10 %)"));
    m.addItem (6, T ("Fondu de sortie (10 %)"));
    m.addItem (7, T ("Inverser (miroir autour de 0 dB)"));
    m.addSeparator();
    m.addItem (8, T ("Remettre toutes les enveloppes \xc3\xa0 0 dB"));

    juce::Component::SafePointer<EnvelopeView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, env] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& self = *safe;
                         self.working = self.proc.getEnvelopes();
                         auto& b = self.working.env[(size_t) env];

                         auto dbAt = [&] (float t)
                         {
                             int cur = -1;
                             return toDb (b.gainAt (t, cur, self.proc.rangeMin(), self.proc.rangeMax(), true, self.proc.curve()));
                         };

                         switch (r)
                         {
                             case 1: b.reset(); break;
                             case 2: clipboardEnv = b; clipboardValid = true; return;
                             case 3: b = clipboardEnv; break;
                             case 4:
                                 for (int c = 0; c < self.numChannels(); ++c)
                                     if (c + 1 != env)
                                         self.working.channel (c) = b;
                                 break;
                             case 5:
                             {
                                 const float v = dbAt (0.1f);
                                 b.removeBetween (0.0f, 0.1f + 1.0e-6f);
                                 b.insert (0.1f, v);
                                 b.pts[0].db = silentDb;
                                 break;
                             }
                             case 6:
                             {
                                 const float v = dbAt (0.9f);
                                 b.removeBetween (0.9f - 1.0e-6f, 1.0f);
                                 b.insert (0.9f, v);
                                 b.pts[(size_t) b.n - 1].db = silentDb;
                                 break;
                             }
                             case 7:
                                 for (int i = 0; i < b.n; ++i)
                                 {
                                     auto& p = b.pts[(size_t) i];
                                     if (p.db > self.proc.rangeMin())
                                         p.db = juce::jlimit (self.proc.rangeMin() + 0.1f, self.proc.rangeMax(), -p.db);
                                 }
                                 break;
                             case 8:
                                 for (auto& e : self.working.env) e.reset();
                                 break;
                             default: return;
                         }
                         self.proc.pushUndo();
                         self.commit();
                     });
}

//==============================================================================
float MeterStrip::rowH() const
{
    const int n = juce::jlimit (1, maxChannels, proc.getTotalNumInputChannels());
    return juce::jlimit (12.0f, 26.0f, ((float) getHeight() - titleH) / (float) n);
}

void MeterStrip::paint (juce::Graphics& g)
{
    g.fillAll (panel);
    const int n = juce::jlimit (1, maxChannels, proc.getTotalNumInputChannels());
    const float h = rowH();
    const float w = (float) getWidth();

    // Colonnes
    const float xName = 6.0f, xIn = 40.0f, wIn = 44.0f, xOut = 90.0f, wOut = juce::jmax (40.0f, w - 90.0f - 118.0f);
    const float xLed = xOut + wOut + 6.0f, xHold = xLed + 18.0f, xPred = xHold + 46.0f;

    g.setColour (textCol.withAlpha (0.55f));
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    g.drawText (T ("ENTR\xc3\x89" "E"), juce::Rectangle<float> (xIn, 4.0f, wIn, 14.0f), juce::Justification::centredLeft);
    g.drawText ("SORTIE", juce::Rectangle<float> (xOut, 4.0f, wOut, 14.0f), juce::Justification::centredLeft);
    g.drawText ("CLIP", juce::Rectangle<float> (xLed - 6.0f, 4.0f, 30.0f, 14.0f), juce::Justification::centredLeft);
    g.drawText (T ("CR\xc3\x8a" "TE"), juce::Rectangle<float> (xHold, 4.0f, 44.0f, 14.0f), juce::Justification::centredLeft);
    g.drawText (T ("PR\xc3\x89VU"), juce::Rectangle<float> (xPred, 4.0f, 44.0f, 14.0f), juce::Justification::centredLeft);
    g.setFont (juce::FontOptions (9.0f));
    g.setColour (textCol.withAlpha (0.35f));
    g.drawText (T ("clic : effacer les voyants"), juce::Rectangle<float> (6.0f, 18.0f, w - 12.0f, 12.0f), juce::Justification::centredLeft);

    auto bar = [&] (juce::Rectangle<float> r, float lvl)
    {
        g.setColour (bg);
        g.fillRect (r);
        const float db = juce::Decibels::gainToDecibels (lvl, -60.0f);
        const float v = juce::jlimit (0.0f, 1.0f, juce::jmap (db, -60.0f, 0.0f, 0.0f, 1.0f));
        g.setColour (lvl > 1.0f ? clipCol : (db > -6.0f ? hot : accent));
        g.fillRect (r.withWidth (r.getWidth() * v));
    };

    for (int c = 0; c < n; ++c)
    {
        const float y = titleH + h * (float) c;
        const auto row = juce::Rectangle<float> (0.0f, y, w, h);
        const auto barR = [&] (float x, float bw) { return juce::Rectangle<float> (x, y + h * 0.25f, bw, h * 0.5f); };

        g.setColour (textCol);
        g.setFont (juce::FontOptions (juce::jmin (11.0f, h * 0.6f)));
        g.drawText (proc.getChannelName (c), juce::Rectangle<float> (xName, y, xIn - xName - 2.0f, h), juce::Justification::centredLeft);

        bar (barR (xIn, wIn), inLevels[(size_t) c]);
        bar (barR (xOut, wOut), outLevels[(size_t) c]);

        const float hold = proc.getOutputPeakHold (c);
        const bool clip = hold > 1.0f;
        const float d = juce::jmin (10.0f, h * 0.6f);
        g.setColour (clip ? clipCol : clipCol.withAlpha (0.15f));
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ xLed + 4.0f, row.getCentreY() }));

        g.setFont (juce::FontOptions (juce::jmin (10.5f, h * 0.55f)));
        g.setColour (clip ? clipCol : textCol.withAlpha (0.7f));
        g.drawText (hold > 0.0f ? dbString (toDb (hold), false) : juce::String ("-"), juce::Rectangle<float> (xHold, y, 44.0f, h), juce::Justification::centredLeft);

        if (predicted != nullptr)
        {
            const float pk = (*predicted)[(size_t) c];
            g.setColour (pk > 1.0f ? clipCol : textCol.withAlpha (0.7f));
            g.drawText (pk < 0.0f ? juce::String ("-") : dbString (toDb (pk), false), juce::Rectangle<float> (xPred, y, 50.0f, h), juce::Justification::centredLeft);
        }
    }
}

void MeterStrip::mouseDown (const juce::MouseEvent& e)
{
    const int c = (int) ((e.position.y - titleH) / rowH());
    if (e.position.y < titleH || ! juce::isPositiveAndBelow (c, maxChannels))
        proc.resetAllClips();
    else
        proc.resetClip (c);
    repaint();
}

//==============================================================================
MultiEnvelopeEditor::MultiEnvelopeEditor (MultiEnvelopeProcessor& p)
    : AudioProcessorEditor (&p), proc (p), view (p), meters (p)
{
    setLookAndFeel (&lnf);
    lnf.setColour (juce::ResizableWindow::backgroundColourId, bg);
    meters.predicted = &view.predictedPeak;

    globalBtn.setButtonText (T ("Globale"));
    channelsBtn.setButtonText (T ("Globale + canaux"));
    for (auto* b : { &globalBtn, &channelsBtn })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        b->setColour (juce::TextButton::buttonOnColourId, accent.withAlpha (0.55f));
    }
    globalBtn.setToggleState (true, juce::dontSendNotification);
    globalBtn.onClick   = [this] { view.setPerChannel (false); };
    channelsBtn.onClick = [this] { view.setPerChannel (true); };

    undoBtn.setButtonText (T ("Annuler"));
    redoBtn.setButtonText (T ("R\xc3\xa9tablir"));
    fileBtn.setButtonText (T ("Fichier \xe2\x96\xbe"));
    undoBtn.onClick = [this] { proc.undo(); view.repaint(); };
    zeroBtn.setButtonText (T ("Tout \xc3\xa0 0 dB"));
    zeroBtn.setTooltip (T ("Remet la globale et toutes les enveloppes de canal \xc3\xa0 0 dB (annulable)"));
    zeroBtn.onClick = [this]
    {
        proc.setEnvelopes (EnvSet {}, true);
        view.updatePrediction();
        view.repaint();
    };
    redoBtn.onClick = [this] { proc.redo(); view.repaint(); };
    fileBtn.onClick = [this] { showFileMenu(); };

    curveLabel.setText ("Courbe", juce::dontSendNotification);
    curveBox.addItemList ({ T ("Lin\xc3\xa9" "aire dB"), "Douce" }, 1);
    floorBtn.setButtonText (T ("Plancher = silence"));
    envOnBtn.setButtonText (T ("Enveloppe active"));

    rangeLabel.setText (T ("Plage (dB)"), juce::dontSendNotification);
    for (auto* s : { &minSlider, &maxSlider })
    {
        s->setSliderStyle (juce::Slider::IncDecButtons);
        s->setTextBoxStyle (juce::Slider::TextBoxLeft, false, 46, 22);
        s->setIncDecButtonsMode (juce::Slider::incDecButtonsDraggable_Vertical);
    }

    inLabel.setText (T ("Entr\xc3\xa9" "e"), juce::dontSendNotification);
    outLabel.setText ("Sortie", juce::dontSendNotification);
    for (auto* s : { &inSlider, &outSlider })
    {
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
        s->setColour (juce::Slider::trackColourId, accent.withAlpha (0.7f));
        s->setDoubleClickReturnValue (true, 0.0);
        s->setTextValueSuffix (" dB");
    }

    timeLabel.setText (T ("Temps"), juce::dontSendNotification);
    timeBox.addItemList ({ T ("Depuis le d\xc3\xa9" "but du rendu"), T ("Timeline de l'h\xc3\xb4te") }, 1);

    durLabel.setText (T ("Dur\xc3\xa9" "e (s)"), juce::dontSendNotification);
    durEditor.setInputRestrictions (12, "0123456789.,:");
    durEditor.setJustification (juce::Justification::centredRight);
    auto applyDur = [this]
    {
        auto txt = durEditor.getText().replaceCharacter (',', '.');
        double s = 0.0;
        if (txt.contains (":"))
            s = txt.upToFirstOccurrenceOf (":", false, false).getDoubleValue() * 60.0 + txt.fromFirstOccurrenceOf (":", false, false).getDoubleValue();
        else
            s = txt.getDoubleValue();
        if (s > 0.0)
            proc.setDurationSeconds (s);
        refreshDuration();
        view.repaint();
    };
    durEditor.onReturnKey = applyDur;
    durEditor.onFocusLost = applyDur;

    captureBtn.onClick = [this]
    {
        if (proc.getCaptureState() == CaptureState::idle) proc.armCapture();
        else                                               proc.stopCapture();
        refreshCaptureUi();
    };
    clearCapBtn.setButtonText (T ("Effacer la capture"));
    clearCapBtn.onClick = [this] { proc.clearCapture(); view.repaint(); };
    restartBtn.setButtonText (T ("\xe2\x86\xba D\xc3\xa9" "but"));
    restartBtn.setTooltip (T ("Ram\xc3\xa8ne l'enveloppe au d\xc3\xa9" "but au prochain bloc audio"));
    restartBtn.onClick = [this] { proc.restartPosition(); };
    clipResetBtn.setButtonText (T ("Effacer les clips"));
    clipResetBtn.onClick = [this] { proc.resetAllClips(); meters.repaint(); };

    captureInfo.setColour (juce::Label::textColourId, textCol.withAlpha (0.7f));
    captureInfo.setFont (juce::FontOptions (12.0f));
    help.setColour (juce::Label::textColourId, textCol.withAlpha (0.5f));
    help.setFont (juce::FontOptions (11.5f));
    help.setText (T ("Clic : ajouter un point \xc2\xb7 Glisser : d\xc3\xa9placer (Maj = fin, Cmd = sans aimant 0 dB) \xc2\xb7 Cmd-glisser dans le vide : dessin libre \xc2\xb7 "
                     "Double-clic / Alt-clic / Suppr : effacer \xc2\xb7 Clic droit : valeurs et outils \xc2\xb7 Cmd-Z : annuler"),
                  juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> {
             &globalBtn, &channelsBtn, &zeroBtn, &undoBtn, &redoBtn, &fileBtn, &curveLabel, &curveBox, &floorBtn, &envOnBtn,
             &rangeLabel, &minSlider, &maxSlider, &timeLabel, &timeBox, &durLabel, &durEditor,
             &captureBtn, &clearCapBtn, &restartBtn, &clipResetBtn, &captureInfo, &help,
             &inLabel, &inSlider, &outLabel, &outSlider, &view, &meters })
        addAndMakeVisible (c);

    curveAtt = std::make_unique<ComboAttachment>  (proc.apvts, ParamID::curve, curveBox);
    timeAtt  = std::make_unique<ComboAttachment>  (proc.apvts, ParamID::timeBase, timeBox);
    floorAtt = std::make_unique<ButtonAttachment> (proc.apvts, ParamID::floorOff, floorBtn);
    envOnAtt = std::make_unique<ButtonAttachment> (proc.apvts, ParamID::envOn, envOnBtn);
    minAtt   = std::make_unique<SliderAttachment> (proc.apvts, ParamID::rangeMin, minSlider);
    maxAtt   = std::make_unique<SliderAttachment> (proc.apvts, ParamID::rangeMax, maxSlider);
    inAtt    = std::make_unique<SliderAttachment> (proc.apvts, ParamID::inGain, inSlider);
    outAtt   = std::make_unique<SliderAttachment> (proc.apvts, ParamID::outGain, outSlider);

    view.onEdit = [this] { view.updatePrediction(); meters.repaint(); };

    setWantsKeyboardFocus (true);
    setResizable (true, true);
    setResizeLimits (820, 480, 2600, 1800);
    setSize (1200, 720);
    refreshCaptureUi();
    refreshDuration();
    view.updatePrediction();
    startTimerHz (30);
}

MultiEnvelopeEditor::~MultiEnvelopeEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

bool MultiEnvelopeEditor::keyPressed (const juce::KeyPress& k)
{
    if (k.getModifiers().isCommandDown() && k.getKeyCode() == 'Z')
    {
        if (k.getModifiers().isShiftDown()) proc.redo();
        else                                proc.undo();
        view.updatePrediction();
        view.repaint();
        return true;
    }
    return false;
}

void MultiEnvelopeEditor::refreshDuration()
{
    lastDur = proc.getDurationSeconds();
    if (! durEditor.hasKeyboardFocus (true))
        durEditor.setText (juce::String (lastDur, 3), false);
}

void MultiEnvelopeEditor::refreshCaptureUi()
{
    const auto st = proc.getCaptureState();
    lastCapState = (int) st;
    switch (st)
    {
        case CaptureState::idle:      captureBtn.setButtonText (T ("\xe2\x97\x8f Capturer la s\xc3\xa9lection")); break;
        case CaptureState::armed:     captureBtn.setButtonText (proc.isAutoArmed() ? T ("Arm\xc3\xa9 (auto) : lancez la pr\xc3\xa9\xc3\xa9" "coute")
                                                                                   : T ("Arm\xc3\xa9 : lancez la lecture (annuler)")); break;
        case CaptureState::recording: captureBtn.setButtonText (T ("\xe2\x96\xa0 Arr\xc3\xaater la capture")); break;
    }
    captureBtn.setColour (juce::TextButton::buttonColourId,
                          st == CaptureState::idle ? panel.brighter (0.15f) : (st == CaptureState::armed ? hot.withAlpha (0.6f) : clipCol.withAlpha (0.7f)));
    clearCapBtn.setEnabled (st != CaptureState::recording && proc.getWaveView().bins > 0);

    const auto w = proc.getWaveView();
    juce::String txt;
    if (st == CaptureState::recording)
        txt << T ("Capture en cours\xe2\x80\xa6 ") << timeString ((double) w.totalSamples / juce::jmax (1.0, w.sampleRate));
    else if (w.bins > 0)
        txt << T ("Capture : ") << w.channels << T (" can. \xc2\xb7 ") << timeString ((double) w.totalSamples / juce::jmax (1.0, w.sampleRate))
            << T (" \xc2\xb7 ") << juce::String (w.sampleRate / 1000.0, 1) << " kHz";
    else
        txt = T ("Aucune capture : dur\xc3\xa9" "e saisie \xc3\xa0 la main");
    captureInfo.setText (txt, juce::dontSendNotification);
}

void MultiEnvelopeEditor::showFileMenu()
{
    juce::PopupMenu m;
    m.addItem (1, T ("Ouvrir des enveloppes\xe2\x80\xa6"));
    m.addItem (2, T ("Enregistrer les enveloppes\xe2\x80\xa6"));
    m.addSeparator();
    m.addItem (3, T ("Journal de diagnostic (h\xc3\xb4te, transport, position)"), true, proc.getDiagnostics());
    m.addItem (4, T ("Montrer le journal dans le Finder"), proc.getDiagnosticFile().existsAsFile());
    juce::Component::SafePointer<MultiEnvelopeEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fileBtn),
                     [safe] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& pr = safe->proc;
                         if (r == 3)
                         {
                             pr.setDiagnostics (! pr.getDiagnostics());
                             safe->captureInfo.setText (pr.getDiagnostics() ? T ("Journal activ\xc3\xa9 : ") + pr.getDiagnosticFile().getFileName()
                                                                            : T ("Journal d\xc3\xa9sactiv\xc3\xa9"), juce::dontSendNotification);
                         }
                         else if (r == 4) pr.getDiagnosticFile().revealToUser();
                         else             safe->chooseFile (r == 2);
                     });
}

void MultiEnvelopeEditor::chooseFile (bool save)
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Multi Envelope Presets");
    dir.createDirectory();

    chooser = std::make_unique<juce::FileChooser> (save ? T ("Enregistrer les enveloppes") : T ("Ouvrir des enveloppes"),
                                                   save ? dir.getChildFile ("Enveloppes.menv") : dir, "*.menv");
    const int flags = save ? (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting)
                           : juce::FileBrowserComponent::openMode;

    juce::Component::SafePointer<MultiEnvelopeEditor> safe (this);
    chooser->launchAsync (flags | juce::FileBrowserComponent::canSelectFiles, [safe, save] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        auto f = fc.getResult();
        if (f == juce::File()) return;
        const bool ok = save ? safe->proc.saveEnvelopeFile (f.withFileExtension ("menv"))
                             : safe->proc.loadEnvelopeFile (f);
        safe->captureInfo.setText ((ok ? T ("OK : ") : T ("\xc3\x89" "chec : ")) + f.getFileName(), juce::dontSendNotification);
        safe->refreshDuration();
        safe->view.updatePrediction();
        safe->view.repaint();
    });
}

void MultiEnvelopeEditor::timerCallback()
{
    const int stamp = proc.uiStamp.load();
    const bool stampChanged = stamp != lastStamp;
    lastStamp = stamp;

    if (stampChanged || (int) proc.getCaptureState() != lastCapState || proc.getCaptureState() == CaptureState::recording)
        refreshCaptureUi();
    if (stampChanged || proc.getDurationSeconds() != lastDur)
        refreshDuration();

    undoBtn.setEnabled (proc.canUndo());
    redoBtn.setEnabled (proc.canRedo());

    for (int c = 0; c < maxChannels; ++c)
    {
        meters.inLevels[(size_t) c]  = juce::jmax (proc.popInputPeak (c),  meters.inLevels[(size_t) c]  * 0.85f);
        meters.outLevels[(size_t) c] = juce::jmax (proc.popOutputPeak (c), meters.outLevels[(size_t) c] * 0.85f);
    }

    // La prédiction dépend des volumes, de la plage, de la courbe… : recalcul à ~6 Hz
    if (stampChanged || ++tick % 5 == 0)
        view.updatePrediction();

    meters.repaint();
    view.repaint();
}

void MultiEnvelopeEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    g.setColour (panel);
    g.fillRect (getLocalBounds().removeFromTop (84));
    g.fillRect (getLocalBounds().removeFromBottom (64));
    g.setColour (textCol);
    g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText ("MULTI ENVELOPE", getLocalBounds().removeFromBottom (26).removeFromRight (170).reduced (10, 0), juce::Justification::centredRight);
}

void MultiEnvelopeEditor::resized()
{
    auto r = getLocalBounds();

    // Ligne 1 : vue, courbe, plancher, plage, annuler
    auto top = r.removeFromTop (84).reduced (10, 8);
    auto row1 = top.removeFromTop (30);
    fileBtn.setBounds (row1.removeFromRight (90));
    row1.removeFromRight (6);
    redoBtn.setBounds (row1.removeFromRight (74));
    row1.removeFromRight (4);
    undoBtn.setBounds (row1.removeFromRight (74));
    row1.removeFromRight (6);
    zeroBtn.setBounds (row1.removeFromRight (96));
    row1.removeFromRight (10);
    globalBtn.setBounds (row1.removeFromLeft (80));
    channelsBtn.setBounds (row1.removeFromLeft (130));
    row1.removeFromLeft (14);
    curveLabel.setBounds (row1.removeFromLeft (52));
    curveBox.setBounds (row1.removeFromLeft (120).reduced (0, 2));
    row1.removeFromLeft (10);
    floorBtn.setBounds (row1.removeFromLeft (150));
    rangeLabel.setBounds (row1.removeFromLeft (72));
    minSlider.setBounds (row1.removeFromLeft (100).reduced (0, 2));
    row1.removeFromLeft (4);
    maxSlider.setBounds (row1.removeFromLeft (100).reduced (0, 2));

    top.removeFromTop (8);
    auto row2 = top.removeFromTop (30);
    captureBtn.setBounds (row2.removeFromLeft (250));
    row2.removeFromLeft (6);
    clearCapBtn.setBounds (row2.removeFromLeft (130));
    row2.removeFromLeft (10);
    durLabel.setBounds (row2.removeFromLeft (66));
    durEditor.setBounds (row2.removeFromLeft (80).reduced (0, 3));
    row2.removeFromLeft (10);
    timeLabel.setBounds (row2.removeFromLeft (48));
    timeBox.setBounds (row2.removeFromLeft (190).reduced (0, 2));
    row2.removeFromLeft (6);
    restartBtn.setBounds (row2.removeFromLeft (70));
    row2.removeFromLeft (12);
    captureInfo.setBounds (row2);

    // Bas : volumes, enveloppe active, aide
    auto bottom = r.removeFromBottom (64).reduced (10, 6);
    help.setBounds (bottom.removeFromBottom (20).withTrimmedRight (150));
    auto row3 = bottom.removeFromTop (30);
    envOnBtn.setBounds (row3.removeFromLeft (150));
    clipResetBtn.setBounds (row3.removeFromRight (130).reduced (0, 2));
    row3.removeFromRight (12);
    const int half = row3.getWidth() / 2;
    auto a = row3.removeFromLeft (half);
    inLabel.setBounds (a.removeFromLeft (56));
    inSlider.setBounds (a.reduced (4, 0));
    outLabel.setBounds (row3.removeFromLeft (56));
    outSlider.setBounds (row3.reduced (4, 0));

    // Centre : vue des enveloppes + vumètres
    auto mid = r.reduced (10, 6);
    meters.setBounds (mid.removeFromRight (290));
    mid.removeFromRight (8);
    view.setBounds (mid);
}
