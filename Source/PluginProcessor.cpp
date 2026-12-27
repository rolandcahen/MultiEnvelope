#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace me;

namespace
{
    constexpr int chunk = 256;

    // Applique un gain lissé à un canal ; ne fait rien à 0 dB pour rester transparent au bit près
    void applySmoothed (juce::AudioBuffer<float>& b, int ch, int n, float from, float to) noexcept
    {
        if (from != to)        b.applyGainRamp (ch, 0, n, from, to);
        else if (to != 1.0f)   b.applyGain (ch, 0, n, to);
    }

    std::pair<float, float> advanceSmoothed (juce::SmoothedValue<float>& s, float target, int n) noexcept
    {
        s.setTargetValue (target);
        const float from = s.getCurrentValue();
        return { from, s.isSmoothing() ? s.skip (n) : from };
    }
}

//==============================================================================
MultiEnvelopeProcessor::MultiEnvelopeProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pIn       = apvts.getRawParameterValue (ParamID::inGain);
    pOut      = apvts.getRawParameterValue (ParamID::outGain);
    pRangeMin = apvts.getRawParameterValue (ParamID::rangeMin);
    pRangeMax = apvts.getRawParameterValue (ParamID::rangeMax);
    pFloor    = apvts.getRawParameterValue (ParamID::floorOff);
    pCurve    = apvts.getRawParameterValue (ParamID::curve);
    pEnvOn    = apvts.getRawParameterValue (ParamID::envOn);
    pTimeBase = apvts.getRawParameterValue (ParamID::timeBase);
    for (int c = 0; c < maxChannels; ++c)
        pChannel[(size_t) c] = apvts.getRawParameterValue (ParamID::channelGain (c));

    if (log.wasLeftEnabled())
    {
        setDiagnostics (true);
        log.push (DiagnosticLog::create, "create", timeline);
    }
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
    // Les deux premières sont celles de la 1.1, gardées pour que les anciennes sessions sonnent pareil
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::curve, 1 }, "Curve",
                                                        StringArray { "Lineaire dB (1.1)", "Douce (1.1)", "Droites", "Lineaire", "Exponentielle", "Spline" },
                                                        (int) Curve::straight));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::envOn, 1 }, "Envelope On", true));
    // "Auto" est ajouté à la fin : les sessions existantes gardent leur réglage
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::timeBase, 1 }, "Time Base",
                                                        StringArray { "Rendu", "Timeline", "Auto" }, 2));

    // Ajoutés en 1.1
    for (int c = 0; c < maxChannels; ++c)
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::channelGain (c), 2 }, "Gain " + String (c + 1),
                                                           NormalisableRange<float> (channelGainMin, channelGainMax, 0.1f), 0.0f, db));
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
    const auto start = [sampleRate] (juce::SmoothedValue<float>& s, float v)
    {
        s.reset (sampleRate, 0.02);
        s.setCurrentAndTargetValue (v);
    };
    start (inSmooth, inGainLinear());
    start (outSmooth, outGainLinear());
    for (int c = 0; c < maxChannels; ++c)
        start (channelSmooth[(size_t) c], channelGainLinear (c));

    timeline.prepare();
    log.push (DiagnosticLog::prepare, "prepare", timeline);
}

void MultiEnvelopeProcessor::reset()
{
    timeline.prepare();
    log.push (DiagnosticLog::reset, "reset", timeline);
}

void MultiEnvelopeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n   = buffer.getNumSamples();
    const int nCh = juce::jmin (maxChannels, getTotalNumInputChannels(), buffer.getNumChannels());

    for (int c = nCh; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);
    if (n == 0)
        return;

    // --- Position dans la sélection, capture du signal d'origine ----------------
    const char* startReason = nullptr;
    const auto onStart = [&] (const char* reason)
    {
        startReason = reason;
        if (log.isEnabled())
        {
            char info[220] {};
            summarize (info, sizeof (info), audioEnv);
            log.push (DiagnosticLog::start, reason, timeline, info);
        }
    };
    const auto onCaptureEnd = [this]
    {
        if (log.isEnabled())
        {
            char info[220] {};
            std::snprintf (info, sizeof (info), "echantillons captures=%lld duree=%.4fs",
                           (long long) timeline.capture.getView().totalSamples, timeline.getDuration());
            log.push (DiagnosticLog::captureEnd, "capture", timeline, info);
        }
    };
    auto phase = timeline.advance (buffer, nCh, getPlayHead(), sr, isNonRealtime(),
                                         (TimeBase) juce::roundToInt (pTimeBase->load()), onStart, onCaptureEnd);
    if (replay.process (buffer, nCh, sr, isNonRealtime(), phase, startReason) != nullptr)
        cursors.fill (0);

    // --- Mise à jour des enveloppes (sans blocage) -----------------------------
    if (const int v = envVersion.load(); v != audioEnvVersion)
    {
        const juce::SpinLock::ScopedTryLockType tl (envLock);
        if (tl.isLocked())
        {
            audioEnv.copyPointsFrom (sharedEnv);
            audioEnvVersion = v;
        }
    }

    // --- Volume d'entrée ----------------------------------------------------------
    const auto [in0, in1] = advanceSmoothed (inSmooth, inGainLinear(), n);
    for (int c = 0; c < nCh; ++c)
    {
        applySmoothed (buffer, c, n, in0, in1);
        levels.input (c, buffer.getMagnitude (c, 0, n));
    }

    // --- Dynamique : s'applique aussi pendant une capture ---------------------------
    if (envelopesOn())
        applyEnvelopes (buffer, nCh, phase);

    // --- Statique : volume de chaque canal, puis de sortie --------------------------
    const auto [out0, out1] = advanceSmoothed (outSmooth, outGainLinear(), n);
    float blockPeak = 0.0f;
    for (int c = 0; c < nCh; ++c)
    {
        const auto [g0, g1] = advanceSmoothed (channelSmooth[(size_t) c], channelGainLinear (c), n);
        applySmoothed (buffer, c, n, g0, g1);
        applySmoothed (buffer, c, n, out0, out1);

        const float pk = buffer.getMagnitude (c, 0, n);
        levels.output (c, pk);
        blockPeak = juce::jmax (blockPeak, pk);
    }

    if (log.isEnabled())
    {
        DiagnosticLog::Event e;
        e.host = timeline.lastBlock();
        e.position = timeline.getPosition() - n;
        e.numSamples = n;
        e.capture = timeline.capture.getState();
        e.phase = (float) phase.start;
        e.outPeak = blockPeak;
        log.push (e);
    }
}

void MultiEnvelopeProcessor::applyEnvelopes (juce::AudioBuffer<float>& buffer, int nCh, const SelectionTimeline::Phase& phase) noexcept
{
    const int n = buffer.getNumSamples();
    const float lo = rangeMin(), hi = rangeMax();
    const bool silence = floorIsSilence();
    const auto cv = curve();
    const auto& global = audioEnv.global();
    const bool globalFlat = global.isFlatZero();
    std::array<float, chunk> gg;

    std::array<bool, maxChannels> flat;
    for (int c = 0; c < nCh; ++c)
        flat[(size_t) c] = audioEnv.channel (c).isFlatZero();

    for (int off = 0; off < n; off += chunk)
    {
        const int len = juce::jmin (chunk, n - off);
        for (int s = 0; s < len; ++s)
            gg[(size_t) s] = globalFlat ? 1.0f : global.gainAt ((float) phase.at (off + s), cursors[0], lo, hi, silence, cv);

        for (int c = 0; c < nCh; ++c)
        {
            auto* d = buffer.getWritePointer (c, off);
            if (flat[(size_t) c])
            {
                if (! globalFlat)
                    juce::FloatVectorOperations::multiply (d, gg.data(), len);
                continue;
            }
            const auto& env = audioEnv.channel (c);
            auto& cursor = cursors[(size_t) c + 1];
            for (int s = 0; s < len; ++s)
                d[s] *= gg[(size_t) s] * env.gainAt ((float) phase.at (off + s), cursor, lo, hi, silence, cv);
        }
    }
}

//==============================================================================
void MultiEnvelopeProcessor::setEnvelopes (const EnvSet& e, bool push)
{
    if (push)
        pushUndo();
    uiEnv.copyPointsFrom (e);
    {
        const juce::SpinLock::ScopedLockType sl (envLock);
        sharedEnv.copyPointsFrom (uiEnv);
    }
    ++envVersion;
}

bool MultiEnvelopeProcessor::undo()
{
    auto e = uiEnv;
    if (! history.undo (e))
        return false;
    setEnvelopes (e, false);
    return true;
}

bool MultiEnvelopeProcessor::redo()
{
    auto e = uiEnv;
    if (! history.redo (e))
        return false;
    setEnvelopes (e, false);
    return true;
}

//==============================================================================
juce::ValueTree MultiEnvelopeProcessor::envToTree() const
{
    juce::ValueTree t ("ENVELOPES");
    t.setProperty ("duration", getDurationSeconds(), nullptr);
    for (int e = 0; e < numEnvelopes; ++e)
    {
        const auto& b = uiEnv.env[(size_t) e];
        if (e > 0 && b.isFlatZero())
            continue;
        juce::ValueTree c ("ENV");
        c.setProperty ("index", e, nullptr);   // 0 = globale, 1.. = canaux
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
    if ((double) t.getProperty ("duration", 0.0) > 0.011)         // 0,01 s : reste d'une capture vide
        setDurationSeconds ((double) t["duration"]);
    setEnvelopes (e, false);
}

std::vector<int> MultiEnvelopeProcessor::groupOf (int ch) const
{
    if (! groupEdit || ! isChosen (ch))
        return { ch };
    std::vector<int> out;
    for (int c = 0; c < juce::jlimit (1, me::maxChannels, getTotalNumInputChannels()); ++c)
        if (isChosen (c)) out.push_back (c);
    return out;
}

// Clic sur le nom d'un canal : Cmd ajoute ou retire, Maj prend une suite, sinon ce canal seul
void MultiEnvelopeProcessor::chooseByClick (int ch, const juce::ModifierKeys& mods, bool keepGroup)
{
    const auto bit = (juce::uint64) 1 << ch;
    if (mods.isCommandDown())
    {
        if (! (showChosen && chosen == bit))      // il reste toujours une piste à l'écran
            chosen ^= bit;
        choiceAnchor = ch;
    }
    else if (mods.isShiftDown())
    {
        for (int c = juce::jmin (choiceAnchor, ch); c <= juce::jmax (choiceAnchor, ch); ++c)
            chosen |= (juce::uint64) 1 << c;
    }
    else if (! keepGroup)
    {
        chosen = bit;
        choiceAnchor = ch;
    }
}

void MultiEnvelopeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree root ("MULTIENVELOPE");
    root.setProperty ("version", 2, nullptr);
    root.setProperty ("showDynamic", showDynamic, nullptr);
    root.setProperty ("showChannels", showChannels, nullptr);
    root.setProperty ("showChosen", showChosen, nullptr);
    root.setProperty ("groupEdit", groupEdit, nullptr);
    root.setProperty ("chosen", juce::String::toHexString ((juce::int64) chosen), nullptr);
    root.appendChild (apvts.copyState(), nullptr);
    root.appendChild (envToTree(), nullptr);
    root.appendChild (timeline.capture.toTree(), nullptr);
    root.appendChild (replay.toTree(), nullptr);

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

    showDynamic  = root.getProperty ("showDynamic", true);
    showChannels = root.getProperty ("showChannels", false);
    showChosen   = root.getProperty ("showChosen", false);
    groupEdit    = root.getProperty ("groupEdit", true);
    chosen       = (juce::uint64) root.getProperty ("chosen").toString().getHexValue64();

    envFromTree (root.getChildWithName ("ENVELOPES"));
    timeline.capture.fromTree (root.getChildWithName ("CAPTURE"));
    replay.fromTree (root.getChildWithName ("LISTEN"));
    if (getWaveView().bins > 0 || ! uiEnv.isFlatZero())
        cancelAutoArm();            // capture déjà faite ou enveloppes dessinées : ne pas réarmer

    if (log.isEnabled())
    {
        char info[220] {};
        summarize (info, sizeof (info), uiEnv);
        log.push (DiagnosticLog::state, "setState", timeline, info);
    }
    history.clear();
    ++timeline.changeCount;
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
    ++timeline.changeCount;
    return true;
}

//==============================================================================
void MultiEnvelopeProcessor::setDiagnostics (bool on)
{
    juce::String header;
    header << getWrapperTypeDescription (wrapperType) << " | canaux : " << getTotalNumInputChannels()
           << " | sr : " << sr << " | duree : " << getDurationSeconds() << " s";
    log.setEnabled (on, header);
}

void MultiEnvelopeProcessor::summarize (char* dst, size_t len, const EnvSet& e) const noexcept
{
    int drawn = 0;
    for (int c = 0; c < maxChannels; ++c)
        if (! e.channel (c).isFlatZero()) ++drawn;
    float gmin = 1000.0f, gmax = -1000.0f;
    for (int i = 0; i < e.global().n; ++i)
    {
        gmin = juce::jmin (gmin, e.global().pts[(size_t) i].db);
        gmax = juce::jmax (gmax, e.global().pts[(size_t) i].db);
    }
    std::snprintf (dst, len, "ch=%d sr=%.0f duree=%.3fs plage=%.0f/%.0f entree=%.1f sortie=%.1f env=%s courbe=%d plancher=%d temps=%d globale:%d pts [%.1f..%.1f dB] canaux dessines=%d",
                   getTotalNumInputChannels(), sr, getDurationSeconds(), rangeMin(), rangeMax(), pIn->load(), pOut->load(),
                   envelopesOn() ? "on" : "OFF", (int) pCurve->load(), (int) pFloor->load(), (int) pTimeBase->load(),
                   e.global().n, gmin, gmax, drawn);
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
