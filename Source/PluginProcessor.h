#pragma once

#include <mcd/Bpf.h>
#include <mcd/ChannelMeters.h>
#include <mcd/CursorReplay.h>
#include <mcd/DiagnosticLog.h>
#include <mcd/SelectionTimeline.h>
#include <mcd/UndoHistory.h>

namespace me
{
    using namespace mcd;

    // Ces identifiants sont enregistres dans les sessions : ne pas les changer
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
        inline juce::String channelGain (int ch) { return "chGain" + juce::String (ch + 1); }
    }

    constexpr float channelGainMin = -60.0f;   // en bas de course : muet
    constexpr float channelGainMax = 12.0f;
}

//==============================================================================
// Statique  : volumes d'entree, de sortie et de chaque canal, toujours actifs.
// Dynamique : enveloppe globale + une par canal, lues sur la selection capturee.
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
    mcd::LevelStore levels;

    const me::EnvSet& getEnvelopes() const noexcept { return uiEnv; }
    void setEnvelopes (const me::EnvSet&, bool pushUndo);
    int  getEnvelopeVersion() const noexcept { return envVersion.load(); }
    void pushUndo() { history.push (uiEnv); }
    bool undo();
    bool redo();
    bool canUndo() const noexcept { return history.canUndo(); }
    bool canRedo() const noexcept { return history.canRedo(); }

    bool saveEnvelopeFile (const juce::File&) const;
    bool loadEnvelopeFile (const juce::File&);

    float rangeMin() const noexcept       { return pRangeMin->load(); }
    float rangeMax() const noexcept       { return pRangeMax->load(); }
    bool  floorIsSilence() const noexcept { return pFloor->load() > 0.5f; }
    bool  envelopesOn() const noexcept    { return pEnvOn->load() > 0.5f; }
    me::Curve curve() const noexcept      { return (me::Curve) juce::roundToInt (pCurve->load()); }
    float inGainLinear() const noexcept   { return mcd::gainFromDb (pIn->load()); }
    float outGainLinear() const noexcept  { return mcd::gainFromDb (pOut->load()); }
    float channelGainLinear (int ch) const noexcept
    {
        return mcd::gainFromDb (pChannel[(size_t) ch]->load(), me::channelGainMin);
    }

    // Sélection capturée et position dans l'enveloppe
    const mcd::SelectionTimeline& getTimeline() const noexcept { return timeline; }
    mcd::SelectionTimeline& getTimeline() noexcept { return timeline; }
    double getDurationSeconds() const noexcept { return timeline.getDuration(); }
    void   setDurationSeconds (double s) noexcept { timeline.setDuration (s); }
    void   armCapture()    { timeline.capture.arm(); }
    void   cancelAutoArm() { timeline.capture.cancelAutoArm(); }
    void   stopCapture()   { timeline.stopCapture(); }
    void   closeCaptureIfSilentHost() { timeline.closeCaptureIfSilentHost(); }
    void   clearCapture()  { replay.forget(); timeline.capture.clear(); ++timeline.changeCount; }
    bool   isAutoArmed() const noexcept { return timeline.capture.isAutoArmed(); }
    me::CaptureState getCaptureState() const noexcept { return timeline.capture.getState(); }
    me::SelectionCapture::View getWaveView() const noexcept { return timeline.capture.getView(); }
    float  binMin (int ch, int bin) const noexcept { return timeline.capture.binMin (ch, bin); }
    float  binMax (int ch, int bin) const noexcept { return timeline.capture.binMax (ch, bin); }
    float  getPlayPosition() const noexcept { return timeline.getPlayPhase(); }
    bool   isRendering() const noexcept     { return timeline.isRunning(); }
    void   restartPosition() noexcept       { replay.restart(); }
    int    getChangeCount() const noexcept  { return timeline.changeCount.load(); }

    // Écoute de la sélection capturée à partir du curseur, fenêtre ouverte seulement ; sans effet sur un rendu
    mcd::CursorReplay& getReplay() noexcept { return replay; }
    void serviceReplay()                    { replay.service (juce::jlimit (1, me::maxChannels, getTotalNumInputChannels()), sr); }

    // Mesures
    bool  hasClipped (int ch) const noexcept { return levels.clipped (ch); }
    void  resetClip (int ch) noexcept        { levels.resetHold (ch); }
    void  resetAllClips() noexcept           { levels.resetAllHolds(); }

    // Journal de diagnostic : ce que l'hôte transmet (position, transport, boucle…)
    void setDiagnostics (bool on);
    bool getDiagnostics() const noexcept    { return log.isEnabled(); }
    juce::File getDiagnosticFile() const    { return log.getFile(); }

    // Affichage choisi, enregistré avec la session
    bool showDynamic = true, showChannels = false;

    // Canaux choisis : leurs pistes seules, élargies. Un bit par canal ; sans effet sur le son.
    bool showChosen = false;
    juce::uint64 chosen = 0;
    bool isChosen (int ch) const noexcept { return ((chosen >> ch) & 1) != 0; }

    // Une modification faite sur un canal choisi s'applique à tous les canaux choisis
    bool groupEdit = true;
    std::vector<int> groupOf (int ch) const;     // canaux modifiés avec ch, lui compris
    void chooseByClick (int ch, const juce::ModifierKeys&, bool keepGroup);

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void applyEnvelopes (juce::AudioBuffer<float>&, int nCh, const mcd::SelectionTimeline::Phase&) noexcept;
    void summarize (char* dst, size_t len, const me::EnvSet&) const noexcept;
    juce::ValueTree envToTree() const;
    void envFromTree (const juce::ValueTree&);

    mcd::SelectionTimeline timeline;
    mcd::CursorReplay replay { timeline };
    mcd::DiagnosticLog log { JucePlugin_Name };

    // Enveloppes : copie éditeur, copie partagée (verrou), copie audio
    me::EnvSet uiEnv, sharedEnv, audioEnv;
    juce::SpinLock envLock;
    std::atomic<int> envVersion { 1 };
    int audioEnvVersion = 0;
    mcd::UndoHistory<me::EnvSet> history;

    std::atomic<float>* pIn = nullptr;
    std::atomic<float>* pOut = nullptr;
    std::atomic<float>* pRangeMin = nullptr;
    std::atomic<float>* pRangeMax = nullptr;
    std::atomic<float>* pFloor = nullptr;
    std::atomic<float>* pCurve = nullptr;
    std::atomic<float>* pEnvOn = nullptr;
    std::atomic<float>* pTimeBase = nullptr;
    std::array<std::atomic<float>*, me::maxChannels> pChannel {};

    juce::SmoothedValue<float> inSmooth, outSmooth;
    std::array<juce::SmoothedValue<float>, me::maxChannels> channelSmooth;
    std::array<int, me::numEnvelopes> cursors {};
    double sr = 44100.0;
    int choiceAnchor = 0;                         // premier canal d'une suite (Maj)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiEnvelopeProcessor)
};
