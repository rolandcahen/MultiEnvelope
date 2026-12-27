#include "SelectionCapture.h"

namespace mcd
{
namespace
{
    constexpr juce::int64 firstBinSize = 64;
    // Unique d'une instance et d'une ouverture a l'autre, sans allocation (thread audio)
    juce::int64 newId (const void* owner) noexcept
    {
        auto x = (juce::uint64) juce::Time::currentTimeMillis() * 0x9e3779b97f4a7c15ull ^ (juce::uint64) juce::Time::getHighResolutionTicks()
                   ^ ((juce::uint64) (juce::pointer_sized_uint) owner << 17);
        x = (x ^ (x >> 31)) * 0xbf58476d1ce4e5b9ull;
        return (juce::int64) juce::jmax ((juce::uint64) 1, x ^ (x >> 29));
    }

    constexpr int maxStoredBins = 16 * SelectionCapture::maxBins;    // borne la taille de l'etat enregistre
}

SelectionCapture::SelectionCapture()
    : mins ((size_t) (maxChannels * maxBins)), maxs ((size_t) (maxChannels * maxBins))
{
    for (auto& v : mins) v.store (0.0f);
    for (auto& v : maxs) v.store (0.0f);
}

void SelectionCapture::arm()
{
    autoArmed = false;
    state = (int) CaptureState::armed;
}

void SelectionCapture::autoArm()
{
    if (getState() != CaptureState::idle || bins.load() > 0)
        return;
    autoArmed = true;
    state = (int) CaptureState::armed;
}

void SelectionCapture::cancelAutoArm()
{
    if (autoArmed.exchange (false))
    {
        int expected = (int) CaptureState::armed;
        state.compare_exchange_strong (expected, (int) CaptureState::idle);
    }
}

void SelectionCapture::disarm()
{
    autoArmed = false;
    int expected = (int) CaptureState::armed;
    state.compare_exchange_strong (expected, (int) CaptureState::idle);
}

void SelectionCapture::clear()
{
    if (getState() == CaptureState::recording)
        return;
    channels = 0;
    bins = 0;
    total = 0;
    id = 0;
    hostStartKnown = false;
}

SelectionCapture::View SelectionCapture::getView() const noexcept
{
    View v;
    v.channels = channels.load();
    v.bins = bins.load();
    v.binSize = binSize.load();
    v.totalSamples = total.load();
    v.sampleRate = rate.load();
    return v;
}

//==============================================================================
void SelectionCapture::begin (int numChannels, double sampleRate, bool hostTimeKnown, double hostSeconds) noexcept
{
    autoStarted = autoArmed.load();
    id = newId (this);
    bins = 0;
    channels = juce::jmin (numChannels, maxChannels);
    binSize = firstBinSize;
    total = 0;
    rate = sampleRate;
    hostStart = hostTimeKnown ? hostSeconds : 0.0;
    hostStartKnown = hostTimeKnown;
    accCount = 0;
    accMin.fill (0.0f);
    accMax.fill (0.0f);
    state = (int) CaptureState::recording;
}

void SelectionCapture::halveResolution (int numChannels) noexcept
{
    for (int c = 0; c < numChannels; ++c)
        for (int b = 0; b < maxBins / 2; ++b)
        {
            const auto lo = juce::jmin (binMin (c, 2 * b), binMin (c, 2 * b + 1));
            const auto hi = juce::jmax (binMax (c, 2 * b), binMax (c, 2 * b + 1));
            mins[index (c, b)].store (lo, std::memory_order_relaxed);
            maxs[index (c, b)].store (hi, std::memory_order_relaxed);
        }
    bins = maxBins / 2;
    binSize = binSize.load() * 2;
}

void SelectionCapture::write (const juce::AudioBuffer<float>& buffer, int numChannels, int numSamples) noexcept
{
    const int nCh = juce::jmin (numChannels, channels.load());

    for (int offset = 0; offset < numSamples;)
    {
        const int len = (int) juce::jmin ((juce::int64) (numSamples - offset), binSize.load() - accCount);
        for (int c = 0; c < nCh; ++c)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (c, offset), len);
            accMin[(size_t) c] = juce::jmin (accMin[(size_t) c], range.getStart());
            accMax[(size_t) c] = juce::jmax (accMax[(size_t) c], range.getEnd());
        }
        offset += len;
        accCount += len;

        if (accCount >= binSize.load())
        {
            // Plus de place : on fusionne les cases deux a deux. La case en cours n'est alors
            // qu'a moitie pleine : on continue de la remplir, sinon l'affichage se decale.
            if (bins.load() >= maxBins)
            {
                halveResolution (nCh);
                continue;
            }

            const int b = bins.load();
            for (int c = 0; c < nCh; ++c)
            {
                mins[index (c, b)].store (accMin[(size_t) c], std::memory_order_relaxed);
                maxs[index (c, b)].store (accMax[(size_t) c], std::memory_order_relaxed);
                accMin[(size_t) c] = accMax[(size_t) c] = 0.0f;
            }
            bins = b + 1;
            accCount = 0;
        }
    }
    total = total.load() + numSamples;
}

bool SelectionCapture::finish() noexcept
{
    if (accCount > 0 && bins.load() >= maxBins)
        halveResolution (channels.load());

    const int b = bins.load();
    if (accCount > 0)
    {
        for (int c = 0; c < channels.load(); ++c)
        {
            mins[index (c, b)].store (accMin[(size_t) c]);
            maxs[index (c, b)].store (accMax[(size_t) c]);
        }
        bins = b + 1;
        accCount = 0;
    }
    autoArmed = false;
    state = (int) CaptureState::idle;
    return total.load() > 0 && rate.load() > 0.0;
}

void SelectionCapture::discardAndRearm (bool automatic) noexcept
{
    bins = 0;
    channels = 0;
    total = 0;
    id = 0;
    hostStartKnown = false;
    autoArmed = automatic;
    state = (int) CaptureState::armed;
}

//==============================================================================
juce::ValueTree SelectionCapture::toTree() const
{
    juce::ValueTree t ("CAPTURE");
    const auto v = getView();
    if (v.channels <= 0 || v.bins <= 0)
        return t;

    // Au-dela de 16 canaux, l'apercu est enregistre avec moins de cases pour ne pas alourdir la session
    int fold = 1;
    while (v.channels * ((v.bins + fold - 1) / fold) > maxStoredBins)
        fold *= 2;
    const int stored = (v.bins + fold - 1) / fold;

    t.setProperty ("channels", v.channels, nullptr);
    t.setProperty ("bins", stored, nullptr);
    t.setProperty ("binSize", (juce::int64) v.binSize * fold, nullptr);
    t.setProperty ("total", (juce::int64) v.totalSamples, nullptr);
    t.setProperty ("sampleRate", v.sampleRate, nullptr);
    t.setProperty ("hostStart", hostStart.load(), nullptr);
    t.setProperty ("hostStartKnown", hostStartKnown.load(), nullptr);

    const auto pack = [] (float x) { return (short) juce::roundToInt (juce::jlimit (-4.0f, 4.0f, x) * 8191.0f); };
    juce::MemoryOutputStream mo;
    for (int c = 0; c < v.channels; ++c)
        for (int b = 0; b < stored; ++b)
        {
            float lo = 0.0f, hi = 0.0f;
            for (int k = b * fold; k < juce::jmin (v.bins, (b + 1) * fold); ++k)
            {
                lo = juce::jmin (lo, binMin (c, k));
                hi = juce::jmax (hi, binMax (c, k));
            }
            mo.writeShort (pack (lo));
            mo.writeShort (pack (hi));
        }
    t.setProperty ("id", juce::String::toHexString (id.load()), nullptr);
    t.setProperty ("data", mo.getMemoryBlock().toBase64Encoding(), nullptr);
    return t;
}

void SelectionCapture::fromTree (const juce::ValueTree& t)
{
    if (! t.isValid() || ! t.hasProperty ("data") || getState() == CaptureState::recording)
        return;
    if ((double) t["total"] < minSeconds * (double) t["sampleRate"])
        return;                                // capture vide enregistree avant la 1.4.1

    const int ch = juce::jlimit (0, maxChannels, (int) t["channels"]);
    const int n  = juce::jlimit (0, maxBins, (int) t["bins"]);
    juce::MemoryBlock mb;
    if (! mb.fromBase64Encoding (t["data"].toString()) || mb.getSize() < (size_t) (ch * n * 4))
        return;

    juce::MemoryInputStream mi (mb, false);
    for (int c = 0; c < ch; ++c)
        for (int b = 0; b < n; ++b)
        {
            mins[index (c, b)].store ((float) mi.readShort() / 8191.0f);
            maxs[index (c, b)].store ((float) mi.readShort() / 8191.0f);
        }

    binSize = juce::jmax ((juce::int64) 1, (juce::int64) t["binSize"]);
    total = (juce::int64) t["total"];
    rate = (double) t["sampleRate"];
    hostStart = (double) t["hostStart"];
    // Etats anterieurs a la collection : 0 signifiait aussi "inconnu"
    hostStartKnown = t.hasProperty ("hostStartKnown") ? (bool) t["hostStartKnown"] : hostStart.load() != 0.0;
    id = t["id"].toString().getHexValue64();       // 0 avant cette version : pas de son garde
    bins = n;
    channels = ch;
}
}
