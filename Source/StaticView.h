#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "Group.h"
#include "PluginProcessor.h"

//==============================================================================
// Mode statique : un fader global (volume de sortie) et un fader par canal, avec leur niveau
class StaticView : public juce::Component
{
public:
    explicit StaticView (MultiEnvelopeProcessor& p) : proc (p) {}

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    void resetAll();                              // tous les canaux à 0 dB

    const std::array<float, me::maxChannels>* outLevels = nullptr;

private:
    // Colonne 0 = global, 1.. = canaux
    int numColumns() const { return juce::jlimit (1, me::maxChannels, proc.getTotalNumInputChannels()) + 1; }
    juce::RangedAudioParameter& param (int column) const;
    juce::Rectangle<float> column (int) const;
    juce::Rectangle<float> track (int) const;
    int columnAt (juce::Point<float>) const;
    float valueDb (int column) const;
    void setDb (int column, float db);
    std::vector<int> group (int column) const;    // colonnes réglées ensemble, celle-ci comprise
    bool onName (juce::Point<float>, int column) const;

    MultiEnvelopeProcessor& proc;
    int dragging = -1, hover = -1;
    juce::Point<float> hoverPos;
    bool alone = false;                           // Option : ce fader seul, sans son groupe
    struct Held { int column; float startDb; };
    std::vector<Held> held;                       // le fader tenu d'abord, puis le reste du groupe
    static constexpr float nameH = 20.0f, valueH = 18.0f, infoH = 20.0f, globalW = 76.0f;
};
