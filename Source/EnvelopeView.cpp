#include "EnvelopeView.h"

using namespace me;
using namespace mcd::style;

namespace
{
    Bpf clipboardEnv;
    bool clipboardValid = false;
}

//==============================================================================
EnvelopeView::EnvelopeView (MultiEnvelopeProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    setBufferedToImage (true);          // le curseur de lecture passe au-dessus sans tout redessiner
    predictedPeak.fill (-1.0f);
    scroll.setAutoHide (false);
    scroll.addListener (this);
    addChildComponent (scroll);
}

int EnvelopeView::numChannels() const
{
    return juce::jlimit (1, maxChannels, proc.getTotalNumInputChannels());
}

void EnvelopeView::setPerChannel (bool b)
{
    perChannel = b;
    hoverEnv = hoverPoint = -1;
    updateScroll();
    repaint();
}

std::vector<int> EnvelopeView::shownChannels() const
{
    std::vector<int> out;
    const bool only = chosenOnly();
    for (int c = 0; c < numChannels(); ++c)
        if (! only || proc.isChosen (c))
            out.push_back (c);
    return out;
}

bool EnvelopeView::chosenOnly() const
{
    const int n = numChannels();
    const auto present = n >= 64 ? ~(juce::uint64) 0 : ((juce::uint64) 1 << n) - 1;
    return perChannel && proc.showChosen && (proc.chosen & present) != 0;
}

void EnvelopeView::chooseByClick (int ch, const juce::ModifierKeys& mods)
{
    proc.chooseByClick (ch, mods, proc.showChosen);
    refreshIfNeeded();
    if (onChoice) onChoice();
}

juce::Rectangle<float> EnvelopeView::laneArea (int env) const
{
    for (const auto& l : lanes())
        if (l.env == env) return l.area;
    return {};
}

juce::String EnvelopeView::envName (int env) const
{
    return env == 0 ? T ("Globale") : T ("Canal ") + channelName (proc, env - 1);
}

juce::String EnvelopeView::groupName (int env) const
{
    const auto others = companions (env);
    if (others.empty())     return envName (env);
    if (others.size() > 7)  return juce::String (others.size() + 1) + T (" canaux choisis");
    juce::StringArray names;
    for (int c : proc.groupOf (env - 1)) names.add (channelName (proc, c));
    return T ("Canaux ") + names.joinIntoString (", ");
}

//==============================================================================
std::vector<int> EnvelopeView::companions (int env) const
{
    std::vector<int> out;
    if (env > 0 && ! alone)
        for (int c : proc.groupOf (env - 1))
            if (c + 1 != env) out.push_back (c + 1);
    return out;
}

int EnvelopeView::linkedPoint (int env) const
{
    const int held = dragEnv >= 0 ? dragEnv : hoverEnv, point = dragEnv >= 0 ? dragPoint : hoverPoint;
    if (alone || held <= 0 || point < 0 || env <= 0 || env == held || ! proc.groupEdit || ! proc.isChosen (held - 1) || ! proc.isChosen (env - 1))
        return -1;
    const auto& all = proc.getEnvelopes().env;
    return partnerPoint (all[(size_t) held], point, all[(size_t) env]);
}

void EnvelopeView::moveCompanions()
{
    if (dragPoint < 0)
        return;
    const auto now = working.env[(size_t) dragEnv].pts[(size_t) dragPoint];
    const auto& mine = base.env[(size_t) dragEnv];
    const float before = grabbed >= 0 ? mine.pts[(size_t) grabbed].db : levelOf (mine, now.t);
    for (int env : companions (dragEnv))
    {
        const auto& from = base.env[(size_t) env];
        auto& b = working.env[(size_t) env];
        b = from;
        // Le point placé au même instant suit ; s'il n'y en a pas, un point est ajouté sur la courbe
        if (const int i = grabbed >= 0 ? partnerPoint (mine, grabbed, from) : innerPointAt (from, now.t); i >= 0)
            b.move (i, now.t, follow (before, now.db, from.pts[(size_t) i].db));
        else
            b.insert (now.t, follow (before, now.db, levelOf (from, now.t)));
    }
}

void EnvelopeView::setPoint (int env, int point, float db)
{
    auto& mine = working.env[(size_t) env];
    if (! juce::isPositiveAndBelow (point, mine.n))
        return;
    const float t = mine.pts[(size_t) point].t;
    for (int c : companions (env))
    {
        auto& b = working.env[(size_t) c];
        if (const int i = partnerPoint (mine, point, b); i >= 0) b.move (i, b.pts[(size_t) i].t, db);
        else                                                     b.insert (t, db);
    }
    mine.move (point, t, db);
}

void EnvelopeView::removePoint (int env, int point)
{
    for (int c : companions (env))
        if (const int i = partnerPoint (working.env[(size_t) env], point, working.env[(size_t) c]); i > 0)
            working.env[(size_t) c].remove (i);
    working.env[(size_t) env].remove (point);
}

juce::Rectangle<float> EnvelopeView::lanesArea() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (rulerH);
    r.removeFromBottom (infoH);
    if (scroll.isVisible())
        r.removeFromRight (scrollW);
    return r;
}

juce::Rectangle<int> EnvelopeView::timeArea() const
{
    return lanesArea().withTrimmedLeft (headerW).toNearestInt();
}

float EnvelopeView::channelLaneHeight() const
{
    const float h = (float) getHeight() - rulerH - infoH;
    return juce::jmax (minLane, h / (float) ((int) shownChannels().size() + (chosenOnly() ? 0 : 1)));
}

void EnvelopeView::updateScroll()
{
    const float h = (float) getHeight() - rulerH - infoH;
    const float lane = channelLaneHeight();
    const float pinned = chosenOnly() ? 0.0f : lane;                             // la globale reste fixe en haut
    const double content = lane * (double) shownChannels().size(), visible = h - pinned;
    const bool needed = perChannel && content > visible + 1.0;
    scroll.setVisible (needed);
    scroll.setRangeLimits (0.0, juce::jmax (1.0, content));
    scroll.setCurrentRange (needed ? scroll.getCurrentRangeStart() : 0.0, juce::jmax (1.0, visible), juce::dontSendNotification);
    scroll.setBounds (getWidth() - (int) scrollW, (int) (rulerH + pinned), (int) scrollW, (int) visible);
}

void EnvelopeView::resized() { updateScroll(); }

void EnvelopeView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (scroll.isVisible())
        scroll.setCurrentRangeStart (scroll.getCurrentRangeStart() - w.deltaY * 4.0 * channelLaneHeight());
}

EnvelopeView::Content EnvelopeView::currentContent() const
{
    Content k;
    for (auto* p : proc.getParameters())
        k.params.push_back (p->getValue());
    k.duration = proc.getTimeline().viewDuration();
    k.envVersion = proc.getEnvelopeVersion();
    k.changes = proc.getChangeCount();
    k.bins = proc.getWaveView().bins;
    k.capture = (int) proc.getCaptureState();
    k.channels = numChannels();
    k.only = chosenOnly();
    k.chosen = proc.chosen;
    return k;
}

bool EnvelopeView::refreshIfNeeded()
{
    auto k = currentContent();
    if (k == shown)
        return false;
    const bool layout = k.channels != shown.channels || k.only != shown.only || (k.only && k.chosen != shown.chosen);
    if (layout)
        updateScroll();
    shown = std::move (k);
    updatePrediction();
    repaint();
    return true;
}

// La globale puis les canaux visibles (partiellement ou non) dans la zone de défilement
std::vector<EnvelopeView::Lane> EnvelopeView::lanes() const
{
    auto r = lanesArea();
    std::vector<Lane> out;
    if (! perChannel)
    {
        out.push_back ({ 0, r.withWidth (headerW), r.withTrimmedLeft (headerW) });
        return out;
    }

    const float h = channelLaneHeight();
    const float offset = scroll.isVisible() ? (float) scroll.getCurrentRangeStart() : 0.0f;
    const auto add = [&] (int env, float y)
    {
        const auto row = juce::Rectangle<float> (r.getX(), y, r.getWidth(), h).reduced (0.0f, 1.0f);
        out.push_back ({ env, row.withWidth (headerW), row.withTrimmedLeft (headerW) });
    };
    const float top = r.getY() + (chosenOnly() ? 0.0f : h);
    if (! chosenOnly())
        add (0, r.getY());
    float y = top - offset;
    for (int c : shownChannels())
    {
        if (y + h > top && y < r.getBottom())
            add (c + 1, y);
        y += h;
    }
    return out;
}

int EnvelopeView::laneAt (juce::Point<float> p) const
{
    if (! lanesArea().contains (p))
        return -1;
    const auto ls = lanes();
    for (size_t i = 0; i < ls.size(); ++i)       // la globale est testée d'abord : elle recouvre les canaux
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
    float g = proc.inGainLinear() * proc.outGainLinear() * (ch >= 0 ? proc.channelGainLinear (ch) : 1.0f);
    if (proc.envelopesOn())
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
    const double frames = proc.getTimeline().viewDuration() * w.sampleRate;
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
void EnvelopeView::drawWave (juce::Graphics& g, juce::Rectangle<float> r, int ch, bool maxOfAll)
{
    const auto w = proc.getWaveView();
    const double frames = proc.getTimeline().viewDuration() * w.sampleRate;
    if (w.bins <= 0 || w.channels <= 0 || frames <= 0.0 || r.getHeight() < 3.0f)
        return;
    if (! maxOfAll && ch >= w.channels)
        return;

    const float mid = r.getCentreY();
    const float half = r.getHeight() * 0.5f;
    const int width = (int) r.getWidth();
    const int c0 = maxOfAll ? 0 : ch;
    const int c1 = maxOfAll ? juce::jmin (w.channels, numChannels()) : ch + 1;

    g.setColour (style::grid.withAlpha (0.6f));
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
        g.setColour (style::text.withAlpha (0.16f));
        g.fillRect (x, mid - juce::jmin (1.0f, mx) * half, 1.0f, juce::jmax (1.0f, (juce::jmin (1.0f, mx) - juce::jmax (-1.0f, mn)) * half));

        // Signal traité (enveloppe + volumes)
        const float pmx = mx * gmax, pmn = mn * gmax;
        g.setColour (style::wave.withAlpha (0.75f));
        g.fillRect (x, mid - juce::jmin (1.0f, pmx) * half, 1.0f, juce::jmax (1.0f, (juce::jmin (1.0f, pmx) - juce::jmax (-1.0f, pmn)) * half));

        if (pmx > 1.0f || pmn < -1.0f)
        {
            g.setColour (style::alert);
            if (pmx > 1.0f) g.fillRect (x, r.getY(), 1.0f, 3.0f);
            if (pmn < -1.0f) g.fillRect (x, r.getBottom() - 3.0f, 1.0f, 3.0f);
            g.setColour (style::alert.withAlpha (0.06f));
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
        const int steps = juce::jlimit (1, 1000, (int) (xc - xa));
        for (int s = 0; s <= steps; ++s)
        {
            const float u = (float) s / (float) steps;
            const float y = dbToY (b.segmentDb (i, u, lo, hi, silence, cv), r);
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

    const int linked = linkedPoint (env);
    for (int i = 0; i < b.n; ++i)
    {
        const auto& p = b.pts[(size_t) i];
        const juce::Point<float> c (tToX (p.t, r), dbToY (p.db, r));
        const bool hov = (env == hoverEnv && i == hoverPoint) || (env == dragEnv && i == dragPoint) || i == linked;
        const float rad = hov ? 5.5f : 3.8f;
        g.setColour (style::background);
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
    const auto col = isGlobal ? style::global : style::channel;

    g.setColour (style::panel);
    g.fillRect (r);

    // En-tête
    g.setColour (style::panel.brighter (! isGlobal && ! chosenOnly() && proc.isChosen (lane.env - 1) ? 0.3f : lane.env == hoverEnv ? 0.12f : 0.05f));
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
        g.setColour (zero ? style::text.withAlpha (0.35f) : style::grid);
        g.drawHorizontalLine (juce::roundToInt (y), r.getX(), r.getRight());
        if (r.getHeight() > 60.0f || zero)
        {
            g.setColour (style::text.withAlpha (zero ? 0.6f : 0.35f));
            g.drawText (dbText (d, false), juce::Rectangle<float> (lane.header.getRight() - 40.0f, y - 6.0f, 36.0f, 12.0f), juce::Justification::centredRight);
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
            g.setColour (style::text.withAlpha (0.45f));
            const int every = juce::jmax (1, (int) std::ceil (12.0f / h));
            if (c % every == 0 && (c == 0 || sub.getCentreY() - 7.0f > r.getY() + 30.0f))   // ni chevauchement, ni sous le titre
                g.drawText (channelName (proc, c), juce::Rectangle<float> (lane.header.getX() + 6.0f, juce::jmax (sub.getCentreY() - 7.0f, r.getY() + 18.0f), 34.0f, 14.0f), juce::Justification::centredLeft);
            if (c > 0)
            {
                g.setColour (style::grid.withAlpha (0.5f));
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
        drawEnvelope (g, r, 0, style::global.withAlpha (0.45f), 1.2f, true, false);
    drawEnvelope (g, r, lane.env, col, 2.0f, false, true);

    // Nom de la piste
    g.setColour (style::text);
    g.setFont (juce::FontOptions (juce::jmin (12.0f, juce::jmax (9.0f, lane.header.getHeight() * 0.35f)), juce::Font::bold));
    auto nameArea = lane.header.reduced (8.0f, 2.0f);
    if (perChannel)
        g.drawText (isGlobal ? T ("Globale") : channelName (proc, lane.env - 1), nameArea.removeFromTop (juce::jmin (16.0f, nameArea.getHeight())), juce::Justification::centredLeft);
    else
        g.drawText (T ("Globale"), nameArea.removeFromTop (16.0f), juce::Justification::centredLeft);

    // Gain prévu du canal : petit repère d'écrêtage
    if (! isGlobal && predictedPeak[(size_t) (lane.env - 1)] > 1.0f)
    {
        g.setColour (style::alert);
        g.fillEllipse (lane.header.getRight() - 46.0f, lane.header.getY() + 5.0f, 6.0f, 6.0f);
    }

    g.setColour (style::grid);
    g.drawRect (r);
}

void EnvelopeView::paint (juce::Graphics& g)
{
    g.fillAll (style::background);

    const auto ls = lanes();
    if (ls.empty())
        return;

    const auto area0 = ls.front().area;
    mcd::drawRuler (g, { area0.getX(), 0.0f, area0.getWidth(), rulerH }, proc.getTimeline().viewDuration());

    // Canaux d'abord, découpés à la zone de défilement ; la globale par-dessus
    for (auto& l : ls)
    {
        juce::Graphics::ScopedSaveState save (g);
        auto clip = lanesArea();
        if (perChannel && l.env > 0 && ! chosenOnly())
            clip.removeFromTop (channelLaneHeight());
        g.reduceClipRegion (clip.toNearestInt());
        drawLane (g, l, l.env == hoverEnv);
    }

    // Ligne d'info
    auto info = getLocalBounds().toFloat().removeFromBottom (infoH).withTrimmedLeft (headerW);
    g.setFont (juce::FontOptions (12.0f));
    g.setColour (style::text.withAlpha (0.8f));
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
            const auto others = companions (lane.env).size();
            txt << envName (lane.env) << (others > 0 ? " + " + juce::String (others) + (others > 1 ? T (" canaux choisis") : T (" canal choisi")) : juce::String())
                << "   " << timeText (t * proc.getTimeline().viewDuration())
                << "   " << dbText (Bpf::pointValue (db, proc.rangeMin(), proc.rangeMax(), proc.floorIsSilence()))
                << (hoverPoint >= 0 ? T ("   (point ") + juce::String (hoverPoint + 1) + "/" + juce::String (b.n) + ")" : juce::String());
        }
    }
    else if (proc.getWaveView().bins <= 0)
    {
        txt = T ("Pas encore de forme d'onde : lancez la lecture ou la préécoute de la sélection quand la capture est armée.");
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
    alone = e.mods.isAltDown();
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
                               : env > 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor));
    repaint();
}

// Option enfoncée ou relâchée au survol : les points liés s'éteignent ou s'allument. Un geste commencé ne change pas.
void EnvelopeView::modifierKeysChanged (const juce::ModifierKeys& mods)
{
    if (dragEnv >= 0 || alone == mods.isAltDown())
        return;
    alone = mods.isAltDown();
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
    alone = e.mods.isAltDown();
    dragLane = dragEnv = dragPoint = grabbed = -1;
    freehand = false;

    if (e.position.y < rulerH && e.position.x >= headerW - 6.0f)      // règle : place le curseur
    {
        ruler.down (rulerPhase (e.position.x));
        return;
    }

    const int li = laneAt (e.position);
    if (li < 0)
        return;
    const auto lane = lanes()[(size_t) li];

    if (! lane.area.contains (e.position))
    {
        if (lane.env > 0 && ! e.mods.isPopupMenu()) chooseByClick (lane.env - 1, e.mods);
        else                                        showEnvelopeMenu (lane.env);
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
    base = working;
    auto& b = working.env[(size_t) lane.env];

    dragLane = li;
    dragEnv = lane.env;
    dragStartY = e.position.y;
    const float t = xToT (e.position.x, lane.area);
    float db = yToDb (e.position.y, lane.area);
    if (! e.mods.isCommandDown() && std::abs (e.position.y - dbToY (0.0f, lane.area)) < 5.0f)
        db = 0.0f;

    if (pt >= 0)
    {
        dragPoint = grabbed = pt;
        dragStartDb = juce::jmax (proc.rangeMin(), b.pts[(size_t) pt].db);
        proc.pushUndo();
        return;
    }

    proc.pushUndo();
    freehand = e.mods.isCommandDown();           // Cmd-glisser : dessin libre
    lastFreeT = t;
    dragPoint = b.insert (t, db);
    moveCompanions();
    dragStartDb = juce::jmax (proc.rangeMin(), db);
    commit();
}

void EnvelopeView::mouseDrag (const juce::MouseEvent& e)
{
    if (ruler.isActive())
    {
        ruler.drag (rulerPhase (e.position.x));
        return;
    }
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
        const auto others = companions (dragEnv);
        b.removeBetween (lastFreeT, t);
        for (int c : others)
            working.env[(size_t) c].removeBetween (lastFreeT, t);
        if (std::abs (tToX (t, r) - tToX (lastFreeT, r)) >= 3.0f)
        {
            dragPoint = b.insert (t, db);
            const float before = levelOf (base.env[(size_t) dragEnv], t);
            for (int c : others)                 // chaque canal garde son écart avec celui qu'on dessine
                working.env[(size_t) c].insert (t, follow (before, db, levelOf (base.env[(size_t) c], t)));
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
    moveCompanions();
    hoverEnv = dragEnv;
    hoverPoint = dragPoint;
    hoverPos = e.position;
    commit();
}

void EnvelopeView::mouseUp (const juce::MouseEvent&)
{
    if (ruler.up())
        return;
    dragLane = dragEnv = dragPoint = grabbed = -1;
    freehand = false;
    repaint();
}

void EnvelopeView::mouseDoubleClick (const juce::MouseEvent& e)
{
    alone = e.mods.isAltDown();
    const int li = laneAt (e.position);
    if (li < 0 || e.mods.isPopupMenu())
        return;
    const auto lane = lanes()[(size_t) li];
    const int pt = hitPoint (lane, e.position);
    working = proc.getEnvelopes();
    auto& b = working.env[(size_t) lane.env];
    if (pt > 0 && pt < b.n - 1)
    {
        removePoint (lane.env, pt);        // l'annulation a déjà été empilée par le clic
        commit();
    }
    else if (pt == 0 || pt == b.n - 1)
    {
        const bool first = pt == 0;                // extrémité : retour à 0 dB
        b.move (pt, 0.0f, 0.0f);
        for (int c : companions (lane.env))
        {
            auto& other = working.env[(size_t) c];
            other.move (first ? 0 : other.n - 1, 0.0f, 0.0f);
        }
        commit();
    }
}

bool EnvelopeView::keyPressed (const juce::KeyPress& k)
{
    const bool erase = k.isKeyCode (juce::KeyPress::deleteKey) || k.isKeyCode (juce::KeyPress::backspaceKey);
    if (erase && ! k.getModifiers().isCommandDown() && hoverEnv >= 0 && hoverPoint >= 0)
    {
        alone = k.getModifiers().isAltDown();
        working = proc.getEnvelopes();
        auto& b = working.env[(size_t) hoverEnv];
        if (hoverPoint > 0 && hoverPoint < b.n - 1)
        {
            proc.pushUndo();
            removePoint (hoverEnv, hoverPoint);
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
    m.addSectionHeader (groupName (env) + "  -  " + timeText (p.t * proc.getTimeline().viewDuration()) + "  " + dbText (p.db <= proc.rangeMin() ? silentDb : p.db));
    const float values[] = { 12.0f, 6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -12.0f, -24.0f };
    int id = 1;
    for (auto v : values)
        m.addItem (id++, dbText (v));
    m.addItem (50, T ("Silence (-∞)"));
    m.addSeparator();
    m.addItem (100, T ("Supprimer le point"), ! isEnd);

    juce::Component::SafePointer<EnvelopeView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, env, point, values, single = alone] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         const juce::ScopedValueSetter<bool> scope (safe->alone, single);
                         safe->working = safe->proc.getEnvelopes();
                         safe->proc.pushUndo();
                         if (r == 100) safe->removePoint (env, point);
                         else          safe->setPoint (env, point, r == 50 ? silentDb : values[r - 1]);
                         safe->commit();
                     });
}

void EnvelopeView::showEnvelopeMenu (int env)
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("Enveloppe ") + groupName (env));
    m.addItem (1, T ("Remettre à 0 dB"));
    m.addItem (2, T ("Copier"));
    m.addItem (3, T ("Coller"), clipboardValid);
    m.addItem (4, T ("Copier vers tous les canaux"));
    m.addSeparator();
    m.addItem (5, T ("Fondu d'entrée (10 %)"));
    m.addItem (6, T ("Fondu de sortie (10 %)"));
    m.addItem (7, T ("Inverser (miroir autour de 0 dB)"));
    m.addSeparator();
    m.addItem (8, T ("Remettre toutes les enveloppes à 0 dB"));

    juce::Component::SafePointer<EnvelopeView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, env, single = alone] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         const juce::ScopedValueSetter<bool> scope (safe->alone, single);
                         safe->applyToEnvelope (env, r);
                     });
}

void EnvelopeView::applyToEnvelope (int env, int operation)
{
    working = proc.getEnvelopes();
    const auto source = working.env[(size_t) env];
    if (operation == 2)
    {
        clipboardEnv = source;
        clipboardValid = true;
        return;
    }
    if (operation == 4)
    {
        for (int c = 0; c < numChannels(); ++c)
            working.channel (c) = source;
    }
    else if (operation == 8)
    {
        for (auto& e : working.env) e.reset();
    }
    else
    {
        auto targets = companions (env);           // le groupe reçoit la même opération
        targets.push_back (env);
        for (int target : targets)
        {
            auto& b = working.env[(size_t) target];
            const auto dbAt = [&] (float t)
            {
                int cur = -1;
                return toDb (b.gainAt (t, cur, proc.rangeMin(), proc.rangeMax(), true, proc.curve()));
            };
            switch (operation)
            {
                case 1: b.reset(); break;
                case 3: b = clipboardEnv; break;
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
                        if (p.db > proc.rangeMin())
                            p.db = juce::jlimit (proc.rangeMin() + 0.1f, proc.rangeMax(), -p.db);
                    }
                    break;
                default: return;
            }
        }
    }
    proc.pushUndo();
    commit();
}
