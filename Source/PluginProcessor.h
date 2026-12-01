#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Envelope.h"
#include <atomic>
#include <vector>

namespace me
{
    constexpr int maxBins = 4096;          // résolution de l'aperçu de forme d'onde, par canal

    namespace ParamID
    {
        inline constexpr const char* inGain   = "inGain";
        inline constexpr const char* outGain  = "outGain";
        inline constexpr const char* rangeMin = "rangeMin";
        inline constexpr const char* rangeMax = "rangeMax";
        inline constexpr const char* floorOff = "floorSilence";
        inline constexpr const char* curve    = "curve";
        inline constexpr const char* envOn    = "envOn";
        inline constexpr const char* timeBase = "timeBase";
    }

    enum class CaptureState { idle = 0, armed = 1, recording = 2 };
}

//==============================================================================
class MultiEnvelopeProcessor : public juce::AudioProcessor
{
public:
    MultiEnvelopeProcessor();
    ~MultiEnvelopeProcessor() override = default;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    // API de l'éditeur (thread message)
    juce::AudioProcessorValueTreeState apvts;

    const me::EnvSet& getEnvelopes() const noexcept { return uiEnv; }
    void setEnvelopes (const me::EnvSet&, bool pushUndo);
    void pushUndo();
    bool undo();
    bool redo();
    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }

    bool saveEnvelopeFile (const juce::File&) const;
    bool loadEnvelopeFile (const juce::File&);

    double getDurationSeconds() const noexcept { return durationSec.load(); }
    void   setDurationSeconds (double s) noexcept { durationSec = juce::jlimit (0.01, 24.0 * 3600.0, s); }

    float rangeMin() const noexcept    { return pRangeMin->load(); }
    float rangeMax() const noexcept    { return pRangeMax->load(); }
    bool  floorIsSilence() const noexcept { return pFloor->load() > 0.5f; }
    me::Curve curve() const noexcept   { return pCurve->load() > 0.5f ? me::Curve::smooth : me::Curve::linearDb; }
    float inGainLinear() const noexcept  { return juce::Decibels::decibelsToGain (pIn->load()); }
    float outGainLinear() const noexcept { return juce::Decibels::decibelsToGain (pOut->load()); }

    // Capture de la sélection (forme d'onde + durée)
    void armCapture();
    void stopCapture();          // termine l'enregistrement en cours (ou désarme)
    void clearCapture();
    me::CaptureState getCaptureState() const noexcept { return (me::CaptureState) captureState.load(); }

    struct WaveView
    {
        int channels = 0, bins = 0;
        juce::int64 binSize = 1, totalSamples = 0;
        double sampleRate = 0;
    };
    WaveView getWaveView() const noexcept;
    float binMin (int ch, int bin) const noexcept { return wMin[(size_t) (ch * me::maxBins + bin)].load (std::memory_order_relaxed); }
    float binMax (int ch, int bin) const noexcept { return wMax[(size_t) (ch * me::maxBins + bin)].load (std::memory_order_relaxed); }

    // Mesures
    int   getNumChannels() const noexcept { return numCh.load(); }
    float popInputPeak (int ch) noexcept  { return inPeak[(size_t) ch].exchange (0.0f); }
    float popOutputPeak (int ch) noexcept { return outPeak[(size_t) ch].exchange (0.0f); }
    float getOutputPeakHold (int ch) const noexcept { return outHold[(size_t) ch].load(); }
    bool  hasClipped (int ch) const noexcept { return outHold[(size_t) ch].load() > 1.0f; }
    void  resetClip (int ch) noexcept;
    void  resetAllClips() noexcept { for (int c = 0; c < me::maxChannels; ++c) resetClip (c); }

    // Position courante dans l'enveloppe (0..1, <0 si inconnue)
    float getPlayPosition() const noexcept { return playPos.load(); }
    bool  isRendering() const noexcept { return juce::Time::getMillisecondCounterHiRes() - lastCallMs.load() < 300.0; }
    void  restartPosition() noexcept { restartRequested = true; }

    std::atomic<int> uiStamp { 0 };   // incrémenté quand l'état change hors éditeur (chargement…)

    juce::String getChannelName (int ch) const;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void onStart();             // début d'un rendu / d'une lecture (compteur remis à zéro)
    void captureBlock (const juce::AudioBuffer<float>&, int nCh, int n);
    void finishCapture();

    juce::ValueTree envToTree() const;
    void envFromTree (const juce::ValueTree&);
    juce::ValueTree captureToTree() const;
    void captureFromTree (const juce::ValueTree&);

    // Enveloppes : copie éditeur, copie partagée (verrou), copie audio
    me::EnvSet uiEnv, sharedEnv, audioEnv;
    juce::SpinLock envLock;
    std::atomic<int> envVersion { 1 };
    int audioEnvVersion = 0;
    std::vector<me::EnvSet> undoStack, redoStack;

    std::atomic<double> durationSec { 10.0 };

    // Paramètres
    std::atomic<float>* pIn = nullptr;
    std::atomic<float>* pOut = nullptr;
    std::atomic<float>* pRangeMin = nullptr;
    std::atomic<float>* pRangeMax = nullptr;
    std::atomic<float>* pFloor = nullptr;
    std::atomic<float>* pCurve = nullptr;
    std::atomic<float>* pEnvOn = nullptr;
    std::atomic<float>* pTimeBase = nullptr;

    juce::SmoothedValue<float> inSmooth, outSmooth;
    std::vector<float> globalGain;   // gain global par échantillon (bloc courant)
    std::array<int, me::numEnvelopes> cursors {};

    // Position
    double sr = 44100.0;
    juce::int64 position = 0;
    std::atomic<bool> restartRequested { false };
    bool wasPlaying = false;
    std::atomic<double> lastCallMs { 0.0 };
    std::atomic<float> playPos { -1.0f };

    // Capture
    std::atomic<int> captureState { 0 };
    std::vector<std::atomic<float>> wMin, wMax;
    std::atomic<int> capChannels { 0 }, capBins { 0 };
    std::atomic<juce::int64> capBinSize { 64 }, capTotal { 0 };
    std::atomic<double> capSampleRate { 0.0 };
    std::atomic<double> capHostStart { 0.0 };     // position hôte (s) au début de la capture
    std::array<float, me::maxChannels> accMin {}, accMax {};
    juce::int64 accCount = 0;
    juce::int64 recBinSize = 64;
    int recBins = 0;

    // Mesures
    std::atomic<int> numCh { 2 };
    std::array<std::atomic<float>, me::maxChannels> inPeak, outPeak, outHold;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiEnvelopeProcessor)
};
