#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

//==============================================================================
// Vue principale : forme d'onde capturée + enveloppes BPF éditables
class EnvelopeView : public juce::Component
{
public:
    explicit EnvelopeView (MultiEnvelopeProcessor&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    void setPerChannel (bool);
    bool isPerChannel() const noexcept { return perChannel; }

    // Crête de sortie prévue par canal (d'après la capture), en gain linéaire ; -1 si pas de capture
    std::array<float, me::maxChannels> predictedPeak {};
    void updatePrediction();

    std::function<void()> onEdit;    // appelé après chaque modification d'enveloppe

private:
    struct Lane
    {
        int env;                          // 0 = globale, 1.. = canal
        juce::Rectangle<float> header, area;
    };

    std::vector<Lane> lanes() const;
    int laneAt (juce::Point<float>) const;
    int numChannels() const;

    float dbToY (float db, const juce::Rectangle<float>& r) const noexcept;
    float yToDb (float y, const juce::Rectangle<float>& r) const noexcept;
    float xToT (float x, const juce::Rectangle<float>& r) const noexcept;
    float tToX (float t, const juce::Rectangle<float>& r) const noexcept;
    int   hitPoint (const Lane&, juce::Point<float>) const;
    float envGain (int env, float t, int& cursor) const noexcept;
    float processedGain (int ch, float t) const noexcept;     // in × globale × canal × out

    void drawLane (juce::Graphics&, const Lane&, bool isFocusLane);
    void drawWave (juce::Graphics&, juce::Rectangle<float>, int ch, bool maxOfAll);
    void drawEnvelope (juce::Graphics&, const juce::Rectangle<float>&, int env, juce::Colour, float thickness, bool dashed, bool showPoints);
    void drawRuler (juce::Graphics&, juce::Rectangle<float>);

    void showPointMenu (int env, int point);
    void showEnvelopeMenu (int env);
    void commit();

    juce::String envName (int env) const;

    MultiEnvelopeProcessor& proc;
    bool perChannel = false;

    me::EnvSet working;
    int dragLane = -1, dragEnv = -1, dragPoint = -1;
    bool freehand = false;
    float lastFreeT = 0.0f;
    float dragStartDb = 0.0f, dragStartY = 0.0f;

    int hoverEnv = -1, hoverPoint = -1;
    juce::Point<float> hoverPos { -1.0f, -1.0f };

    static constexpr float headerW = 78.0f, rulerH = 20.0f, infoH = 18.0f;
};

//==============================================================================
// Vumètres entrée / sortie par canal, voyant de clip, crête maintenue et crête prévue
class MeterStrip : public juce::Component
{
public:
    explicit MeterStrip (MultiEnvelopeProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    std::array<float, me::maxChannels> inLevels {}, outLevels {};
    const std::array<float, me::maxChannels>* predicted = nullptr;

private:
    float rowH() const;
    MultiEnvelopeProcessor& proc;
    static constexpr float titleH = 34.0f;
};

//==============================================================================
class MultiEnvelopeEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
{
public:
    explicit MultiEnvelopeEditor (MultiEnvelopeProcessor&);
    ~MultiEnvelopeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void refreshCaptureUi();
    void refreshDuration();
    void showFileMenu();
    void chooseFile (bool save);

    MultiEnvelopeProcessor& proc;
    EnvelopeView view;
    MeterStrip meters;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    juce::TextButton globalBtn, channelsBtn, undoBtn, redoBtn, fileBtn, zeroBtn;
    juce::ComboBox curveBox, timeBox;
    juce::ToggleButton floorBtn, envOnBtn;
    juce::Slider minSlider, maxSlider, inSlider, outSlider;
    juce::Label curveLabel, rangeLabel, timeLabel, inLabel, outLabel, durLabel;
    juce::TextButton captureBtn, clearCapBtn, restartBtn, clipResetBtn;
    juce::TextEditor durEditor;
    juce::Label captureInfo, help;

    std::unique_ptr<ComboAttachment> curveAtt, timeAtt;
    std::unique_ptr<ButtonAttachment> floorAtt, envOnAtt;
    std::unique_ptr<SliderAttachment> minAtt, maxAtt, inAtt, outAtt;
    std::unique_ptr<juce::FileChooser> chooser;

    int lastStamp = -1, lastCapState = -1, tick = 0;
    double lastDur = -1.0;

    juce::LookAndFeel_V4 lnf { juce::LookAndFeel_V4::getMidnightColourScheme() };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiEnvelopeEditor)
};
