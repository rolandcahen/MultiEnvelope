#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstring>

using namespace me;

namespace
{
    constexpr double gapMs        = 400.0;   // silence d'appels au-delà duquel on considère un nouveau rendu
    constexpr int    chunk        = 256;
    constexpr size_t maxUndo      = 40;
    constexpr juce::int64 firstBinSize = 64;

    void copyEnvSet (EnvSet& dst, const EnvSet& src) noexcept
    {
        for (size_t e = 0; e < (size_t) numEnvelopes; ++e)
        {
            const int n = src.env[e].n;
            dst.env[e].n = n;
            std::copy (src.env[e].pts.begin(), src.env[e].pts.begin() + n, dst.env[e].pts.begin());
        }
    }
}

//==============================================================================
MultiEnvelopeProcessor::MultiEnvelopeProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout()),
      wMin ((size_t) (maxChannels * maxBins)),
      wMax ((size_t) (maxChannels * maxBins))
{
    pIn       = apvts.getRawParameterValue (ParamID::inGain);
    pOut      = apvts.getRawParameterValue (ParamID::outGain);
    pRangeMin = apvts.getRawParameterValue (ParamID::rangeMin);
    pRangeMax = apvts.getRawParameterValue (ParamID::rangeMax);
    pFloor    = apvts.getRawParameterValue (ParamID::floorOff);
    pCurve    = apvts.getRawParameterValue (ParamID::curve);
    pEnvOn    = apvts.getRawParameterValue (ParamID::envOn);
    pTimeBase = apvts.getRawParameterValue (ParamID::timeBase);

    for (auto& v : wMin) v.store (0.0f);
    for (auto& v : wMax) v.store (0.0f);
    for (auto* arr : { &inPeak, &outPeak, &outHold })
        for (auto& p : *arr) p.store (0.0f);

    copyEnvSet (sharedEnv, uiEnv);
    copyEnvSet (audioEnv, uiEnv);

    static std::atomic<int> counter { 0 };
    instanceId = ++counter;
    if (getDiagnosticMarker().existsAsFile())
    {
        setDiagnostics (true);
        diag (dCreate, "create");
    }
}

MultiEnvelopeProcessor::~MultiEnvelopeProcessor()
{
    diagTimer.stopTimer();
    flushDiagnostics();
}

juce::AudioProcessorValueTreeState::ParameterLayout MultiEnvelopeProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto db = AudioParameterFloatAttributes().withLabel ("dB");

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::inGain, 1 }, "Input",
                                                       NormalisableRange<float> (-48.0f, 24.0f, 0.1f), 0.0f, db));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::outGain, 1 }, "Output",
                                                       NormalisableRange<float> (-48.0f, 24.0f, 0.1f), 0.0f, db));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::rangeMin, 1 }, "Range Min",
                                                       NormalisableRange<float> (-120.0f, -6.0f, 1.0f), -36.0f, db));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::rangeMax, 1 }, "Range Max",
                                                       NormalisableRange<float> (0.0f, 48.0f, 1.0f), 24.0f, db));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::floorOff, 1 }, "Floor = Silence", true));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::curve, 1 }, "Curve",
                                                        StringArray { "Lineaire dB", "Douce" }, 0));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::envOn, 1 }, "Envelope On", true));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::timeBase, 1 }, "Time Base",
                                                        StringArray { "Rendu", "Timeline" }, 0));
    return layout;
}

//==============================================================================
bool MultiEnvelopeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return ! in.isDisabled() && in.size() == out.size() && in.size() >= 1 && in.size() <= maxChannels;
}

void MultiEnvelopeProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    numCh = juce::jmin (maxChannels, getTotalNumInputChannels());
    inSmooth.reset (sampleRate, 0.02);
    outSmooth.reset (sampleRate, 0.02);
    inSmooth.setCurrentAndTargetValue (inGainLinear());
    outSmooth.setCurrentAndTargetValue (outGainLinear());
    restartRequested = true;
    hostTimeMoving = false;
    diag (dPrepare, "prepare");
}

void MultiEnvelopeProcessor::reset()
{
    restartRequested = true;
    hostTimeMoving = false;
    diag (dReset, "reset");
}

void MultiEnvelopeProcessor::onStart()
{
    position = 0;
    cursors.fill (0);

    const auto st = (CaptureState) captureState.load();
    if (st == CaptureState::recording)
    {
        finishCapture();
    }
    else if (st == CaptureState::armed)
    {
        capChannels = numCh.load();
        capBins = 0;
        recBins = 0;
        recBinSize = firstBinSize;
        capBinSize = recBinSize;
        capTotal = 0;
        capSampleRate = sr;
        accCount = 0;
        accMin.fill (0.0f);
        accMax.fill (0.0f);
        captureState = (int) CaptureState::recording;
    }
}

void MultiEnvelopeProcessor::captureBlock (const juce::AudioBuffer<float>& buf, int nCh, int n)
{
    nCh = juce::jmin (nCh, capChannels.load());
    for (int s = 0; s < n; ++s)
    {
        for (int c = 0; c < nCh; ++c)
        {
            const float x = buf.getSample (c, s);
            accMin[(size_t) c] = juce::jmin (accMin[(size_t) c], x);
            accMax[(size_t) c] = juce::jmax (accMax[(size_t) c], x);
        }

        if (++accCount >= recBinSize)
        {
            if (recBins >= maxBins)
            {
                // Plus de place : on fusionne les cases deux à deux (résolution / 2)
                for (int b = 0; b < maxBins / 2; ++b)
                    for (int c = 0; c < nCh; ++c)
                    {
                        const size_t base = (size_t) (c * maxBins);
                        const float mn = juce::jmin (wMin[base + (size_t) (2 * b)].load(), wMin[base + (size_t) (2 * b + 1)].load());
                        const float mx = juce::jmax (wMax[base + (size_t) (2 * b)].load(), wMax[base + (size_t) (2 * b + 1)].load());
                        wMin[base + (size_t) b].store (mn, std::memory_order_relaxed);
                        wMax[base + (size_t) b].store (mx, std::memory_order_relaxed);
                    }
                recBins = maxBins / 2;
                recBinSize *= 2;
                capBinSize = recBinSize;
            }

            for (int c = 0; c < nCh; ++c)
            {
                wMin[(size_t) (c * maxBins + recBins)].store (accMin[(size_t) c], std::memory_order_relaxed);
                wMax[(size_t) (c * maxBins + recBins)].store (accMax[(size_t) c], std::memory_order_relaxed);
                accMin[(size_t) c] = accMax[(size_t) c] = 0.0f;
            }
            ++recBins;
            capBins = recBins;
            accCount = 0;
        }
    }
    capTotal = capTotal.load() + n;
}

void MultiEnvelopeProcessor::finishCapture()
{
    if (accCount > 0 && recBins < maxBins)
    {
        for (int c = 0; c < capChannels.load(); ++c)
        {
            wMin[(size_t) (c * maxBins + recBins)].store (accMin[(size_t) c]);
            wMax[(size_t) (c * maxBins + recBins)].store (accMax[(size_t) c]);
        }
        ++recBins;
        capBins = recBins;
        accCount = 0;
    }

    const auto total = capTotal.load();
    if (total > 0 && capSampleRate.load() > 0.0)
        durationSec = (double) total / capSampleRate.load();

    captureState = (int) CaptureState::idle;
    autoArmed = false;
    ++uiStamp;
    if (diagOn.load())
    {
        DiagEvent e;
        e.wallMs = juce::Time::getMillisecondCounterHiRes(); e.kind = dCaptureEnd; e.position = position; e.capture = captureState.load();
        std::strncpy (e.reason, "capture", sizeof (e.reason) - 1);
        std::snprintf (e.info, sizeof (e.info), "echantillons captures=%lld duree=%.4fs", (long long) total, durationSec.load());
        diag (e);
    }
}

void MultiEnvelopeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n   = buffer.getNumSamples();
    const int nCh = juce::jmin (maxChannels, getTotalNumInputChannels(), buffer.getNumChannels());
    numCh = nCh;

    for (int c = nCh; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);
    if (n == 0)
        return;

    // --- Détection d'un nouveau départ (rendu, lecture) -----------------------
    const double now  = juce::Time::getMillisecondCounterHiRes();
    const double prev = lastCallMs.exchange (now);
    const char* reason = nullptr;
    if (restartRequested.exchange (false)) reason = "restart";
    else if (now - prev > gapMs)           reason = "gap";

    DiagEvent de;
    bool hostKnown = false, hostPlaying = false, hostHasTime = false;
    double hostSec = 0.0;
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            hostKnown = true;
            hostPlaying = pos->getIsPlaying();
            if (auto ts = pos->getTimeInSeconds())        { hostSec = *ts; hostHasTime = true; }
            else if (auto tsmp = pos->getTimeInSamples()) { hostSec = (double) *tsmp / sr; hostHasTime = true; }
            de.looping = pos->getIsLooping();
            if (auto lp = pos->getLoopPoints()) { de.hasLoop = true; de.loopStart = lp->ppqStart; de.loopEnd = lp->ppqEnd; }
            if (auto b = pos->getBpm()) de.bpm = *b;
        }
    }
    if (hostKnown)
    {
        if (hostPlaying && ! wasPlaying && reason == nullptr)
            reason = "play";
        if (! hostPlaying && wasPlaying && getCaptureState() == CaptureState::recording)
            finishCapture();
        wasPlaying = hostPlaying;
    }

    // Saut de la position de l'hôte (préécoute en boucle, clic ailleurs) : nouveau départ.
    // On ne s'y fie que si la position avançait normalement au bloc précédent.
    // Position de l'hôte : si elle n'a pas bougé depuis le bloc précédent (Audition la met à jour
    // un bloc sur deux), on l'extrapole à partir du bloc précédent.
    if (hostHasTime)
    {
        hostEst = (hostSec == prevRawHost) ? hostEst + (double) lastBlockN / sr : hostSec;
        prevRawHost = hostSec;
    }

    if (hostHasTime)
    {
        const double expected = lastHostSec + (double) lastBlockN / sr;
        if (hostTimeMoving && reason == nullptr && std::abs (hostSec - expected) > juce::jmax (0.02, 2.0 * n / sr))
            reason = hostSec < lastHostSec ? "loop" : "jump";
        const double delta = hostSec - lastHostSec;
        hostTimeMoving = delta > 0.0 && delta < 1.0;
        lastHostSec = hostSec;
    }
    else
    {
        hostTimeMoving = false;
    }
    lastBlockN = n;

    // Passage en rendu hors temps réel (ou retour au temps réel) : nouveau départ
    const bool nonRT = isNonRealtime();
    if (nonRT != lastNonRealtime && reason == nullptr)
        reason = nonRT ? "offline" : "realtime";
    lastNonRealtime = nonRT;

    const bool start = reason != nullptr;
    if (start)
    {
        const bool wasArmed = getCaptureState() == CaptureState::armed;
        onStart();
        if (wasArmed)
            capHostStart = hostHasTime ? hostSec : 0.0;
        if (diagOn.load (std::memory_order_relaxed))
        {
            DiagEvent se;
            se.wallMs = now; se.kind = dStart; se.position = 0; se.capture = captureState.load();
            std::strncpy (se.reason, reason, sizeof (se.reason) - 1);
            summarize (se.info, sizeof (se.info), audioEnv);
            diag (se);
        }
    }



    // --- Mise à jour des enveloppes (sans blocage) -----------------------------
    if (const int v = envVersion.load(); v != audioEnvVersion)
    {
        const juce::SpinLock::ScopedTryLockType tl (envLock);
        if (tl.isLocked())
        {
            copyEnvSet (audioEnv, sharedEnv);
            audioEnvVersion = v;
        }
    }

    // --- Capture : signal brut, avant tout traitement --------------------------
    const bool recording = getCaptureState() == CaptureState::recording;
    if (recording)
        captureBlock (buffer, nCh, n);

    // --- Volume d'entrée -----------------------------------------------------------
    inSmooth.setTargetValue (inGainLinear());
    if (inSmooth.isSmoothing())
    {
        const float g0 = inSmooth.getCurrentValue();
        inSmooth.skip (n);
        for (int c = 0; c < nCh; ++c) buffer.applyGainRamp (c, 0, n, g0, inSmooth.getCurrentValue());
    }
    else if (inSmooth.getTargetValue() != 1.0f)
    {
        for (int c = 0; c < nCh; ++c) buffer.applyGain (c, 0, n, inSmooth.getTargetValue());
    }

    for (int c = 0; c < nCh; ++c)
    {
        const float pk = buffer.getMagnitude (c, 0, n);
        auto& p = inPeak[(size_t) c];
        if (pk > p.load (std::memory_order_relaxed)) p.store (pk, std::memory_order_relaxed);
    }

    // --- Enveloppes -------------------------------------------------------------------
    const double dur = juce::jmax (0.001, durationSec.load());
    // Mode Timeline : seulement quand le transport de l'hôte joue. Pendant un rendu destructif
    // (Audition « Appliquer »), l'hôte annonce l'arrêt et une position figée : on prend alors
    // le compteur interne, remis à zéro au début du rendu.
    const bool useHost = pTimeBase->load() > 0.5f && hostHasTime && hostKnown && hostPlaying;
    const double t0 = useHost ? (hostEst - capHostStart.load()) / dur
                              : (double) position / (dur * sr);
    const double dt = 1.0 / (dur * sr);
    playPos = (float) t0;

    if (pEnvOn->load() > 0.5f)   // l'enveloppe s'applique aussi pendant une capture
    {
        const float lo = pRangeMin->load(), hi = pRangeMax->load();
        const bool silence = floorIsSilence();
        const auto cv = curve();
        std::array<float, chunk> gg;

        for (int off = 0; off < n; off += chunk)
        {
            const int len = juce::jmin (chunk, n - off);
            const auto& genv = audioEnv.global();
            const bool gFlat = genv.isFlatZero();

            for (int s = 0; s < len; ++s)
                gg[(size_t) s] = gFlat ? 1.0f : genv.gainAt ((float) (t0 + dt * (off + s)), cursors[0], lo, hi, silence, cv);

            for (int c = 0; c < nCh; ++c)
            {
                auto* d = buffer.getWritePointer (c, off);
                const auto& cenv = audioEnv.channel (c);
                if (cenv.isFlatZero())
                {
                    if (! gFlat)
                        juce::FloatVectorOperations::multiply (d, gg.data(), len);
                }
                else
                {
                    auto& cur = cursors[(size_t) c + 1];
                    for (int s = 0; s < len; ++s)
                        d[s] *= gg[(size_t) s] * cenv.gainAt ((float) (t0 + dt * (off + s)), cur, lo, hi, silence, cv);
                }
            }
        }
    }
    position += n;

    // --- Volume de sortie + mesures ---------------------------------------------
    outSmooth.setTargetValue (outGainLinear());
    if (outSmooth.isSmoothing())
    {
        const float g0 = outSmooth.getCurrentValue();
        outSmooth.skip (n);
        for (int c = 0; c < nCh; ++c) buffer.applyGainRamp (c, 0, n, g0, outSmooth.getCurrentValue());
    }
    else if (outSmooth.getTargetValue() != 1.0f)
    {
        for (int c = 0; c < nCh; ++c) buffer.applyGain (c, 0, n, outSmooth.getTargetValue());
    }

    float blockOutPeak = 0.0f;
    for (int c = 0; c < nCh; ++c)
    {
        const float pk = buffer.getMagnitude (c, 0, n);
        blockOutPeak = juce::jmax (blockOutPeak, pk);
        auto& p = outPeak[(size_t) c];
        if (pk > p.load (std::memory_order_relaxed)) p.store (pk, std::memory_order_relaxed);
        auto& h = outHold[(size_t) c];
        if (pk > h.load (std::memory_order_relaxed)) h.store (pk, std::memory_order_relaxed);
    }

    if (diagOn.load (std::memory_order_relaxed))
    {
        de.wallMs = now;
        de.kind = dBlock;
        de.n = n;
        de.nonRealtime = isNonRealtime();
        de.hostKnown = hostKnown;
        de.playing = hostPlaying;
        de.hasTime = hostHasTime;
        de.hostSec = hostSec;
        de.position = position - n;
        de.capture = captureState.load();
        de.t = (float) t0;
        de.outPeak = blockOutPeak;
        diag (de);
    }
}

void MultiEnvelopeProcessor::resetClip (int ch) noexcept
{
    if (juce::isPositiveAndBelow (ch, maxChannels))
        outHold[(size_t) ch].store (0.0f);
}

//==============================================================================
void MultiEnvelopeProcessor::setEnvelopes (const EnvSet& e, bool push)
{
    if (push)
        pushUndo();
    copyEnvSet (uiEnv, e);
    {
        const juce::SpinLock::ScopedLockType sl (envLock);
        copyEnvSet (sharedEnv, uiEnv);
    }
    ++envVersion;
}

void MultiEnvelopeProcessor::pushUndo()
{
    undoStack.push_back (uiEnv);
    if (undoStack.size() > maxUndo)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
}

bool MultiEnvelopeProcessor::undo()
{
    if (undoStack.empty())
        return false;
    redoStack.push_back (uiEnv);
    auto e = undoStack.back();
    undoStack.pop_back();
    setEnvelopes (e, false);
    return true;
}

bool MultiEnvelopeProcessor::redo()
{
    if (redoStack.empty())
        return false;
    undoStack.push_back (uiEnv);
    auto e = redoStack.back();
    redoStack.pop_back();
    setEnvelopes (e, false);
    return true;
}

//==============================================================================
void MultiEnvelopeProcessor::armCapture()
{
    autoArmed = false;
    captureState = (int) CaptureState::armed;
}

void MultiEnvelopeProcessor::cancelAutoArm()
{
    if (autoArmed.exchange (false))
    {
        int expected = (int) CaptureState::armed;
        captureState.compare_exchange_strong (expected, (int) CaptureState::idle);
    }
}

void MultiEnvelopeProcessor::stopCapture()
{
    const auto st = getCaptureState();
    if (st == CaptureState::armed)
    {
        autoArmed = false;
        captureState = (int) CaptureState::idle;
    }
    else if (st == CaptureState::recording)
    {
        // Le prochain bloc audio verra un "départ" et finalisera la capture ; si l'audio
        // est déjà arrêté, on finalise ici.
        if (! isRendering())
            finishCapture();
        else
            restartRequested = true;
    }
}

void MultiEnvelopeProcessor::clearCapture()
{
    if (getCaptureState() == CaptureState::recording)
        return;
    capChannels = 0;
    capBins = 0;
    capTotal = 0;
    ++uiStamp;
}

MultiEnvelopeProcessor::WaveView MultiEnvelopeProcessor::getWaveView() const noexcept
{
    WaveView w;
    w.channels = capChannels.load();
    w.bins = capBins.load();
    w.binSize = capBinSize.load();
    w.totalSamples = capTotal.load();
    w.sampleRate = capSampleRate.load();
    return w;
}

juce::String MultiEnvelopeProcessor::getChannelName (int ch) const
{
    juce::String s (ch + 1);
    if (auto* bus = getBus (true, 0))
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

//==============================================================================
juce::ValueTree MultiEnvelopeProcessor::envToTree() const
{
    juce::ValueTree t ("ENVELOPES");
    t.setProperty ("duration", durationSec.load(), nullptr);
    for (int e = 0; e < numEnvelopes; ++e)
    {
        const auto& b = uiEnv.env[(size_t) e];
        if (e > 0 && b.isFlatZero())
            continue;
        juce::ValueTree c ("ENV");
        c.setProperty ("index", e, nullptr);   // 0 = globale, 1..16 = canaux
        c.setProperty ("points", b.toString(), nullptr);
        t.appendChild (c, nullptr);
    }
    return t;
}

void MultiEnvelopeProcessor::envFromTree (const juce::ValueTree& t)
{
    if (! t.isValid())
        return;
    EnvSet e;
    for (const auto& c : t)
    {
        const int idx = c["index"];
        if (c.hasType ("ENV") && juce::isPositiveAndBelow (idx, numEnvelopes))
            e.env[(size_t) idx].fromString (c["points"].toString());
    }
    if (t.hasProperty ("duration"))
        setDurationSeconds ((double) t["duration"]);
    setEnvelopes (e, false);
}

juce::ValueTree MultiEnvelopeProcessor::captureToTree() const
{
    juce::ValueTree t ("CAPTURE");
    const auto w = getWaveView();
    if (w.channels <= 0 || w.bins <= 0)
        return t;

    t.setProperty ("channels", w.channels, nullptr);
    t.setProperty ("bins", w.bins, nullptr);
    t.setProperty ("binSize", (juce::int64) w.binSize, nullptr);
    t.setProperty ("total", (juce::int64) w.totalSamples, nullptr);
    t.setProperty ("sampleRate", w.sampleRate, nullptr);
    t.setProperty ("hostStart", capHostStart.load(), nullptr);

    juce::MemoryOutputStream mo;
    for (int c = 0; c < w.channels; ++c)
        for (int b = 0; b < w.bins; ++b)
        {
            mo.writeShort ((short) juce::jlimit (-32767, 32767, juce::roundToInt (juce::jlimit (-4.0f, 4.0f, binMin (c, b)) * 8191.0f)));
            mo.writeShort ((short) juce::jlimit (-32767, 32767, juce::roundToInt (juce::jlimit (-4.0f, 4.0f, binMax (c, b)) * 8191.0f)));
        }
    t.setProperty ("data", mo.getMemoryBlock().toBase64Encoding(), nullptr);
    return t;
}

void MultiEnvelopeProcessor::captureFromTree (const juce::ValueTree& t)
{
    if (! t.isValid() || ! t.hasProperty ("data") || getCaptureState() == CaptureState::recording)
        return;

    const int ch = juce::jlimit (0, maxChannels, (int) t["channels"]);
    const int bins = juce::jlimit (0, maxBins, (int) t["bins"]);
    juce::MemoryBlock mb;
    if (! mb.fromBase64Encoding (t["data"].toString()) || mb.getSize() < (size_t) (ch * bins * 4))
        return;

    juce::MemoryInputStream mi (mb, false);
    for (int c = 0; c < ch; ++c)
        for (int b = 0; b < bins; ++b)
        {
            wMin[(size_t) (c * maxBins + b)].store ((float) mi.readShort() / 8191.0f);
            wMax[(size_t) (c * maxBins + b)].store ((float) mi.readShort() / 8191.0f);
        }

    capBinSize = (juce::int64) t["binSize"];
    capTotal = (juce::int64) t["total"];
    capSampleRate = (double) t["sampleRate"];
    capHostStart = (double) t["hostStart"];
    capBins = bins;
    capChannels = ch;
}

void MultiEnvelopeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree root ("MULTIENVELOPE");
    root.setProperty ("version", 1, nullptr);
    root.appendChild (apvts.copyState(), nullptr);
    root.appendChild (envToTree(), nullptr);
    root.appendChild (captureToTree(), nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary (*xml, destData);
}

void MultiEnvelopeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    auto root = juce::ValueTree::fromXml (*xml);
    if (! root.hasType ("MULTIENVELOPE"))
        return;

    auto params = root.getChildWithName (apvts.state.getType());
    if (params.isValid())
        apvts.replaceState (params);

    envFromTree (root.getChildWithName ("ENVELOPES"));
    captureFromTree (root.getChildWithName ("CAPTURE"));
    bool drawn = false;
    for (auto& b : uiEnv.env) drawn = drawn || ! b.isFlatZero();
    if (getWaveView().bins > 0 || drawn)
        cancelAutoArm();            // capture déjà faite ou enveloppes dessinées : ne pas réarmer

    if (diagOn.load())
    {
        DiagEvent e;
        e.wallMs = juce::Time::getMillisecondCounterHiRes(); e.kind = dState; e.capture = captureState.load();
        std::strncpy (e.reason, "setState", sizeof (e.reason) - 1);
        summarize (e.info, sizeof (e.info), uiEnv);
        diag (e);
    }
    undoStack.clear();
    redoStack.clear();
    ++uiStamp;
}

bool MultiEnvelopeProcessor::saveEnvelopeFile (const juce::File& f) const
{
    if (auto xml = envToTree().createXml())
        return xml->writeTo (f);
    return false;
}

bool MultiEnvelopeProcessor::loadEnvelopeFile (const juce::File& f)
{
    auto xml = juce::XmlDocument::parse (f);
    if (xml == nullptr)
        return false;
    auto t = juce::ValueTree::fromXml (*xml);
    if (! t.hasType ("ENVELOPES"))
        return false;
    pushUndo();
    envFromTree (t);
    ++uiStamp;
    return true;
}

//==============================================================================
void MultiEnvelopeProcessor::diag (DiagEvent e) noexcept
{
    if (! diagOn.load (std::memory_order_relaxed))
        return;
    const auto w = diagWrite.load (std::memory_order_relaxed);
    if (w - diagRead >= (juce::uint32) diagSize)    // plein : on perd l'événement
        return;
    diagRing[(size_t) (w % (juce::uint32) diagSize)] = e;
    diagWrite.store (w + 1, std::memory_order_release);
}

void MultiEnvelopeProcessor::diag (int kind, const char* reason) noexcept
{
    DiagEvent e;
    e.wallMs = juce::Time::getMillisecondCounterHiRes();
    e.kind = kind;
    e.position = position;
    e.capture = captureState.load();
    e.t = playPos.load();
    std::strncpy (e.reason, reason, sizeof (e.reason) - 1);
    diag (e);
}

void MultiEnvelopeProcessor::summarize (char* dst, size_t len, const EnvSet& e) const noexcept
{
    int drawnCh = 0;
    for (int c = 0; c < maxChannels; ++c)
        if (! e.channel (c).isFlatZero()) ++drawnCh;
    float gmin = 1000.0f, gmax = -1000.0f;
    for (int i = 0; i < e.global().n; ++i)
    {
        gmin = juce::jmin (gmin, e.global().pts[(size_t) i].db);
        gmax = juce::jmax (gmax, e.global().pts[(size_t) i].db);
    }
    std::snprintf (dst, len, "ch=%d sr=%.0f duree=%.3fs plage=%.0f/%.0f entree=%.1f sortie=%.1f env=%s courbe=%d plancher=%d temps=%d globale:%d pts [%.1f..%.1f dB] canaux dessines=%d",
                   numCh.load(), sr, durationSec.load(), pRangeMin->load(), pRangeMax->load(), pIn->load(), pOut->load(),
                   pEnvOn->load() > 0.5f ? "on" : "OFF", (int) pCurve->load(), (int) pFloor->load(), (int) pTimeBase->load(),
                   e.global().n, gmin, gmax, drawnCh);
}

juce::File MultiEnvelopeProcessor::getDiagnosticFile() const
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Multi Envelope Presets").getChildFile ("Multi Envelope diagnostic.txt");
}

void MultiEnvelopeProcessor::setDiagnostics (bool on)
{
    if (on == diagOn.load())
        return;
    if (on)
    {
        diagRead = diagWrite.load();
        auto f = getDiagnosticFile();
        f.getParentDirectory().createDirectory();
        juce::String head;
        head << "\n===== instance #" << instanceId << " | " << juce::Time::getCurrentTime().toString (true, true, true, true)
             << " | hote : " << juce::PluginHostType().getHostDescription()
             << " | " << getWrapperTypeDescription (wrapperType)
             << " | canaux : " << getTotalNumInputChannels()
             << " | sr : " << sr << " | duree : " << durationSec.load() << " s\n"
             << "inst kind      wall(ms)    n     nonRT host play time(s)      loop  loop ppq        bpm     pos(samples) capture  t(env)   crete sortie\n";
        f.appendText (head);
        getDiagnosticMarker().create();
        diagOn = true;
        diagTimer.startTimer (250);
    }
    else
    {
        flushDiagnostics();
        getDiagnosticMarker().deleteFile();
        diagOn = false;
        diagTimer.stopTimer();
    }
}

void MultiEnvelopeProcessor::flushDiagnostics()
{
    const auto w = diagWrite.load (std::memory_order_acquire);
    if (w == diagRead)
        return;

    static const char* kinds[] = { "block", "PREPARE", "RESET", "START", "CAPT-END", "CREATE", "STATE" };
    static const char* caps[]  = { "idle", "armed", "rec" };
    juce::String out;
    for (; diagRead != w; ++diagRead)
    {
        const auto& e = diagRing[(size_t) (diagRead % (juce::uint32) diagSize)];
        out << ("#" + juce::String (instanceId)).paddedRight (' ', 5)
            << juce::String (kinds[juce::jlimit (0, 6, e.kind)]).paddedRight (' ', 9)
            << juce::String (e.wallMs, 1).paddedLeft (' ', 11) << " ";
        if (e.kind == dBlock)
        {
            out << juce::String (e.n).paddedLeft (' ', 5) << " "
                << (e.nonRealtime ? "  yes" : "   no") << " "
                << (e.hostKnown ? " yes" : "  no") << " "
                << (e.playing ? " yes" : "  no") << " "
                << (e.hasTime ? juce::String (e.hostSec, 6) : juce::String ("-")).paddedLeft (' ', 13) << " "
                << (e.looping ? "  yes" : "   no") << " "
                << (e.hasLoop ? juce::String (e.loopStart, 3) + "-" + juce::String (e.loopEnd, 3) : juce::String ("-")).paddedLeft (' ', 15) << " "
                << juce::String (e.bpm, 1).paddedLeft (' ', 7) << " ";
        }
        else
        {
            out << "reason=" << e.reason << "  t=" << juce::String (e.t, 4) << " ";
        }
        out << juce::String (e.position).paddedLeft (' ', 14) << " " << juce::String (caps[juce::jlimit (0, 2, e.capture)]).paddedRight (' ', 6);
        if (e.kind == dBlock)
            out << juce::String (e.t, 4).paddedLeft (' ', 8) << "  " << juce::String (juce::Decibels::gainToDecibels (e.outPeak, -120.0f), 1).paddedLeft (' ', 6) << " dBFS";
        if (e.info[0] != 0)
            out << "  | " << e.info;
        out << "\n";
    }
    getDiagnosticFile().appendText (out);
}

//==============================================================================
juce::AudioProcessorEditor* MultiEnvelopeProcessor::createEditor()
{
    return new MultiEnvelopeEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MultiEnvelopeProcessor();
}
