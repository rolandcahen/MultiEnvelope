#pragma once

#include <mcd/ChannelMeters.h>
#include <mcd/CursorLane.h>
#include <mcd/WorkflowBar.h>
#include "EnvelopeView.h"
#include "StaticView.h"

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

    void setMode (bool dynamic, bool perChannel);   // onglet Statique / Dynamique, vue Global / Canaux

    void setChosen (bool);                          // toutes les pistes, ou celles des canaux choisis
    void pickChannel (int ch);                      // coche ou décoche, comme dans la liste
    void refreshNow() { timerCallback(); }          // pour les tests
    EnvelopeView view;
    StaticView staticView;
    mcd::CursorLane lane;

private:
    void timerCallback() override;
    void refreshWorkflow();
    void refreshDuration();
    void showCurve (int index);
    void applyTypedDuration();
    void updateCursor();
    void showFileMenu();
    void showChannelMenu();
    juce::String helpText() const;
    void chooseFile (bool save);
    void showMessage (const juce::String&);

    MultiEnvelopeProcessor& proc;
    mcd::style::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this };

    juce::TextButton staticBtn, dynamicBtn, globalBtn, channelsBtn, undoBtn, redoBtn, fileBtn, allBtn, chosenBtn, pickBtn;
    mcd::WorkflowBar workflow;
    mcd::ChannelMeters meters;

    juce::ComboBox curveBox, timeBox;
    juce::ToggleButton floorBtn, envOnBtn;
    juce::Slider minSlider, maxSlider, inSlider, outSlider;
    juce::Label curveLabel, rangeLabel, timeLabel, inLabel, outLabel, durLabel, message;
    juce::TextButton restartBtn, clipResetBtn, flatBtn;
    juce::TextEditor durEditor;

    using APVTS = juce::AudioProcessorValueTreeState;
    std::unique_ptr<juce::ParameterAttachment> curveAtt;
    std::unique_ptr<APVTS::ComboBoxAttachment> timeAtt;
    std::unique_ptr<APVTS::ButtonAttachment> floorAtt, envOnAtt;
    std::unique_ptr<APVTS::SliderAttachment> minAtt, maxAtt, inAtt, outAtt;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::uint32 messageUntil = 0;
    double lastDuration = -1.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiEnvelopeEditor)
};
